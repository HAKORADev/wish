/* grep — the grep applet, one file per tool (wish 0.5.0: the wave files are gone;
 * helpers used only here stay static, shared helpers live in core/wu_util.c).
 * Split out of: wu_text.c. */
#if !defined(_WIN32)
#define _GNU_SOURCE /* execvpe on the POSIX replica side */
#endif
#include "wu.h"
#include "wu_util.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#include <process.h>
#include <winioctl.h> /* FSCTL_SET_REPARSE_POINT / FSCTL_GET_REPARSE_POINT, after windows.h */
#else
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <time.h>
#include <sys/wait.h>
#include <utime.h>
#endif


typedef struct GrepOpt {
    int icase, invert, lineno, count, quiet, lflag, ere, fixed;
    int word; /* -w: the match must start and end on word boundaries */
    int only; /* -o: print each match on its own line, like GNU */
    int rec;  /* -r: walk directory operands */
    int prefix; /* filename prefix, automatic with more than one file */
} GrepOpt;


/* ASCII-tolerant case-insensitive substring */
static const char *strcasestr_fallback(const char *hay, const char *needle) {
    if (!*needle) return hay;
    for (const char *h = hay; *h; h++) {
        const char *a = h, *b = needle;
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { a++; b++; }
        if (!*b) return h;
    }
    return NULL;
}


/* -F with -w: word-bounded substring hits */
static int fixed_word_hit(const char *hay, const char *needle, int icase) {
    size_t nl = strlen(needle);
    if (!nl) return 1;
    for (const char *h = hay; *h; h++) {
        const char *at = icase ? strcasestr_fallback(h, needle) : strstr(h, needle);
        if (!at) return 0;
        size_t off = (size_t)(at - hay);
        long end = (long)off + (long)nl;
        int before_ok = (off == 0) || !rx_word((unsigned char)hay[off - 1]);
        int after_ok = !rx_word((unsigned char)hay[end]); /* hay[end] is NUL at the string end */
        if (before_ok && after_ok) return 1;
        h = at; /* keep scanning from this occurrence */
    }
    return 0;
}


static int grep_stream(const char *path, FILE *f, const char *pat, const GrepOpt *o, long long *hits) {
    char *line = NULL;
    size_t cap = 0;
    long long lineno = 0, nhit = 0;
    while (wu_read_line(f, &line, &cap)) {
        lineno++;
        size_t n = strlen(line);
        if (n && line[n - 1] == '\n') line[n - 1] = 0;
        int m;
        if (o->fixed) {
            m = o->word
                ? fixed_word_hit(line, pat, o->icase)
                : (o->icase ? strcasestr_fallback(line, pat) != NULL : strstr(line, pat) != NULL);
        } else {
            m = o->word ? wu_rx_word_match_ex(pat, line, o->icase, o->ere)
                        : wu_rx_match_ex(pat, line, o->icase, o->ere);
            if (m < 0) { free(line); return -1; }
            m = (m == 1);
        }
        if (m != o->invert) {
            nhit++;
            if (!o->count && !o->quiet && !o->lflag) {
                if (o->only) {
                    /* GNU -o, probed on the host: each non-empty match prints on its own
                     * line with the usual prefix/-n decoration; empty matches print
                     * nothing (the line above already counted — -o 'a*' on "bbb" is
                     * rc 0 and -c gives 1 with no output); -w's selection already ran,
                     * so only word-bounded matches land here */
                    long from = 0;
                    for (;;) {
                        long ms = -1, me = -1;
                        if (o->fixed) {
                            const char *h = line + from;
                            const char *at = o->icase ? strcasestr_fallback(h, pat) : strstr(h, pat);
                            if (at) { ms = (long)(at - line); me = ms + (long)strlen(pat); }
                            else break;
                        } else {
                            int r = wu_rx_search_ex(pat, line, from, o->icase, o->ere, &ms, &me);
                            if (r <= 0) break;
                        }
                        if (o->word) {
                            int bok = ms == 0 || !rx_word((unsigned char)line[ms - 1]);
                            int aok = !rx_word((unsigned char)line[me]); /* line[me] is NUL at the end */
                            if (!bok || !aok) {
                                if (!line[ms]) break; /* nothing left on this line */
                                from = ms + 1;
                                continue;
                            }
                        }
                        if (me == ms) { /* GNU skips empty matches in -o output */
                            if (!line[ms]) break;
                            from = ms + 1;
                            continue;
                        }
                        if (o->prefix) printf("%s:", path);
                        if (o->lineno) printf("%lld:", lineno);
                        fwrite(line + ms, 1, (size_t)(me - ms), stdout);
                        putchar('\n');
                        from = me;
                    }
                } else {
                    if (o->prefix) printf("%s:", path);
                    if (o->lineno) printf("%lld:", lineno);
                    puts(line);
                }
            }
        }
    }
    free(line);
    *hits = nhit;
    return 0;
}


static int grep_stream(const char *path, FILE *f, const char *pat, const GrepOpt *o, long long *hits);

/* -r: one file operand, and the directory walk it hangs from */
static int grep_file_path(const char *path, const char *pat, GrepOpt *o, int *matched_any) {
    FILE *f = wu_open_read(path);
    if (!f) { wu_print_open_error("grep", path); return 2; }
    long long hits;
    if (grep_stream(path, f, pat, o, &hits) < 0) { fclose(f); fputs("grep: bad pattern\n", stderr); return 2; }
    wu_close_read(f);
    if (o->count) printf("%lld\n", hits);
    if (o->lflag && hits > 0) puts(path);
    if (hits > 0) *matched_any = 1;
    return 0;
}

static int grep_dir(const char *dir, const char *pat, GrepOpt *o, int *matched_any) {
    int count = 0;
    WuEnt *e = wu_list_dir(dir, &count);
    if (!e) { fprintf(stderr, "grep: %s: cannot read\n", dir); return 2; }
    int rc = 0;
    for (int k = 0; k < count; k++) {
        if (!strcmp(e[k].name, ".") || !strcmp(e[k].name, "..")) continue;
        /* the printed prefix joins with '/', GNU's own spelling on windows too */
        size_t dl = strlen(dir);
        char *full = (char *)malloc(dl + strlen(e[k].name) + 2);
        if (!full) wu_die();
        sprintf(full, "%s%s%s", dir, (dl && dir[dl - 1] != '/' && dir[dl - 1] != '\\') ? "/" : "", e[k].name);
        if (e[k].isdir) rc |= grep_dir(full, pat, o, matched_any);
        else rc |= grep_file_path(full, pat, o, matched_any);
        free(full);
    }
    wu_free_ents(e, count);
    return rc;
}

int wu_grep(int argc, char **argv) {
    GrepOpt o = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    int nopfx = 0;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1] || strcmp(a, "-") == 0) break;
        for (const char *p = a + 1; *p; p++) {
            switch (*p) {
                case 'i': o.icase = 1; break;
                case 'v': o.invert = 1; break;
                case 'n': o.lineno = 1; break;
                case 'c': o.count = 1; break;
                case 'q': o.quiet = 1; break;
                case 'l': o.lflag = 1; break;
                case 'w': o.word = 1; break;
                case 'o': o.only = 1; break;
                case 'H': break; /* the filename prefix is already the default with files */
                case 'h': nopfx = 1; break;
                case 'E': o.ere = 1; break;
                case 'F': o.fixed = 1; break;
                case 'r': o.rec = 1; break;
                default:
                    fprintf(stderr, "grep: unknown flag -%c\n", *p);
                    return 2;
            }
        }
    }
    if (o.fixed) o.ere = 0;
    if (i >= argc) { fputs("grep: no pattern\n", stderr); return 2; }
    const char *pat = argv[i++];
    if (!o.fixed && wu_rx_match_ex(pat, "", o.icase, o.ere) < 0) {
        fputs("grep: bad pattern (see the subset in `wish --wu`'s usage)\n", stderr);
        return 2;
    }
    int files = argc - i;
    o.prefix = (files > 1 || o.rec) && !nopfx;
    int rc = 0, matched_any = 0;
    for (int k = i; k < argc; k++) {
        if (o.rec) {
            WuEnt ent;
            if (!wu_stat_ent(argv[k], argv[k], &ent)) {
                if (ent.isdir) { rc |= grep_dir(argv[k], pat, &o, &matched_any); continue; }
            }
        }
        rc |= grep_file_path(argv[k], pat, &o, &matched_any);
    }
    if (files == 0) {
        long long hits;
        if (grep_stream("stdin", stdin, pat, &o, &hits) < 0) { fputs("grep: bad pattern\n", stderr); return 2; }
        if (o.count) printf("%lld\n", hits);
        if (hits > 0) matched_any = 1;
    }
    if (rc) return rc;
    return matched_any ? 0 : 1;
}

