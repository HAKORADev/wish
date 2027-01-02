/* wish_line.c — the console line editor: a raw-mode reader with history and the bash-style
 * syntax highlighter for the interactive prompt. Windows only (the POSIX build keeps the
 * cooked fgets path; the harness runs non-interactive). The highlighter is display-only:
 * it colours what you type, the buffer itself stays the plain text the lexer sees.
 *
 * Classes (the Linux-ish set): keywords magenta, command words cyan, variables yellow,
 * strings green, operators red, comments grey. Everything else prints in the console's
 * own colour. */
#include "wish.h" /* every .c includes this first (the POSIX build needs its stdio too) */
#ifdef _WIN32
#include <windows.h>

#define HIST_MAX 200

static char **g_hist = NULL;
static int g_hn = 0, g_hcap = 0;
static int g_mode_set = 0;
static DWORD g_old_in = 0, g_old_out = 0;
static HANDLE g_hin = NULL, g_hout = NULL;

void wish_history_add(const char *line) {
    if (!line || !*line) return;
    if (g_hn && !strcmp(g_hist[g_hn - 1], line)) return; /* no immediate duplicates */
    if (!g_hist) { g_hcap = 32; g_hist = (char **)calloc((size_t)g_hcap, sizeof(char *)); }
    else if (g_hn == g_hcap) {
        g_hcap *= 2;
        g_hist = (char **)realloc(g_hist, (size_t)g_hcap * sizeof(char *));
    }
    if (!g_hist) return;
    if (g_hn == HIST_MAX) { free(g_hist[0]); memmove(g_hist, g_hist + 1, (size_t)(HIST_MAX - 1) * sizeof(char *)); g_hn--; }
    g_hist[g_hn++] = wish_strdup(line);
}

/* the history builtin's view: 0-based, oldest first */
int wish_history_count(void) { return g_hn; }

const char *wish_history_get(int i) {
    if (i < 0 || i >= g_hn) return NULL;
    return g_hist[i];
}

static void console_setup(void) {
    if (g_mode_set) return;
    g_hin = GetStdHandle(STD_INPUT_HANDLE);
    g_hout = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE herr = GetStdHandle(STD_ERROR_HANDLE);
    DWORD m = 0;
    if (GetConsoleMode(g_hin, &m)) {
        g_old_in = m;
        m &= (DWORD)~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT);
        m |= ENABLE_WINDOW_INPUT;
        SetConsoleMode(g_hin, m);
    }
    /* the editor draws through stderr (the prompt and the highlight go there), the shell's
     * own output through stdout: both console handles need the VT escape switch, or the
     * colours print as junk and the cursor maths desyncs */
    if (GetConsoleMode(g_hout, &m)) {
        g_old_out = m;
        m |= ENABLE_VIRTUAL_TERMINAL_PROCESSING;
        SetConsoleMode(g_hout, m);
    }
    if (herr != NULL && herr != INVALID_HANDLE_VALUE && herr != g_hout && GetConsoleMode(herr, &m)) {
        m |= ENABLE_VIRTUAL_TERMINAL_PROCESSING;
        SetConsoleMode(herr, m);
    }
    g_mode_set = 1;
}

void wish_line_shutdown(void) {
    if (!g_mode_set) return;
    SetConsoleMode(g_hin, g_old_in);
    SetConsoleMode(g_hout, g_old_out);
    g_mode_set = 0;
}

/* display cells of a UTF-8 run: one per codepoint, two for the wide CJK/fullwidth ones */
static int cells_of(const char *s, size_t n) {
    int w = 0;
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        unsigned long cp = c;
        int len = 1;
        if (c >= 0xF0) len = 4; else if (c >= 0xE0) len = 3; else if (c >= 0xC0) len = 2;
        if (len > 1 && i + len <= n) cp = (unsigned long)(c & 0x1F);
        if (len == 3) cp = (unsigned long)(c & 0x0F);
        if (len == 4) cp = (unsigned long)(c & 0x07);
        for (int k = 1; k < len && i + k < n; k++) cp = (cp << 6) | (s[i + k] & 0x3F);
        if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) ||
            (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
            (cp >= 0xFE30 && cp <= 0xFE6F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
            (cp >= 0xFFE0 && cp <= 0xFFE6)) w += 2;
        else w += 1;
        i += (size_t)len;
    }
    return w;
}

/* ------------------------------------------------------- the highlighter --- */

static const char *const KW[] = {
    "if", "then", "elif", "else", "fi", "for", "while", "until", "do", "done",
    "case", "esac", "in", "function", "local", "return", "break", "continue",
    "export", "readonly", "declare", "typeset", "unset", "alias", "unalias",
    "source", "eval", "shift", "exit", "true", "false", NULL
};

#define C_RESET "\x1b[0m"
#define C_KEY   "\x1b[35m"  /* keywords   */
#define C_CMD   "\x1b[36m"  /* commands   */
#define C_VAR   "\x1b[33m"  /* variables  */
#define C_STR   "\x1b[32m"  /* strings    */
#define C_OPR   "\x1b[31m"  /* operators  */
#define C_COM   "\x1b[90m"  /* comments   */

static int is_kw(const char *s, size_t n) {
    for (int i = 0; KW[i]; i++)
        if (strlen(KW[i]) == n && !strncmp(s, KW[i], n)) return 1;
    return 0;
}

static void put_span(Buf *o, const char *s, size_t n, const char *color) {
    buf_puts(o, color);
    buf_putn(o, s, n);
    buf_puts(o, C_RESET);
}

/* one $ construct: $name, ${..}, $(..), $((..)), $?, $#, $digits — the expander's shapes */
static const char *var_end(const char *p) {
    if (*p != '$') return p;
    p++;
    if (*p == '{') { int d = 1; p++; while (*p && d) { if (*p == '{') d++; if (*p == '}') d--; if (d) p++; } return *p == '}' ? p + 1 : p; }
    if (*p == '(') { int d = 1; p++; while (*p && d) { if (*p == '(') d++; if (*p == ')') d--; if (d) p++; } return *p == ')' ? p + 1 : p; }
    if (*p == '?' || *p == '#' || *p == '@' || *p == '*' || *p == '!' || *p == '$' || isdigit((unsigned char)*p)) return p + 1;
    while (isalnum((unsigned char)*p) || *p == '_') p++;
    return p;
}

static void highlight(Buf *o, const char *t) {
    int cmdpos = 1;
    for (size_t i = 0; t[i];) {
        char c = t[i];
        if (c == ' ' || c == '\t' || c == '\r') { buf_putc(o, c); i++; continue; }
        if (c == '\n') { buf_putc(o, c); cmdpos = 1; i++; continue; }
        /* a comment colours the rest of the line */
        if (c == '#' && (i == 0 || strchr(" \t;|&(", t[i - 1]))) {
            put_span(o, t + i, strlen(t + i), C_COM);
            return;
        }
        if (c == '\'') {
            size_t j = i + 1;
            while (t[j] && t[j] != '\'') j++;
            put_span(o, t + i, (t[j] ? j + 1 : j) - i, C_STR);
            cmdpos = 0;
            i = t[j] ? j + 1 : j;
            continue;
        }
        if (c == '"') {
            size_t j = i + 1;
            while (t[j] && t[j] != '"') { if (t[j] == '\\' && t[j + 1]) j++; j++; }
            size_t end = t[j] ? j + 1 : j;
            /* the string is green, with the $ shapes inside it yellow */
            for (size_t k = i; k < end;) {
                if (t[k] == '\\' && k + 1 < end && t[k + 1] == '$') { buf_putn(o, t + k, 2); k += 2; continue; }
                if (t[k] == '$') {
                    const char *e = var_end(t + k);
                    put_span(o, t + k, (size_t)(e - (t + k)), C_VAR);
                    k = (size_t)(e - t);
                    continue;
                }
                size_t run = k;
                while (run < end && t[run] != '$' && !(t[run] == '\\' && run + 1 < end && t[run + 1] == '$')) run++;
                put_span(o, t + k, run - k, C_STR);
                k = run;
            }
            cmdpos = 0;
            i = end;
            continue;
        }
        if (c == '$') {
            const char *e = var_end(t + i);
            put_span(o, t + i, (size_t)(e - (t + i)), C_VAR);
            cmdpos = 0;
            i = (size_t)(e - t);
            continue;
        }
        if (c == '\\' && t[i + 1]) { put_span(o, t + i, 2, C_STR); i += 2; cmdpos = 0; continue; }
        if (strchr("|&;<>()", c)) {
            size_t j = i + 1;
            if ((c == '&' || c == '|' || c == '<' || c == '>') && t[j] == c) j++;
            else if (c == '>' && t[i + 1] == '&') { j = i + 2; if (isdigit((unsigned char)t[j])) j++; }
            else if ((c == '&' || c == '>') && t[i + 1] == '>') { j = i + 2; }
            put_span(o, t + i, j - i, C_OPR);
            cmdpos = 1;
            i = j;
            continue;
        }
        /* a word: keywords magenta, the command word cyan, the rest plain */
        size_t j = i;
        while (t[j] && !strchr(" \t\n\r;|&<>()'\"#$\\", t[j])) j++;
        if (j == i) { buf_putc(o, c); i++; continue; }
        if (cmdpos && is_kw(t + i, j - i)) put_span(o, t + i, j - i, C_KEY);
        else if (cmdpos) put_span(o, t + i, j - i, C_CMD);
        else buf_putn(o, t + i, j - i);
        cmdpos = 0;
        i = j;
    }
}

/* --------------------------------------------------------- the reader --- */

static void draw(const char *prompt, const char *text, int cur) {
    Buf d; buf_init(&d);
    buf_puts(&d, "\r\x1b[J");
    buf_puts(&d, prompt);
    highlight(&d, text);
    int total = cells_of(prompt, strlen(prompt)) + cells_of(text, strlen(text));
    int before = cells_of(prompt, strlen(prompt)) + cells_of(text, (size_t)cur);
    fputs(d.s ? d.s : "", stderr);
    if (total - before > 0) fprintf(stderr, "\x1b[%dD", total - before);
    fflush(stderr);
    buf_free(&d);
}

/* one interactive line: malloc'd text without the newline; *aborted=1 on Ctrl+C
 * (returns an empty string then); NULL on EOF (Ctrl+D on an empty line) */
char *wish_read_line(const char *prompt, int *aborted) {
    console_setup();
    Buf t; buf_init(&t);
    int cur = 0;
    int hidx = g_hn; /* past the end: the draft line */
    char *draft = NULL;
    *aborted = 0;
    draw(prompt, t.s ? t.s : "", cur);
    for (;;) {
        INPUT_RECORD rec[8];
        DWORD nread = 0;
        if (!ReadConsoleInputW(g_hin, rec, 8, &nread) || nread == 0) { buf_free(&t); return NULL; }
        for (DWORD k = 0; k < nread; k++) {
            if (rec[k].EventType != KEY_EVENT || !rec[k].Event.KeyEvent.bKeyDown) continue;
            KEY_EVENT_RECORD *ke = &rec[k].Event.KeyEvent;
            /* uChar is a union: UnicodeChar is the truth under ReadConsoleInputW, and the
             * old code read AsciiChar (the same storage, low byte) to decide uc — every
             * plain ASCII keystroke then looked like a control character and the editor
             * swallowed it. One read, both views. */
            wchar_t uc = ke->uChar.UnicodeChar;
            char a = (uc < 128) ? (char)uc : 0;
            if (a == 3) { /* Ctrl+C: drop the line, offer a fresh prompt */
                fputs("^C\n", stderr);
                *aborted = 1;
                free(draft);
                buf_free(&t);
                return wish_strdup("");
            }
            if (a == 4 && cells_of(t.s ? t.s : "", strlen(t.s ? t.s : "")) == 0) { /* Ctrl+D on empty: EOF */
                fputs("\r\n", stderr);
                free(draft);
                buf_free(&t);
                return NULL;
            }
            if (a == 12) { /* Ctrl+L: clear the screen, redraw */
                fputs("\x1b[2J\x1b[H", stderr);
                draw(prompt, t.s ? t.s : "", cur);
                continue;
            }
            switch (ke->wVirtualKeyCode) {
                case VK_RETURN:
                    fputs("\r\n", stderr);
                    free(draft);
                    return buf_take(&t);
                case VK_BACK:
                    if (cur > 0) {
                        /* back over one UTF-8 codepoint */
                        int b = 1;
                        while (cur - b > 0 && ((unsigned char)t.s[cur - b] & 0xC0) == 0x80) b++;
                        memmove(t.s + cur - b, t.s + cur, t.len - (size_t)cur);
                        t.len -= (size_t)b;
                        t.s[t.len] = 0;
                        cur -= b;
                        draw(prompt, t.s, cur);
                    }
                    continue;
                case VK_DELETE:
                    if (t.s && cur < (int)t.len) {
                        int b = 1;
                        while (cur + b < (int)t.len && ((unsigned char)t.s[cur + b] & 0xC0) == 0x80) b++;
                        memmove(t.s + cur, t.s + cur + b, t.len - (size_t)(cur + b));
                        t.len -= (size_t)b;
                        t.s[t.len] = 0;
                        draw(prompt, t.s, cur);
                    }
                    continue;
                case VK_LEFT:
                    if (cur > 0) {
                        int b = 1;
                        while (cur - b > 0 && ((unsigned char)t.s[cur - b] & 0xC0) == 0x80) b++;
                        cur -= b;
                        draw(prompt, t.s ? t.s : "", cur);
                    }
                    continue;
                case VK_RIGHT:
                    if (t.s && cur < (int)t.len) {
                        int b = 1;
                        while (cur + b < (int)t.len && ((unsigned char)t.s[cur + b] & 0xC0) == 0x80) b++;
                        cur += b;
                        draw(prompt, t.s, cur);
                    }
                    continue;
                case VK_HOME: cur = 0; draw(prompt, t.s ? t.s : "", cur); continue;
                case VK_END: cur = (int)t.len; draw(prompt, t.s ? t.s : "", cur); continue;
                case VK_UP:
                    if (g_hn) {
                        if (hidx == g_hn) { free(draft); draft = wish_strdup(t.s ? t.s : ""); }
                        if (hidx > 0) hidx--;
                        buf_free(&t); buf_init(&t);
                        buf_puts(&t, g_hist[hidx]);
                        cur = (int)t.len;
                        draw(prompt, t.s, cur);
                    }
                    continue;
                case VK_DOWN:
                    if (hidx < g_hn) {
                        hidx++;
                        buf_free(&t); buf_init(&t);
                        if (hidx == g_hn) buf_puts(&t, draft ? draft : "");
                        else buf_puts(&t, g_hist[hidx]);
                        cur = (int)t.len;
                        draw(prompt, t.s ? t.s : "", cur);
                    }
                    continue;
                default: break;
            }
            /* printable text (Ctrl keys and the tab land here as nothing) */
            if (uc >= 32 && uc != 127) {
                char *u8 = wish_utf8(&(wchar_t){ uc });
                if (u8) {
                    size_t ul = strlen(u8);
                    if ((size_t)cur + ul <= t.len) {
                        /* insert at the cursor */
                        t.s = (char *)realloc(t.s, t.len + ul + 1);
                        memmove(t.s + cur + ul, t.s + cur, t.len - (size_t)cur);
                        memcpy(t.s + cur, u8, ul);
                        t.len += ul;
                        t.s[t.len] = 0;
                        cur += (int)ul;
                        draw(prompt, t.s, cur);
                    }
                    free(u8);
                }
                continue;
            }
            if (a == '\r' || a == '\n') { /* the Enter key sometimes arrives as its char */
                fputs("\r\n", stderr);
                free(draft);
                return buf_take(&t);
            }
        }
    }
}
#else /* POSIX: the cooked fgets path stays; the editor is a Windows feature */

void wish_history_add(const char *line) { (void)line; }
void wish_line_shutdown(void) {}
int wish_history_count(void) { return 0; } /* the POSIX replica's REPL is cooked and non-interactive */
const char *wish_history_get(int i) { (void)i; return NULL; }

#endif /* _WIN32 */
