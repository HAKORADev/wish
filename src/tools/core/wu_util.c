/* wu_util.c — the shared half of the wtools applets (wish 0.5.0: one file per applet;
 * everything more than one applet uses lives here): the fs primitives, the stream
 * helpers, the regex and glob engines and the pure helpers the unit suite pins. */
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

/* ---- the shared types ---- */


/* ----------------------------------------------------------------------- grep --- */
/* Pattern subset: literal, ., * (on a literal/. /[class]), ^ and $ anchors, [class] with
 * ranges, negation and a literal ] as the first member, \x escapes; -E adds top-level |
 * alternation, + ? postfix and {m} {m,} {m,n} braces. -F is plain substring text. */

enum { RX_LIT, RX_ANY, RX_CLASS, RX_BOL, RX_EOL, RX_GROUP };

typedef struct RxNode {
    int type;
    int ch;                /* RX_LIT */
    long min, max;         /* repetition bounds; max < 0 means unbounded */
    unsigned char set[32]; /* RX_CLASS bitmap, 256 bits */
    int negate;
    struct Rx *alts[16];   /* RX_GROUP: the compiled group branches, freed by the owner */
    int nalts;
    int gidx;              /* RX_GROUP: capture number 1..9 in pattern order (0 = past
                            * the sed \1..\9 range: compiles, records no span) */
} RxNode;


#define RX_MAXNODES 256

#define RX_MAXDEPTH 8

typedef struct Rx { RxNode n[RX_MAXNODES]; int len; } Rx;


/* walks the set bits of one byte with a callback macro body (p = the offset) */
#define PSET_FOREACH(b, nb, body) do { \
        for (size_t _w = 0; _w < (nb); _w++) { \
            unsigned char _byte = (b)[_w]; \
            for (int _bit = 0; _byte; _bit++, _byte >>= 1) { \
                if (!(_byte & 1)) continue; \
                long _p = (long)_w * 8 + _bit; \
                { body } \
            } \
        } \
    } while (0)

static void seq_reach(const RxNode *nodes, int hi, const unsigned char *in, size_t nb,
                      const char *s, size_t slen, int icase, int depth, unsigned char *out);


/* ------------------------------------------------- capture recovery (r34) --- */
/* The pset engine knows THAT a match exists and how long it is, not WHICH path the
 * nodes took — captures need the path. After the engine pins the overall span, a
 * small backtracking matcher re-walks the winning branch from the match start with
 * the end pinned, recording each group's (start, end) per application (the LAST
 * application of a repeated group wins the span, glibc's rule for backref purposes).
 * Greedy order: the most repetitions first, the first alternation branch that lets
 * the whole match complete. Groups past 9 compile but record nothing (sed only
 * speaks \1..\9). */
typedef struct { long s[10], e[10]; } RxCaps; /* group 1..9 spans; -1 unset */

/* ---- local prototypes (the engine pieces recurse and interleave) ---- */

static int fnm_run(const char *pat, const char *s, int depth);
static int tr_esc(const char *s, int *used);
static void rx_free(Rx *r);
static int rx_add_atom(Rx *r, int type, int ch, int negate, const unsigned char *set);
static const char *rx_parse_class(const char *p, unsigned char *set, int *negate);
static int rx_split_alts(const char *pat, const char *br[], size_t brlen[], int maxbr);
static const char *rx_group_end(const char *q);
static const char *rx_group_end_bre(const char *q);
static int rx_compile_branch(Rx *r, const char *pat, int ere, int depth, int *gid);
static int rx_char_ok(const RxNode *nd, unsigned char c, int icase);
static void pset_set(unsigned char *b, long i);
static int pset_get(const unsigned char *b, long i);
static unsigned char *pset_new(size_t nb);
static void group_reach(const RxNode *nd, const unsigned char *in, size_t nb, const char *s, size_t slen, int icase, int depth, unsigned char *out);
static void node_reach(const RxNode *nd, const unsigned char *in, size_t nb, const char *s, size_t slen, int icase, int depth, unsigned char *out);
static void seq_reach(const RxNode *nodes, int hi, const unsigned char *in, size_t nb, const char *s, size_t slen, int icase, int depth, unsigned char *out);
static int bt_apply_once(const RxNode *nd, const char *s, size_t slen, long pos, int icase, RxCaps *c, int depth, long *ap);
static int bt_reps(const RxNode *m, const RxNode *seq, int hi, int j, long reps, const char *s, size_t slen, long pos, long pin, int icase, RxCaps *c, int depth, long *outpos);
static int bt_rest(const RxNode *nd, int hi, int j, const char *s, size_t slen, long pos, long pin, int icase, RxCaps *c, int depth, long *outpos);
static int rx_engine(const char *pat, const char *s, long from, int icase, int ere, long *mstart, long *mend, long *caps);


/* ----------------------------------------------------------- small helpers --- */

char *w2_strdup(const char *s) {
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (!p) wu_die();
    memcpy(p, s, n + 1);
    return p;
}


int w2_is_sep(char c) {
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}


int w2_foldcmp(const char *a, const char *b) {
    while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}


/* "12.3M"-style human size; the shared df/du formatter */
void w2_human(long long b, char *out, size_t n) {
    if (b < 0) { snprintf(out, n, "?"); return; }
    double v = (double)b;
    const char *units[] = { "K", "M", "G", "T" };
    int ui = 0;
    while (v >= 1024.0 && ui < 4) { v /= 1024.0; ui++; }
    if (ui == 0) snprintf(out, n, "%lld", b);
    /* GNU human_readable's shape (du -h / df -h / ls -h all print it): below 10 one
     * decimal ("4.0K"), at 10 and past it a whole number ("20K"), truncating like GNU */
    else if (v < 10.0) snprintf(out, n, "%.1f%s", v, units[ui - 1]);
    else snprintf(out, n, "%lld%s", (long long)v, units[ui - 1]);
}

void sb_putn(StrBuf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 64;
        while (b->n + n + 1 > nc) nc *= 2;
        char *p = (char *)realloc(b->s, nc);
        if (!p) wu_die();
        b->s = p;
        b->cap = nc;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}


FILE *w2_open_write(const char *path, int append) {
#ifdef _WIN32
    wchar_t *w = wish_utf16(path);
    if (!w) return NULL;
    FILE *f = _wfopen(w, append ? L"ab" : L"wb");
    free(w);
    return f;
#else
    return fopen(path, append ? "ab" : "wb");
#endif
}


/* --------------------------------------------------------- the -name glob --- */

/* one * ? [class] \esc against s; 1 match, 0 not, -1 malformed. The class grammar is the
 * grep subset's: ranges, !/^ negation, a leading ] is a literal member. */
static int fnm_run(const char *pat, const char *s, int depth) {
    if (depth > 128) return 0; /* pathological input ends, like the regex backtracker */
    while (*pat) {
        if (*pat == '*') {
            while (*pat == '*') pat++;
            if (!*pat) return 1;
            for (const char *t = s; ; t++) {
                if (fnm_run(pat, t, depth + 1) == 1) return 1;
                if (!*t) break;
            }
            return 0;
        }
        if (!*s) return 0;
        if (*pat == '?') { pat++; s++; continue; }
        if (*pat == '[') {
            const char *p = pat + 1;
            int neg = 0, hit = 0, first = 1, closed = 0;
            if (*p == '!' || *p == '^') { neg = 1; p++; }
            for (; *p; first = 0) {
                if (*p == ']' && !first) { closed = 1; p++; break; }
                int lo;
                if (*p == '\\' && p[1]) { p++; lo = (unsigned char)*p++; }
                else lo = (unsigned char)*p++;
                if (*p == '-' && p[1] && p[1] != ']') {
                    p++;
                    int hi;
                    if (*p == '\\' && p[1]) { p++; hi = (unsigned char)*p++; }
                    else hi = (unsigned char)*p++;
                    if (lo <= (unsigned char)*s && (unsigned char)*s <= hi) hit = 1;
                } else if (lo == (unsigned char)*s) hit = 1;
            }
            if (!closed) return -1;
            if (neg ? hit : !hit) return 0;
            pat = p;
            s++;
            continue;
        }
        if (*pat == '\\' && pat[1]) {
            if (*s != pat[1]) return 0;
            pat += 2;
            s++;
            continue;
        }
        if (*pat != *s) return 0;
        pat++;
        s++;
    }
    return *s == 0;
}


int wu_fnmatch(const char *pat, const char *s) {
    if (!pat || !s) return -1;
    return fnm_run(pat, s, 0);
}


void lb_init(LineBuf *b) { b->v = NULL; b->n = b->cap = 0; }


void lb_push(LineBuf *b, char *line) {
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 32;
        char **nv = (char **)realloc(b->v, (size_t)b->cap * sizeof(char *));
        if (!nv) wu_die();
        b->v = nv;
    }
    b->v[b->n++] = line;
}


void lb_free(LineBuf *b) {
    for (int i = 0; i < b->n; i++) free(b->v[i]);
    free(b->v);
}


/* reads every stream (argv[1..] are the files, argv[0] the applet name) into lines without
 * their '\n'; no operands means stdin, like GNU. final_nl (may be NULL) reports whether the
 * last line read ended with a newline — sed needs it to keep a missing trailing newline
 * through -i and through its stdout, like GNU. */
int read_streams(int argc, char **argv, const char *prog, LineBuf *b, int *final_nl) {
    int rc = 0;
    if (final_nl) *final_nl = 1;
    if (argc < 2) {
        char *raw = NULL;
        size_t cap = 0;
        while (wu_read_line(stdin, &raw, &cap)) {
            size_t n = strlen(raw);
            if (n && raw[n - 1] == '\n') raw[n - 1] = 0;
            else if (final_nl) *final_nl = 0;
            lb_push(b, raw);
            raw = NULL;
            cap = 0;
        }
        free(raw);
        return 0;
    }
    for (int k = 1; k < argc; k++) {
        FILE *f = wu_open_read(argv[k]);
        if (!f) { wu_print_open_error(prog, argv[k]); rc = 1; continue; }
        char *raw = NULL;
        size_t cap = 0;
        while (wu_read_line(f, &raw, &cap)) {
            size_t n = strlen(raw);
            if (n && raw[n - 1] == '\n') raw[n - 1] = 0;
            else if (final_nl) *final_nl = 0;
            lb_push(b, raw);
            raw = NULL;
            cap = 0;
        }
        free(raw);
        wu_close_read(f);
    }
    return rc;
}


/* --------------------------------------------------------- wave-3 helpers --- */

/* sort -h's human numbers: optional sign, decimal number, one size letter K M G T P E
 * (any case, 1024-based like GNU); trailing garbage is unparseable */
int wu_parse_hnum(const char *s, double *out) {
    char *end = NULL;
    double v = strtod(s, &end);
    if (end == s) return 0;
    int mult = 0;
    if (*end) {
        static const char su[] = "KMGTPE";
        const char *q = strchr(su, toupper((unsigned char)*end));
        if (!q || end[1]) return 0;
        mult = (int)(q - su) + 1;
        end++;
    }
    if (*end) return 0;
    for (; mult > 0; mult--) v *= 1024.0;
    *out = v;
    return 1;
}


/* uniq's -f/-s skip: N blank-separated fields (leading blanks first), then N more chars */
const char *wu_uniq_skip(const char *s, long fields, long chars) {
    while (fields-- > 0) {
        while (*s == ' ' || *s == '\t') s++;
        while (*s && *s != ' ' && *s != '\t') s++;
    }
    while (chars-- > 0 && *s) s++;
    return s;
}


/* -k N sorts from field N (1-based) to the end of the line. With -t C the fields split on
 * single occurrences of C (probed on GNU 9.7: -k2 starts after the FIRST separator and
 * runs to the end of the line — "a:b:c" -k2 is "b:c"; a leading separator starts field 2
 * but leaves -k1 sorting as the whole line, GNU's whole-line key optimisation; a line with
 * fewer fields sorts with an empty key). Without -t fields are blank-separated like GNU's
 * default. Exported pure for the unit harness; sort_key feeds it the parsed globals. */
const char *wu_sort_key_ex(const char *s, long k, int has_sep, char sep) {
    if (k < 2) return s;
    const char *p = s;
    if (has_sep) {
        int field = 1;
        while (field < k && *p) {
            if (*p == sep) field++;
            p++;
        }
        return p;
    }
    int field = 1;
    while (*p == ' ' || *p == '\t') p++;
    while (field < k && *p) {
        while (*p && *p != ' ' && *p != '\t') p++;
        while (*p == ' ' || *p == '\t') p++;
        field++;
    }
    return p;
}


/* ----------------------------------------------------------- small helpers --- */

char *w3_strdup(const char *s) {
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (!p) wu_die();
    memcpy(p, s, n + 1);
    return p;
}


/* reads every stream (argv[1..] are the files, argv[0] the applet name) into lines without
 * their '\n'; no operands means stdin, like GNU */
int w3_read_streams(int argc, char **argv, const char *prog, LineBuf *b) {
    int rc = 0;
    if (argc < 2) {
        char *raw = NULL;
        size_t cap = 0;
        while (wu_read_line(stdin, &raw, &cap)) {
            size_t n = strlen(raw);
            if (n && raw[n - 1] == '\n') raw[n - 1] = 0;
            lb_push(b, raw);
            raw = NULL;
            cap = 0;
        }
        free(raw);
        return 0;
    }
    for (int k = 1; k < argc; k++) {
        FILE *f = wu_open_read(argv[k]);
        if (!f) { wu_print_open_error(prog, argv[k]); rc = 1; continue; }
        char *raw = NULL;
        size_t cap = 0;
        while (wu_read_line(f, &raw, &cap)) {
            size_t n = strlen(raw);
            if (n && raw[n - 1] == '\n') raw[n - 1] = 0;
            lb_push(b, raw);
            raw = NULL;
            cap = 0;
        }
        free(raw);
        fclose(f);
    }
    return rc;
}


/* ------------------------------------------------------------ cut --- */
/* Honest scope: -b/-c LIST (byte-based both — a -c is not character-wise through UTF-8),
 * -d DELIM (one byte), -f LIST, -s. Lists are 1-based N, N-, -M, N-M; output always comes in
 * ascending order like GNU's, whatever the list said. */

int wu_ranges_parse(const char *spec, WuRange **out) {
    *out = NULL;
    if (!*spec) return -1;
    int n = 1;
    for (const char *p = spec; *p; p++)
        if (*p == ',') n++;
    WuRange *r = (WuRange *)malloc((size_t)n * sizeof(WuRange));
    if (!r) wu_die();
    const char *p = spec;
    int k = 0;
    while (*p) {
        char *end = NULL;
        long lo, hi;
        if (*p >= '0' && *p <= '9') {
            lo = strtol(p, &end, 10);
            p = end;
            if (*p == '-') {
                p++;
                if (*p >= '0' && *p <= '9') { hi = strtol(p, &end, 10); p = end; }
                else hi = 0x7fffffffL;
            } else {
                hi = lo;
            }
        } else if (*p == '-') {
            p++;
            if (*p >= '0' && *p <= '9') { hi = strtol(p, &end, 10); p = end; }
            else { free(r); return -1; }
            lo = 1;
        } else {
            free(r);
            return -1;
        }
        if (lo < 1 || hi < lo) { free(r); return -1; }
        r[k].lo = lo;
        r[k].hi = hi;
        k++;
        if (*p == ',') p++;
        else if (*p) { free(r); return -1; }
    }
    /* sort by lo, then merge overlapping or adjacent ranges */
    for (int a = 1; a < k; a++) {
        WuRange t = r[a];
        int b = a - 1;
        while (b >= 0 && r[b].lo > t.lo) { r[b + 1] = r[b]; b--; }
        r[b + 1] = t;
    }
    int m = 0;
    for (int a = 1; a < k; a++) {
        if (r[a].lo <= r[m].hi + 1) {
            if (r[a].hi > r[m].hi) r[m].hi = r[a].hi;
        } else {
            r[++m] = r[a];
        }
    }
    *out = r;
    return m + 1;
}


/* ------------------------------------------------------------ tr --- */
/* Honest scope: literals, a-z ranges (raw endpoints), \n \t \r \a \b \f \v \\ and \NNN octal
 * escapes; -d deletes, -s squeezes, -c complements SET1. [:class:] and [c*n] repeats are
 * rejected with an honest error, never mis-read. Sets are byte sets. */

static int tr_esc(const char *s, int *used) {
    char c = s[1];
    *used = 2;
    switch (c) {
        case '\\': return '\\';
        case 'a': return '\a';
        case 'b': return '\b';
        case 'f': return '\f';
        case 'n': return '\n';
        case 'r': return '\r';
        case 't': return '\t';
        case 'v': return '\v';
        case '0': case '1': case '2': case '3':
        case '4': case '5': case '6': case '7': {
            int v = 0, d = 0;
            const char *p = s + 1;
            while (d < 3 && *p >= '0' && *p <= '7') { v = v * 8 + (*p - '0'); p++; d++; }
            *used = 1 + d;
            return v & 0xff;
        }
        default:
            return -1; /* unknown escapes are errors, like GNU */
    }
}


int wu_tr_build(const char *s, unsigned char present[256], unsigned char ordered[256], int *nordered) {
    memset(present, 0, 256);
    *nordered = 0;
    /* the two bracket forms GNU knows are not in the subset: reject them up front */
    for (const char *p = s; *p; p++) {
        if (p[0] == '[') {
            const char *close = strchr(p + 1, ']');
            if (!close) continue; /* an unclosed [ is a literal, like GNU's */
            if (p[1] == ':') return -2;
            for (const char *q = p + 1; q < close; q++)
                if (*q == '*') return -2;
        }
    }
    const char *p = s;
    while (*p) {
        int c, used = 0;
        if (*p == '\\' && p[1]) {
            c = tr_esc(p, &used);
            if (c < 0) return -1;
            p += used;
            /* an escape is never a range endpoint in this subset */
            if (!present[c & 0xff]) {
                present[c & 0xff] = 1;
                ordered[(*nordered)++] = (unsigned char)c;
            }
            continue;
        }
        if (p[1] == '-' && p[2] && p[2] != '\\') {
            int lo = (unsigned char)p[0], hi = (unsigned char)p[2];
            if (lo > hi) return -1;
            for (int b = lo; b <= hi; b++)
                if (!present[b]) { present[b] = 1; ordered[(*nordered)++] = (unsigned char)b; }
            p += 3;
            continue;
        }
        c = (unsigned char)*p++;
        if (!present[c]) { present[c] = 1; ordered[(*nordered)++] = (unsigned char)c; }
    }
    return 0;
}


/* ------------------------------------------------------------ env --- */
/* Honest scope: with no command the environment prints; with a command it runs after applying
 * -i (empty base), -u NAME and NAME=VALUE tweaks. The merge itself is the pure wu_env_apply,
 * pinned by tests; each branch only owns the base snapshot and the spawn. */

int wu_env_apply(char *const *base, int nbase, int empty_base,
                 char *const *unsets, int nunsets, char *const *sets, int nsets,
                 char **out, int maxout) {
    int n = 0;
    if (!empty_base) {
        for (int k = 0; k < nbase && n < maxout; k++) out[n++] = w3_strdup(base[k]);
    }
    for (int k = 0; k < nunsets; k++) {
        size_t nl = strlen(unsets[k]);
        for (int j = 0; j < n; j++) {
            if (strncmp(out[j], unsets[k], nl) == 0 && out[j][nl] == '=') {
                free(out[j]);
                out[j] = out[--n];
                j--;
            }
        }
    }
    for (int k = 0; k < nsets && n < maxout; k++) {
        const char *eq = strchr(sets[k], '=');
        if (!eq || eq == sets[k]) continue;
        size_t nl = (size_t)(eq - sets[k]);
        int replaced = 0;
        for (int j = 0; j < n; j++) {
            if (strncmp(out[j], sets[k], nl) == 0 && out[j][nl] == '=') {
                free(out[j]);
                out[j] = w3_strdup(sets[k]);
                replaced = 1;
                break;
            }
        }
        if (!replaced) out[n++] = w3_strdup(sets[k]);
    }
    return n;
}


/* ----------------------------------------------------------- small helpers --- */

char *w4_strdup(const char *s) {
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (!p) wu_die();
    memcpy(p, s, n + 1);
    return p;
}


/* reads all of f into one growing buffer (terminal-scale inputs); NUL-terminated on top */
char *w4_slurp(FILE *f, size_t *len) {
    size_t cap = 65536, n = 0;
    char *all = (char *)malloc(cap);
    if (!all) wu_die();
    size_t got;
    while ((got = fread(all + n, 1, cap - n - 1, f)) > 0) {
        n += got;
        if (n + 1 >= cap) {
            cap *= 2;
            char *p = (char *)realloc(all, cap);
            if (!p) wu_die();
            all = p;
        }
    }
    all[n] = 0;
    *len = n;
    return all;
}


/* the current working directory as UTF-8 (the caller frees); NULL on failure */
char *w4_cwd(void) {
#ifdef _WIN32
    wchar_t buf[W4_PATH_MAX];
    DWORD n = GetCurrentDirectoryW(W4_PATH_MAX, buf);
    if (n == 0 || n >= W4_PATH_MAX) return NULL;
    return wish_utf8(buf);
#else
    char buf[W4_PATH_MAX];
    if (!getcwd(buf, sizeof buf)) return NULL;
    return w4_strdup(buf);
#endif
}


/* ------------------------------------------------- the path normalizer (pure) --- */
/* Lexical canonicalization shared by realpath and readlink -f: makes `path` absolute against
 * `cwd`, drops "." and empty components, resolves ".." (popping at the root only for absolute
 * paths), collapses repeated separators and trailing slashes. win selects the flavour: the
 * output separator is "\" and a "C:" style drive prefix is kept; the POSIX flavour keeps "/".
 * Returns 0 with the result in out, -1 when the buffer would overflow or the input is not a
 * usable path, -2 for a drive-relative operand ("C:file" — Windows would resolve it against
 * that drive's own current directory, which we do not track). */
int wu_path_normalize(const char *path, const char *cwd, int win, char *out, size_t outn) {
    char sep = win ? '\\' : '/';
    /* 1. absolute base: the drive prefix, a UNC share, "/" or the cwd */
    char base[W4_PATH_MAX];
    const char *rest = path;
    if (win && path[0] && path[1] == ':') {
        if (path[2] && path[2] != '/' && path[2] != '\\') return -2;
        base[0] = path[0];
        base[1] = ':';
        base[2] = 0;
        rest = path + 2;
    } else if (win && path[0] == '\\' && path[1] == '\\') {
        /* UNC \\server\share: kept verbatim as the root, components after it normalize */
        const char *p = path + 2;
        while (*p && *p != '\\' && *p != '/') p++;
        if (!*p) return -1; /* "\\server" alone is not a usable root */
        const char *q = p + 1;
        while (*q && *q != '\\' && *q != '/') q++;
        size_t n = (size_t)(q - path);
        if (n >= sizeof base) return -1;
        memcpy(base, path, n);
        base[n] = 0;
        rest = *q ? q + 1 : q;
    } else if ((win && (path[0] == '/' || path[0] == '\\')) || (!win && path[0] == '/')) {
        base[0] = sep;
        base[1] = 0;
        if (win) rest = path; /* the walk eats the separators */
        else rest = path;
    } else {
        /* relative: prepend the cwd; a missing cwd is an honest failure */
        if (!cwd || !*cwd) return -1;
        size_t n = strlen(cwd);
        /* strip trailing separators but never bare the root: POSIX keeps "/", a Windows
         * drive keeps "C:\", a UNC share keeps its last separator */
        size_t minkeep = 1;
        if (win) minkeep = (cwd[0] == '\\' && cwd[1] == '\\') ? 1 : 3;
        while (n > minkeep && (cwd[n - 1] == '/' || (win && cwd[n - 1] == '\\'))) n--;
        if (n >= sizeof base) return -1;
        memcpy(base, cwd, n);
        base[n] = 0;
        rest = path;
    }
    /* 2. split the base into its un-poppable root and its own components, then walk the
     * rest: "." drops, ".." pops the rest stack, else the base's last component (an
     * absolute path can climb into its own prefix), else stays for a relative path */
    size_t rootlen;
    if (!win) rootlen = (base[0] == '/') ? 1 : 0;
    else if (base[0] == '\\' && base[1] == '\\') rootlen = strlen(base); /* the UNC share */
    else rootlen = (base[2] == '\\') ? 3 : 2;                            /* "C:\" or "C:" */
    const char *bcomps[128];
    size_t bclens[128];
    int nbase = 0;
    for (const char *p = base + rootlen; *p; ) {
        while (*p == sep) p++;
        if (!*p) break;
        bcomps[nbase] = p;
        while (*p && *p != sep) p++;
        bclens[nbase] = (size_t)(p - bcomps[nbase]);
        nbase++;
    }
    const char *comps[128];
    size_t clens[128];
    int nc = 0;
    int absolute = rootlen > 0;
    while (*rest) {
        if (win) { while (*rest == '/' || *rest == '\\') rest++; }
        else { while (*rest == '/') rest++; }
        if (!*rest) break;
        const char *start = rest;
        while (*rest && *rest != '/' && !(win && *rest == '\\')) rest++;
        size_t n = (size_t)(rest - start);
        if (n == 1 && start[0] == '.') continue;
        if (n == 2 && start[0] == '.' && start[1] == '.') {
            if (nc > 0) nc--;
            else if (absolute && nbase > 0) nbase--;
            else if (!absolute) { comps[nc] = ".."; clens[nc] = 2; nc++; }
            continue;
        }
        if (nc >= 128) return -1;
        comps[nc] = start;
        clens[nc] = n;
        nc++;
    }
    /* 3. rejoin: root + the base's remaining components + the walked ones */
    size_t need = rootlen + 2;
    for (int k = 0; k < nbase; k++) need += bclens[k] + 1;
    for (int k = 0; k < nc; k++) need += clens[k] + 1;
    if (need > outn) return -1;
    memcpy(out, base, rootlen);
    size_t w = rootlen;
    for (int k = 0; k < nbase; k++) {
        if (w > 0 && out[w - 1] != sep) out[w++] = sep;
        memcpy(out + w, bcomps[k], bclens[k]);
        w += bclens[k];
    }
    for (int k = 0; k < nc; k++) {
        if (w > 0 && out[w - 1] != sep) out[w++] = sep;
        memcpy(out + w, comps[k], clens[k]);
        w += clens[k];
    }
    if (w == 0) out[w++] = sep; /* a relative path that normalized to empty is the root cwd */
    if (win && w == 2 && out[1] == ':') out[w++] = sep; /* "C:" stays "C:\" */
    if (!win && w == 0) out[w++] = '/';
    out[w] = 0;
    return 0;
}


/* ------------------------------------------------------- realpath --- */
/* Honest scope: absolute + "."/".." resolution; default requires every component but the
 * last to exist, -e requires all, -m checks nothing. POSIX follows symlinks through
 * realpath(3); Windows does not follow symlinks (see the header note). */

#ifdef _WIN32
/* the component-existence walk for the Windows branch: `abs` is a normalized absolute path;
 * upto_all checks every component (realpath -e), otherwise all but the last. 0 exists,
 * -1 a component is missing, -2 the check itself failed (allocation). */
int w4_win_exists(const char *abs, int upto_all) {
    int n = (int)strlen(abs);
    char *probe = (char *)malloc((size_t)n + 2);
    if (!probe) return -2;
    int rc = 0;
    for (int i = 0; i <= n; i++) {
        if (abs[i] == '\\' || abs[i] == '\0') {
            int last = (i == n);
            int is_drive_root = (i <= 3 && abs[1] == ':'); /* "C:" or "C:\" */
            int is_unc_root = (abs[0] == '\\' && abs[1] == '\\');
            if (!is_drive_root && !is_unc_root && (upto_all || !last)) {
                probe[i] = 0;
                wchar_t *w = wish_utf16(probe);
                if (!w) { free(probe); return -2; }
                DWORD at = GetFileAttributesW(w);
                free(w);
                if (at == INVALID_FILE_ATTRIBUTES) { rc = -1; break; }
            }
            probe[i] = abs[i];
        } else probe[i] = abs[i];
    }
    free(probe);
    return rc;
}
#endif


/* the POSIX canonicalizer behind realpath's default mode and readlink -f: realpath(3) when
 * everything exists, else (GNU's all-but-last rule) the canonical parent plus the tail.
 * 0 ok with out filled, -1 on failure (errno preserved for the caller's message).
 * POSIX-only: realpath(3) has no mingw declaration (the CI lesson from round 29's
 * windows.h — the Windows flavour stays lexical). */
#if !defined(_WIN32)
int w4_canon_posix(const char *in, char *out, size_t outn) {
    char *r = realpath(in, NULL);
    if (r) {
        int ok = snprintf(out, outn, "%s", r) < (int)outn;
        free(r);
        return ok ? 0 : -1;
    }
    int saved = errno;
    if (saved != ENOENT) return -1;
    /* GNU's default mode lets the LAST component be missing: canonicalize the parent
     * and append the tail (readlink -f semantics) */
    const char *slash = strrchr(in, '/');
    if (!slash) {
        char *rd = realpath(".", NULL);
        if (rd && strlen(rd) + strlen(in) + 2 <= outn) {
            snprintf(out, outn, "%s/%s", rd, in);
            free(rd);
            return 0;
        }
        free(rd);
        return -1;
    }
    if (slash == in) {
        char *rd = realpath("/", NULL);
        if (rd) {
            int ok = snprintf(out, outn, "/%s", slash + 1) < (int)outn;
            free(rd);
            return ok ? 0 : -1;
        }
        return -1;
    }
    size_t dl = (size_t)(slash - in);
    char *dir = (char *)malloc(dl + 1);
    if (!dir) return -1;
    memcpy(dir, in, dl);
    dir[dl] = 0;
    char *rd = realpath(dir, NULL);
    int ok = 0;
    if (rd) {
        const char *tail = slash + 1;
        if (!tail[0]) ok = snprintf(out, outn, "%s", rd) < (int)outn;
        else if (strlen(rd) + strlen(tail) + 2 <= outn) ok = snprintf(out, outn, "%s/%s", rd, tail) < (int)outn;
    }
    free(rd);
    free(dir);
    return ok ? 0 : -1;
}
#endif /* !_WIN32 */


/* ------------------------------------------------------------ xargs --- */
/* Builds command lines from stdin items. Default splits on whitespace runs without quote
 * processing; -0 and -d C take exact items. -n N caps items per invocation, -I STR substitutes
 * per trimmed line, -r skips an empty run, -t traces to stderr. The default command is our own
 * echo applet (GNU defaults to /bin/echo). Child exits 1-125 map to 123 at the end; a child's
 * own 126/127 stops the run and is returned directly. */

/* the whitespace splitter (pure, pinned by tests): NUL-terminates each item in place, fills
 * items[0..cap-1], returns the item count */
int wu_xargs_split(char *buf, char **items, int cap) {
    int n = 0;
    char *p = buf;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
        if (!*p) break;
        if (n < cap) items[n] = p;
        n++;
        while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') p++;
        if (*p) *p++ = 0;
    }
    return n;
}


void wu_die(void) { fputs("wish: out of memory\n", stderr); exit(2); }


/* --------------------------------------------------------------- shared streams --- */

/* Opens a UTF-8 path for reading; "-" means stdin. NULL on failure (caller prints). */
FILE *wu_open_read(const char *path) {
    if (strcmp(path, "-") == 0) return stdin;
#ifdef _WIN32
    wchar_t *w = wish_utf16(path);
    if (!w) return NULL;
    FILE *f = _wfopen(w, L"rb");
    free(w);
    return f;
#else
    return fopen(path, "rb");
#endif
}


void wu_close_read(FILE *f) { if (f && f != stdin) fclose(f); }


void wu_print_open_error(const char *prog, const char *path) {
    fprintf(stderr, "%s: %s: cannot open\n", prog, path);
}


/* reads one '\n'-terminated line into a growable buffer; the '\n' is kept so byte counts stay
 * exact for wc. Returns 0 at EOF with nothing read; the buffer persists across calls.
 * Shared by sort, uniq, sed and tee — they walk the same streams. */
int wu_read_line(FILE *f, char **out, size_t *cap) {
    if (!*out) {
        *cap = 256;
        *out = (char *)malloc(*cap);
        if (!*out) wu_die();
    }
    size_t n = 0;
    int c;
    while ((c = fgetc(f)) != EOF) {
        if (n + 2 > *cap) {
            *cap *= 2;
            char *p = (char *)realloc(*out, *cap);
            if (!p) wu_die();
            *out = p;
        }
        (*out)[n++] = (char)c;
        if (c == '\n') break;
    }
    (*out)[n] = 0;
    return n > 0;
}


/* parses the count options with GNU's permutation: flags are honoured wherever they appear
 * and the operand indices land in ops[0..*nops-1] in order. *n is the line count, *bytes the
 * byte count (-1 when -c was not given). Returns -1 on a malformed flag. "--" ends the
 * flags; everything after it is an operand even when dash-like. */
int count_opt(int argc, char **argv, const char *prog, long *n, long *bytes,
                     int *quiet, int *verbose, int *ops, int *nops) {
    int i = 1;
    *n = 10;
    *bytes = -1;
    *quiet = 0;
    *verbose = 0;
    *nops = 0;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--") == 0) { i++; break; }
        if (a[0] == '-' && a[1]) {
        if (strcmp(a, "-q") == 0) { *quiet = 1; *verbose = 0; continue; }
        if (strcmp(a, "-v") == 0) { *verbose = 1; *quiet = 0; continue; }
        if (strcmp(a, "-n") == 0) {
            if (i + 1 >= argc || !argv[i + 1][0] || argv[i + 1][0] == '-') {
                fprintf(stderr, "%s: -n needs a number\n", prog);
                return -1;
            }
            *n = atol(argv[++i]);
            *bytes = -1;
        } else if (a[1] == 'n' && a[2]) {
            *n = atol(a + 2);
            *bytes = -1;
        } else if (strcmp(a, "-c") == 0) {
            if (i + 1 >= argc || !argv[i + 1][0] || argv[i + 1][0] == '-') {
                fprintf(stderr, "%s: -c needs a number of bytes\n", prog);
                return -1;
            }
            *bytes = atol(argv[++i]);
        } else if (a[1] == 'c' && a[2]) {
            *bytes = atol(a + 2);
        } else if (a[1] >= '0' && a[1] <= '9') { /* GNU's head -5 form */
            *n = atol(a + 1);
            *bytes = -1;
        } else {
            fprintf(stderr, "%s: unknown flag %s\n", prog, a);
            return -1;
        }
        continue;
        }
        ops[(*nops)++] = i; /* an operand */
    }
    for (; i < argc; i++) ops[(*nops)++] = i; /* after "--": everything is an operand */
    if (*n < 0) *n = 0;
    if (*bytes < 0 && *bytes != -1) *bytes = 0;
    return 0;
}


/* ------------------------------------------------------------------------- wc --- */

/* the UTF-8 step counter behind -m: a complete sequence counts one character. GNU in a
 * UTF-8 locale counts an invalid or truncated sequence as ZERO characters (probed against
 * GNU coreutils 9.7: '\xff' -> 0, 'a\xffb' -> 2, 'a\xe4\xb8' -> 1); the partial/want pair
 * carries the in-flight sequence across calls, so the stream loop and the buffer helper
 * share one implementation. */
void wc_utf8_step(unsigned char c, int *partial, int *want, long long *chars) {
    if (*partial > 0) {
        if (c >= 0x80 && c <= 0xBF) {
            if (++*partial == *want) { (*chars)++; *partial = 0; }
            return;
        }
        *partial = 0; /* the abandoned sequence counts zero, like GNU */
        if (c < 0x80) { (*chars)++; return; }
    }
    if (c < 0x80) { (*chars)++; return; }
    if (c >= 0xC2 && c <= 0xDF) { *partial = 1; *want = 2; return; }
    if (c >= 0xE0 && c <= 0xEF) { *partial = 1; *want = 3; return; }
    if (c >= 0xF0 && c <= 0xF4) { *partial = 1; *want = 4; return; }
    /* a stray continuation or a bad lead counts zero, like GNU */
}


long long wu_utf8_count_chars(const char *p, size_t n) {
    long long chars = 0;
    int partial = 0, want = 0;
    for (size_t k = 0; k < n; k++) wc_utf8_step((unsigned char)p[k], &partial, &want, &chars);
    return chars; /* a sequence truncated by the end counts zero, like GNU */
}


static void rx_free(Rx *r) {
    if (!r) return;
    for (int i = 0; i < r->len; i++)
        for (int k = 0; k < r->n[i].nalts; k++) rx_free(r->n[i].alts[k]);
    free(r);
}


static int rx_add_atom(Rx *r, int type, int ch, int negate, const unsigned char *set) {
    if (r->len >= RX_MAXNODES) return -1;
    RxNode *n = &r->n[r->len++];
    memset(n, 0, sizeof *n);
    n->type = type; n->ch = ch; n->min = 1; n->max = 1; n->negate = negate;
    if (set) memcpy(n->set, set, 32);
    return 0;
}


/* parses one [...] class; p points at the char after '['; returns the char after ']' or NULL */
static const char *rx_parse_class(const char *p, unsigned char *set, int *negate) {
    memset(set, 0, 32);
    *negate = 0;
    if (*p == '^' || *p == '!') { *negate = 1; p++; }
    int first = 1;
    for (; *p; first = 0) {
        if (*p == ']' && !first) return p + 1;
        int lo;
        if (*p == '\\' && p[1]) { p++; lo = (unsigned char)*p++; }
        else lo = (unsigned char)*p++;
        if (*p == '-' && p[1] && p[1] != ']') {
            p++;
            int hi;
            if (*p == '\\' && p[1]) { p++; hi = (unsigned char)*p++; }
            else hi = (unsigned char)*p++;
            if (hi < lo) return NULL;
            for (int c = lo; c <= hi; c++) set[c >> 3] |= (unsigned char)(1 << (c & 7));
        } else {
            set[lo >> 3] |= (unsigned char)(1 << (lo & 7));
        }
    }
    return NULL; /* ran off the end: unmatched [ */
}


/* splits a pattern on its top-level | (paren-, class- and escape-aware, the ERE rule);
 * fills br[]/brlen[] and returns the branch count, or -1 when the caps are exceeded */
static int rx_split_alts(const char *pat, const char *br[], size_t brlen[], int maxbr) {
    const char *p = pat;
    int nbr = 0;
    int inclass = 0, pdepth = 0;
    br[0] = p;
    for (; *p; p++) {
        if (*p == '[') inclass = 1;
        else if (*p == ']') inclass = 0;
        else if (*p == '\\' && p[1]) p++;
        else if (!inclass && *p == '(') pdepth++;
        else if (!inclass && *p == ')' && pdepth > 0) pdepth--;
        else if (!inclass && *p == '|' && pdepth == 0) {
            if (nbr == maxbr - 1) return -1;
            brlen[nbr] = (size_t)(p - br[nbr]);
            nbr++;
            br[nbr] = p + 1;
        }
    }
    brlen[nbr] = strlen(br[nbr]);
    return nbr + 1;
}


/* scans to the ')' matching the '(' at q (class- and escape-aware); NULL when unterminated */
static const char *rx_group_end(const char *q) {
    const char *p = q + 1;
    int inclass = 0, depth = 1;
    for (; *p; p++) {
        if (*p == '[') inclass = 1;
        else if (*p == ']') inclass = 0;
        else if (*p == '\\' && p[1]) p++;
        else if (!inclass && *p == '(') depth++;
        else if (!inclass && *p == ')') {
            if (--depth == 0) return p;
        }
    }
    return NULL;
}


/* scans to the '\)' matching the '\(' at q (class-aware); NULL when unterminated.
 * Returns the pointer AT the backslash; the caller steps past '\)'. */
static const char *rx_group_end_bre(const char *q) {
    const char *p = q + 2;
    int inclass = 0, depth = 1;
    for (; *p; p++) {
        if (*p == '[') inclass = 1;
        else if (*p == ']') inclass = 0;
        else if (*p == '\\' && p[1]) {
            if (!inclass && p[1] == '(') { depth++; p++; continue; }
            if (!inclass && p[1] == ')') {
                if (--depth == 0) return p;
                p++;
                continue;
            }
            p++;
        }
    }
    return NULL;
}


/* compiles one alternation branch (no top-level | here; groups recurse); -1 on a
 * malformed pattern. depth caps the group nesting. gid is the pattern-wide capture
 * counter (groups number in encounter order, POSIX's rule); NULL when captures do
 * not matter. */
static int rx_compile_branch(Rx *r, const char *pat, int ere, int depth, int *gid) {
    r->len = 0;
    if (depth > RX_MAXDEPTH) return -1;
    const char *p = pat;
    while (*p) {
        if (r->len >= RX_MAXNODES - 1) return -1;
        if (*p == '*' || (ere && (*p == '+' || *p == '?'))) return -1; /* nothing to repeat */
        if (!ere && *p == '\\' && p[1] == '(') {
            /* BRE capture group: \( ... \) (round 34; the old literal behaviour is
             * gone — GNU grep/sed always spoke groups here). No | inside: POSIX BRE
             * has no alternation, GNU's \| stays out of the honest subset. */
            const char *close = rx_group_end_bre(p);
            if (!close) return -1; /* unmatched \( */
            size_t inner = (size_t)(close - p - 2);
            if (inner >= 512) return -1;
            char gbuf[512];
            memcpy(gbuf, p + 2, inner);
            gbuf[inner] = 0;
            if (r->len >= RX_MAXNODES - 1) return -1;
            RxNode *nd = &r->n[r->len];
            memset(nd, 0, sizeof *nd);
            nd->type = RX_GROUP;
            nd->min = 1; nd->max = 1;
            if (gid) {
                int idx = ++(*gid);
                nd->gidx = idx <= 9 ? idx : 0;
            }
            Rx *sub = (Rx *)calloc(1, sizeof(Rx));
            if (!sub) wu_die();
            if (rx_compile_branch(sub, gbuf, ere, depth + 1, gid) < 0) { rx_free(sub); return -1; }
            nd->alts[nd->nalts++] = sub;
            r->len++;
            p = close + 2;
        } else if (!ere && (*p == '(' || *p == ')')) {
            if (rx_add_atom(r, RX_LIT, (unsigned char)*p, 0, NULL)) return -1;
            p++;
            continue;
        } else if (ere && *p == ')') {
            /* an unmatched ) is a literal under -E (GNU grep's documented behaviour;
             * an unmatched ( still errors below) */
            if (rx_add_atom(r, RX_LIT, (unsigned char)*p, 0, NULL)) return -1;
            p++;
            continue;
        } else if (ere && *p == '(') {
            const char *close = rx_group_end(p);
            if (!close) return -1; /* unmatched ( */
            size_t inner = (size_t)(close - p - 1);
            if (inner >= 512) return -1;
            char gbuf[512];
            memcpy(gbuf, p + 1, inner);
            gbuf[inner] = 0;
            /* the group content is its own alternation */
            const char *gbr[16];
            size_t gbrlen[16];
            int ng = rx_split_alts(gbuf, gbr, gbrlen, 16);
            if (ng < 0) return -1;
            if (r->len >= RX_MAXNODES - 1) return -1;
            RxNode *nd = &r->n[r->len];
            memset(nd, 0, sizeof *nd);
            nd->type = RX_GROUP;
            nd->min = 1; nd->max = 1;
            if (gid) { /* capture number in encounter order, 1..9 like sed's refs */
                int idx = ++(*gid);
                nd->gidx = idx <= 9 ? idx : 0;
            }
            for (int b = 0; b < ng; b++) {
                Rx *sub = (Rx *)calloc(1, sizeof(Rx));
                if (!sub) wu_die();
                char piece[512];
                if (gbrlen[b] >= sizeof piece) { rx_free(sub); return -1; }
                memcpy(piece, gbr[b], gbrlen[b]);
                piece[gbrlen[b]] = 0;
                if (rx_compile_branch(sub, piece, ere, depth + 1, gid) < 0) { rx_free(sub); return -1; }
                if (nd->nalts >= 16) { rx_free(sub); return -1; }
                nd->alts[nd->nalts++] = sub;
            }
            r->len++;
            p = close + 1;
        } else if (*p == '^') {
            if (r->len != 0) return -1; /* ^ only anchors the whole branch, like GNU BRE */
            if (rx_add_atom(r, RX_BOL, 0, 0, NULL)) return -1;
            p++;
            continue;
        } else if (*p == '$') {
            if (p[1]) return -1; /* $ only anchors the end */
            if (rx_add_atom(r, RX_EOL, 0, 0, NULL)) return -1;
            p++;
            continue;
        } else if (*p == '.') {
            if (rx_add_atom(r, RX_ANY, 0, 0, NULL)) return -1;
            p++;
        } else if (*p == '[') {
            unsigned char set[32];
            int neg;
            const char *q = rx_parse_class(p + 1, set, &neg);
            if (!q) return -1;
            if (rx_add_atom(r, RX_CLASS, 0, neg, set)) return -1;
            p = q;
        } else if (*p == '\\') {
            if (!p[1]) return -1; /* a trailing backslash is malformed, like GNU grep */
            if (rx_add_atom(r, RX_LIT, (unsigned char)p[1], 0, NULL)) return -1;
            p += 2;
        } else {
            if (rx_add_atom(r, RX_LIT, (unsigned char)*p, 0, NULL)) return -1;
            p++;
        }
        /* postfix operators on the atom just added */
        RxNode *last = &r->n[r->len - 1];
        if (*p == '*') { last->min = 0; last->max = -1; p++; }
        else if (ere && *p == '+') { last->min = 1; last->max = -1; p++; }
        else if (ere && *p == '?') { last->min = 0; last->max = 1; p++; }
        else if (ere && *p == '{') {
            long m = 0, mx = -2; /* -2: no upper bound given yet */
            int digits = 0, comma = 0;
            p++;
            while (*p >= '0' && *p <= '9') { m = m * 10 + (*p - '0'); p++; digits = 1; }
            if (*p == ',') { comma = 1; p++; mx = -1; /* {m,} is unbounded */
                while (*p >= '0' && *p <= '9') { if (mx < 0) mx = 0; mx = mx * 10 + (*p - '0'); p++; }
            }
            if (*p != '}' || !digits || (mx >= 0 && mx < m)) return -1;
            (void)comma;
            p++;
            last->min = m;
            last->max = (mx == -2) ? m : mx;
        }
        if (last->max >= 0 && last->max < last->min) return -1;
    }
    return 0;
}


static int rx_char_ok(const RxNode *nd, unsigned char c, int icase) {
    if (nd->type == RX_LIT) {
        if (icase) return tolower(c) == tolower((unsigned char)nd->ch);
        return c == (unsigned char)nd->ch;
    }
    if (nd->type == RX_ANY) return c != '\n';
    /* RX_CLASS: fold the other case into membership, then negate, so [^a] under -i
     * rejects both a and A */
    int in = !!(nd->set[c >> 3] & (1 << (c & 7)));
    if (icase) {
        unsigned char o = (unsigned char)(isupper(c) ? tolower(c) : toupper(c));
        if (o != c) in = in || !!(nd->set[o >> 3] & (1 << (o & 7)));
    }
    return nd->negate ? !in : in;
}


/* ------------------------------------------------- the position-set engine --- */
/* Every node maps a set of reachable offsets to a new set; a branch's end set is the
 * fold over its nodes. Groups recurse (their step is the union over the group's
 * alternation branches). The engine then takes the LONGEST end over all branches at
 * the earliest offset — GNU's leftmost-longest, now group-aware. */

static void pset_set(unsigned char *b, long i) { b[i >> 3] |= (unsigned char)(1 << (i & 7)); }

static int pset_get(const unsigned char *b, long i) { return (b[i >> 3] >> (i & 7)) & 1; }


static unsigned char *pset_new(size_t nb) {
    unsigned char *b = (unsigned char *)calloc(1, nb);
    if (!b) wu_die();
    return b;
}


/* one group application: the union over the group's alternation branches */
static void group_reach(const RxNode *nd, const unsigned char *in, size_t nb,
                        const char *s, size_t slen, int icase, int depth, unsigned char *out) {
    if (depth > RX_MAXDEPTH + 2) return;
    for (int a = 0; a < nd->nalts; a++)
        seq_reach(nd->alts[a]->n, nd->alts[a]->len, in, nb, s, slen, icase, depth + 1, out);
}


/* applies one node with its repetition bounds; out receives every offset reachable
 * after min..max applications */
static void node_reach(const RxNode *nd, const unsigned char *in, size_t nb,
                       const char *s, size_t slen, int icase, int depth, unsigned char *out) {
    if (nd->type == RX_BOL) {
        if (pset_get(in, 0)) pset_set(out, 0);
        return;
    }
    if (nd->type == RX_EOL) {
        PSET_FOREACH(in, nb, { if ((size_t)_p == slen) pset_set(out, _p); });
        return;
    }
    long maxrep = nd->max < 0 ? (1L << 30) : nd->max;
    if (maxrep > (long)slen + 1) maxrep = (long)slen + 1; /* bounded by the line anyway */
    unsigned char *cur = pset_new(nb);
    memcpy(cur, in, nb);
    if (nd->min == 0) memcpy(out, in, nb); /* zero applications are allowed */
    for (long t = 1; t <= maxrep; t++) {
        unsigned char *next = pset_new(nb);
        if (nd->type == RX_GROUP) group_reach(nd, cur, nb, s, slen, icase, depth, next);
        else PSET_FOREACH(cur, nb, {
            if ((size_t)_p < slen && rx_char_ok(nd, (unsigned char)s[_p], icase))
                pset_set(next, _p + 1);
        });
        int grew = memcmp(next, cur, nb) != 0;
        if (t >= nd->min)
            for (size_t w = 0; w < nb; w++) out[w] |= next[w];
        memcpy(cur, next, nb);
        free(next);
        if (!grew) break; /* a fixpoint: further applications add nothing */
    }
    free(cur);
}


/* folds a node sequence over a position set */
static void seq_reach(const RxNode *nodes, int hi, const unsigned char *in, size_t nb,
                      const char *s, size_t slen, int icase, int depth, unsigned char *out) {
    if (depth > RX_MAXDEPTH + 2) return;
    if (hi == 0) { /* an empty branch matches in place — OR it in: the caller unions
                    * several alternation branches into the same set */
        for (size_t w = 0; w < nb; w++) out[w] |= in[w];
        return;
    }
    unsigned char *cur = pset_new(nb);
    memcpy(cur, in, nb);
    for (int j = 0; j < hi; j++) {
        unsigned char *nxt = pset_new(nb);
        node_reach(&nodes[j], cur, nb, s, slen, icase, depth, nxt);
        memcpy(cur, nxt, nb);
        free(nxt);
        int any = 0;
        for (size_t w = 0; w < nb && !any; w++) any = cur[w] != 0;
        if (!any) break; /* nothing survives: the sequence cannot match from in */
    }
    for (size_t w = 0; w < nb; w++) out[w] |= cur[w];
    free(cur);
}


static int bt_rest(const RxNode *nd, int hi, int j, const char *s, size_t slen,
                   long pos, long pin, int icase, RxCaps *c, int depth, long *outpos);


/* one application of nd from pos; *ap = the end offset, 0 when it cannot apply */
static int bt_apply_once(const RxNode *nd, const char *s, size_t slen, long pos,
                         int icase, RxCaps *c, int depth, long *ap) {
    if (depth > RX_MAXDEPTH + 4) return 0;
    if (nd->type == RX_GROUP) {
        for (int a = 0; a < nd->nalts; a++) {
            long bpos;
            RxCaps save = *c;
            if (bt_rest(nd->alts[a]->n, nd->alts[a]->len, 0, s, slen, pos, -1, icase,
                        c, depth + 1, &bpos)) {
                if (nd->gidx > 0 && nd->gidx <= 9) { c->s[nd->gidx] = pos; c->e[nd->gidx] = bpos; }
                *ap = bpos;
                return 1;
            }
            *c = save;
        }
        return 0;
    }
    if (nd->type == RX_BOL) { if (pos == 0) { *ap = 0; return 1; } return 0; }
    if (nd->type == RX_EOL) { if (pos == (long)slen) { *ap = pos; return 1; } return 0; }
    if (pos < (long)slen && rx_char_ok(nd, (unsigned char)s[pos], icase)) { *ap = pos + 1; return 1; }
    return 0;
}


/* applies nd exactly `reps` times from pos, then continues with node j+1 of seq */
static int bt_reps(const RxNode *m, const RxNode *seq, int hi, int j, long reps, const char *s,
                   size_t slen, long pos, long pin, int icase, RxCaps *c, int depth, long *outpos) {
    if (depth > RX_MAXDEPTH + 4) return 0;
    if (reps == 0) return bt_rest(seq, hi, j + 1, s, slen, pos, pin, icase, c, depth, outpos);
    long ap;
    RxCaps save = *c;
    if (!bt_apply_once(m, s, slen, pos, icase, c, depth, &ap)) { *c = save; return 0; }
    if (ap == pos && reps > 1) { *c = save; return 0; } /* an empty step cannot repeat */
    if (bt_reps(m, seq, hi, j, reps - 1, s, slen, ap, pin, icase, c, depth, outpos)) return 1;
    *c = save;
    return 0;
}


/* matches nodes j..hi from pos; pin >= 0 demands the sequence end exactly there */
static int bt_rest(const RxNode *nd, int hi, int j, const char *s, size_t slen,
                   long pos, long pin, int icase, RxCaps *c, int depth, long *outpos) {
    if (depth > RX_MAXDEPTH + 4) return 0;
    if (j == hi) {
        if (pin >= 0 && pos != pin) return 0;
        *outpos = pos;
        return 1;
    }
    const RxNode *m = &nd[j];
    long maxrep = m->max < 0 ? (long)slen + 1 : m->max;
    if (maxrep > (long)slen + 1) maxrep = (long)slen + 1;
    RxCaps save = *c;
    for (long rep = maxrep; rep >= m->min; rep--) { /* greedy: the most reps first */
        if (bt_reps(m, nd, hi, j, rep, s, slen, pos, pin, icase, c, depth, outpos)) return 1;
        *c = save;
    }
    *c = save;
    return 0;
}


/* the shared engine under wu_rx_match_ex / wu_rx_search_ex / the -w matcher: at every
 * offset >= from it folds each branch over the start position and reports the longest
 * end. With -E the top-level | splits (paren-, class- and escape-aware) and GNU's
 * leftmost-longest rule decides: the earliest start wins, and at that start the LONGEST
 * branch match wins — so -o 'a|ab' on "ab" prints "ab", and (a|ab) now repeats the
 * longest way (probed against GNU grep 9.x on the host). caps (may be NULL) receives
 * the capture spans of groups 1..9 on the winning match, recovered by the backtracker
 * above from the winning branch with the overall span pinned. */
static int rx_engine(const char *pat, const char *s, long from, int icase, int ere,
                     long *mstart, long *mend, long *caps) {
    const char *br[16];
    size_t brlen[16];
    int nbr;
    if (ere) {
        nbr = rx_split_alts(pat, br, brlen, 16);
        if (nbr < 0) return -1;
    } else {
        br[0] = pat;
        brlen[0] = strlen(pat);
        nbr = 1;
    }
    Rx *rs[16];
    int ok = 1;
    int gid = 0; /* the capture counter spans every branch, pattern-wide */
    for (int i = 0; i < nbr && ok; i++) {
        if (brlen[i] >= 512) { ok = 0; break; }
        char branch[512];
        memcpy(branch, br[i], brlen[i]);
        branch[brlen[i]] = 0;
        rs[i] = (Rx *)calloc(1, sizeof(Rx));
        if (!rs[i]) wu_die();
        if (rx_compile_branch(rs[i], branch, ere, 0, &gid) < 0) ok = 0;
    }
    if (!ok) {
        for (int i = 0; i < nbr; i++) rx_free(rs[i]);
        return -1;
    }
    size_t slen = strlen(s); /* offsets past the NUL must not be tried: ASan caught the
                              * search API reading s[k] for k > strlen (the unit pin "b"
                              * from=5 on "abcb"); k == strlen is the legal empty-match
                              * position and stays */
    size_t nb = slen / 8 + 2;
    int found = 0;
    for (long k = from; k <= (long)slen; k++) {
        long best = -1;
        int win = -1;
        for (int i = 0; i < nbr; i++) {
            unsigned char *start = pset_new(nb);
            pset_set(start, k);
            unsigned char *end = pset_new(nb);
            seq_reach(rs[i]->n, rs[i]->len, start, nb, s, slen, icase, 0, end);
            for (long e = (long)slen; e >= 0; e--)
                if (pset_get(end, e)) { if (e > best) { best = e; win = i; } break; }
            free(start);
            free(end);
        }
        if (best >= 0) {
            if (mstart) *mstart = k;
            if (mend) *mend = best;
            if (caps && win >= 0) {
                RxCaps c;
                for (int g = 0; g < 10; g++) { c.s[g] = -1; c.e[g] = -1; }
                long tmp;
                /* the winning branch re-walked with the overall span pinned; a refusal
                 * (a pathological rep chain) leaves the spans unset — honest empty */
                if (bt_rest(rs[win]->n, rs[win]->len, 0, s, slen, k, best, icase, &c, 0, &tmp))
                    for (int g = 1; g <= 9; g++) { caps[g * 2] = c.s[g]; caps[g * 2 + 1] = c.e[g]; }
            }
            found = 1;
            break;
        }
    }
    for (int i = 0; i < nbr; i++) rx_free(rs[i]);
    return found;
}


int wu_rx_match_ex(const char *pat, const char *s, int icase, int ere) {
    if (!pat) return -1;
    return rx_engine(pat, s, 0, icase, ere, NULL, NULL, NULL);
}


int wu_rx_search_ex(const char *pat, const char *s, long from, int icase, int ere,
                    long *mstart, long *mend) {
    if (!pat) return -1;
    if (from < 0) from = 0;
    return rx_engine(pat, s, from, icase, ere, mstart, mend, NULL);
}


/* like wu_rx_search_ex but also recovers the capture spans of groups 1..9 on the
 * winning match: caps[g*2] / caps[g*2+1] hold group g's span in s (unset groups are
 * -1). sed's \1..\9 replacement refs live on this. */
int wu_rx_search_caps(const char *pat, const char *s, long from, int icase, int ere,
                      long *mstart, long *mend, long caps[20]) {
    if (!pat) return -1;
    if (from < 0) from = 0;
    for (int g = 0; g < 10; g++) { caps[g * 2] = -1; caps[g * 2 + 1] = -1; }
    return rx_engine(pat, s, from, icase, ere, mstart, mend, caps);
}


/* how many capture groups the pattern opens (sed's \N validation): ERE counts
 * unescaped ( outside classes; BRE counts \( outside classes. -1 on an unbalanced
 * pattern (the compile will refuse it anyway, so no ref decision is made). */
int wu_rx_count_groups(const char *pat, int ere) {
    if (!pat) return -1;
    int n = 0, inclass = 0, depth = 0;
    for (const char *p = pat; *p; p++) {
        if (*p == '[') inclass = 1;
        else if (*p == ']') inclass = 0;
        else if (*p == '\\' && p[1]) {
            if (!inclass && !ere && p[1] == '(') n++;
            p++;
            continue;
        }
        else if (!inclass && ere && *p == '(') { n++; depth++; }
        else if (!inclass && ere && *p == ')') {
            depth--;
            if (depth < 0) return -1; /* a ) with no open ( is unbalanced */
        }
    }
    return depth != 0 ? -1 : n;
}


/* ASCII word char for -w */
int rx_word(unsigned char c) {
    return isalnum(c) || c == '_';
}


int wu_rx_word_match_ex(const char *pat, const char *s, int icase, int ere) {
    if (!pat) return -1;
    for (long k = 0; ; k++) {
        long ms, me;
        int r = rx_engine(pat, s, k, icase, ere, &ms, &me, NULL);
        if (r < 0) return -1;
        if (r == 1) {
            int before_ok = (ms == 0) || !rx_word((unsigned char)s[ms - 1]);
            int after_ok = !rx_word((unsigned char)s[me]);
            if (before_ok && after_ok) return 1;
        }
        if (!s[k]) break;
    }
    return 0;
}


int wu_rx_match(const char *pat, const char *s) { return wu_rx_match_ex(pat, s, 0, 0); }


/* ============================================================== primitives === */

int wu_exists(const char *path) {
#ifdef _WIN32
    wchar_t *w = wish_utf16(path);
    if (!w) return 0;
    DWORD a = GetFileAttributesW(w);
    free(w);
    return a != INVALID_FILE_ATTRIBUTES;
#else
    struct stat st;
    return stat(path, &st) == 0;
#endif
}


int wu_is_dir(const char *path) {
#ifdef _WIN32
    wchar_t *w = wish_utf16(path);
    if (!w) return 0;
    DWORD a = GetFileAttributesW(w);
    free(w);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}


int wu_mkdir_one(const char *path) {
#ifdef _WIN32
    wchar_t *w = wish_utf16(path);
    if (!w) return -1;
    int ok = CreateDirectoryW(w, NULL) != 0;
    free(w);
    return ok ? 0 : -1;
#else
    return mkdir(path, 0777) == 0 ? 0 : -1;
#endif
}


/* map a failed Win32 call to an errno the strerror() callers can print (find -delete
 * reports the reason like GNU); POSIX wrappers inherit rmdir/unlink's errno for free */
#ifdef _WIN32
static void wu_winerrno(void) {
    DWORD e = GetLastError();
    switch (e) {
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
        errno = EACCES;
        break;
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
        errno = ENOENT;
        break;
    case ERROR_DIR_NOT_EMPTY:
        errno = ENOTEMPTY;
        break;
    default:
        errno = EIO;
        break;
    }
}
#endif


int wu_unlink_one(const char *path) {
#ifdef _WIN32
    wchar_t *w = wish_utf16(path);
    if (!w) return -1;
    int ok = DeleteFileW(w) != 0;
    if (!ok) wu_winerrno();
    free(w);
    return ok ? 0 : -1;
#else
    return unlink(path) == 0 ? 0 : -1;
#endif
}


int wu_rmdir_one(const char *path) {
#ifdef _WIN32
    wchar_t *w = wish_utf16(path);
    if (!w) return -1;
    int ok = RemoveDirectoryW(w) != 0;
    if (!ok) wu_winerrno();
    free(w);
    return ok ? 0 : -1;
#else
    return rmdir(path) == 0 ? 0 : -1;
#endif
}


int wu_copy_file(const char *src, const char *dst) {
#ifdef _WIN32
    wchar_t *ws = wish_utf16(src), *wd = wish_utf16(dst);
    if (!ws || !wd) { free(ws); free(wd); return -1; }
    int ok = CopyFileW(ws, wd, FALSE) != 0;
    free(ws); free(wd);
    return ok ? 0 : -1;
#else
    FILE *in = fopen(src, "rb"), *out = NULL;
    if (!in) return -1;
    out = fopen(dst, "wb");
    if (!out) { fclose(in); return -1; }
    char buf[65536];
    size_t n;
    int rc = 0;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0)
        if (fwrite(buf, 1, n, out) != n) { rc = -1; break; }
    if (ferror(in)) rc = -1;
    fclose(in);
    if (fclose(out) != 0) rc = -1;
    return rc;
#endif
}


int wu_move_one(const char *src, const char *dst) {
#ifdef _WIN32
    wchar_t *ws = wish_utf16(src), *wd = wish_utf16(dst);
    if (!ws || !wd) { free(ws); free(wd); return -1; }
    int ok = MoveFileExW(ws, wd, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) != 0;
    free(ws); free(wd);
    return ok ? 0 : -1;
#else
    if (rename(src, dst) == 0) return 0;
    if (errno != EXDEV) return -1;
    return -2; /* cross volume: the caller falls back to copy + delete */
#endif
}


int wu_touch_file(const char *path) {
#ifdef _WIN32
    wchar_t *w = wish_utf16(path);
    if (!w) return -1;
    HANDLE h = CreateFileW(w, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    free(w);
    if (h == INVALID_HANDLE_VALUE) return -1;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    int ok = SetFileTime(h, NULL, NULL, &now) != 0;
    CloseHandle(h);
    return ok ? 0 : -1;
#else
    int fd = open(path, O_CREAT | O_WRONLY, 0666); /* utime alone will not create */
    if (fd < 0) return -1;
    close(fd);
    return utime(path, NULL) == 0 ? 0 : -1;
#endif
}


/* seconds since the epoch from a Windows FILETIME */
#ifdef _WIN32
static long long filetime_to_time(const FILETIME *ft) {
    long long t = ((long long)ft->dwHighDateTime << 32) | ft->dwLowDateTime;
    return (t - 116444736000000000LL) / 10000000LL;
}
#endif


char *wu_strdup_n(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1);
    if (!p) wu_die();
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}


char *wu_path_join(const char *a, const char *b) {
    size_t la = strlen(a);
#ifdef _WIN32
    char sep = '\\';
#else
    char sep = '/';
#endif
    int need_sep = la && a[la - 1] != '/' && a[la - 1] != sep;
    size_t total = la + (size_t)need_sep + strlen(b) + 1;
    char *p = (char *)malloc(total);
    if (!p) wu_die();
    if (need_sep) snprintf(p, total, "%s%c%s", a, sep, b);
    else snprintf(p, total, "%s%s", a, b);
    return p;
}


/* one directory listing, name-sorted; the dot entries are always filtered (ls -a adds its
 * own "." and ".." so a listing never depends on platform quirks) */
/* ------------------------------------------------------------- disk usage --- */

/* the bytes a file takes ON DISK, GNU du's measure (not the byte length):
 * POSIX: st_blocks (512-byte units) straight from the inode; Windows: the byte size
 * rounded up to the volume's cluster (sparse/NTFS-compressed would need the real
 * allocated ranges — the honest round-up is what the runner's filesystem shows for
 * every file the battery creates). Directories on Windows report their entry as 0
 * (FindFirstFile has no dir size; MSYS's du is compared against the same shape). */
long long wu_alloc_of(const char *path, long long size, int isdir) {
#ifdef _WIN32
    (void)path;
    if (isdir) return 0;
    if (size <= 0) return 0;
    DWORD sc = 1, bs = 512, fc = 0, tc = 0;
    char root[4] = "C:\\";
    const char *p = path;
    if (((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':') {
        root[0] = (char)toupper((unsigned char)p[0]);
    } else {
        char cwd[MAX_PATH];
        if (GetCurrentDirectoryA(MAX_PATH, cwd) &&
            ((cwd[0] >= 'A' && cwd[0] <= 'Z') || (cwd[0] >= 'a' && cwd[0] <= 'z')) && cwd[1] == ':') {
            root[0] = (char)toupper((unsigned char)cwd[0]);
        }
    }
    /* GetDiskFreeSpaceA answers per volume; a fresh call per du run is cheap next to the walk */
    if (!GetDiskFreeSpaceA(root, &sc, &bs, &fc, &tc)) return size; /* fall back to the length */
    long long cluster = (long long)sc * (long long)bs;
    if (cluster <= 0) return size;
    return ((size + cluster - 1) / cluster) * cluster;
#else
    struct stat st;
    if (stat(path, &st)) return size;
    return (long long)st.st_blocks * 512;
#endif
}

WuEnt *wu_list_dir(const char *path, int *count) {
    *count = 0;
    int cap = 32;
    WuEnt *v = (WuEnt *)malloc((size_t)cap * sizeof(WuEnt));
    if (!v) wu_die();
    int n = 0;
#ifdef _WIN32
    wchar_t *w = wish_utf16(path);
    if (!w) { free(v); return NULL; }
    size_t wl = wcslen(w);
    wchar_t *pat = (wchar_t *)malloc((wl + 3) * sizeof(wchar_t));
    if (!pat) wu_die();
    wcscpy(pat, w);
    wcscat(pat, L"\\*");
    free(w);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    free(pat);
    if (h == INVALID_HANDLE_VALUE) { free(v); return NULL; }
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        char *name = wish_utf8(fd.cFileName);
        if (!name) continue;
        if (n == cap) { cap *= 2; WuEnt *nv = (WuEnt *)realloc(v, (size_t)cap * sizeof(WuEnt)); if (!nv) wu_die(); v = nv; }
        v[n].name = name;
        v[n].size = ((long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        v[n].mtime = filetime_to_time(&fd.ftLastWriteTime);
        v[n].isdir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        v[n].readonly = (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0;
        n++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    for (int k = 0; k < n; k++) {
        char *full = wu_path_join(path, v[k].name);
        v[k].alloc = wu_alloc_of(full, v[k].size, v[k].isdir);
        free(full);
    }
#else
    DIR *d = opendir(path);
    if (!d) { free(v); return NULL; }
    struct dirent *e;
    while ((e = readdir(d))) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char *full = wu_path_join(path, e->d_name);
        struct stat st;
        if (stat(full, &st)) { free(full); continue; }
        if (n == cap) { cap *= 2; WuEnt *nv = (WuEnt *)realloc(v, (size_t)cap * sizeof(WuEnt)); if (!nv) wu_die(); v = nv; }
        v[n].name = wu_strdup_n(e->d_name, strlen(e->d_name));
        v[n].size = (long long)st.st_size;
        v[n].mtime = (long long)st.st_mtime;
        v[n].isdir = S_ISDIR(st.st_mode);
        v[n].readonly = access(full, W_OK) != 0;
        v[n].alloc = (long long)st.st_blocks * 512;
        free(full);
        n++;
    }
    closedir(d);
#endif
    /* name sort, byte order */
    for (int i = 1; i < n; i++) {
        WuEnt t = v[i];
        int j = i - 1;
        while (j >= 0 && strcmp(v[j].name, t.name) > 0) { v[j + 1] = v[j]; j--; }
        v[j + 1] = t;
    }
    *count = n;
    return v;
}


void wu_free_ents(WuEnt *e, int count) {
    for (int i = 0; i < count; i++) free(e[i].name);
    free(e);
}


void wu_mode_str(int isdir, int readonly, char out[11]) {
    out[0] = isdir ? 'd' : '-';
    for (int t = 0; t < 3; t++) {
        out[1 + t * 3] = 'r';
        out[2 + t * 3] = (isdir || !readonly) ? 'w' : '-';
        out[3 + t * 3] = isdir ? 'x' : '-';
    }
    out[10] = 0; /* the type plus three triads fill 0..9, the NUL lands at 10 */
}


/* is this operand a filesystem root? preserve-root: rm never removes "/", "\", "C:", "C:\" */
int wu_root_like(const char *p) {
    if (!*p) return 1;
    int seps = 0;
    for (const char *q = p; *q; q++) if (*q == '/' || *q == '\\') seps++;
    if (strspn(p, "/\\") == strlen(p) && seps == (int)strlen(p)) return 1; /* all separators */
    const char *e = p + strlen(p);
    while (e > p && (e[-1] == '/' || e[-1] == '\\')) e--; /* strip trailing separators */
    size_t n = (size_t)(e - p);
    if (n == 2 && isalpha((unsigned char)p[0]) && p[1] == ':') return 1; /* drive with no path */
    return 0;
}


/* the honest dot guard: operand's final component is "." or ".." */
int wu_final_dot(const char *p) {
    const char *last = p;
    for (const char *q = p; *q; q++)
        if (*q == '/' || *q == '\\') last = q + 1;
    return strcmp(last, ".") == 0 || strcmp(last, "..") == 0;
}


/* ------------------------------------------------------------- cp / mv trees --- */

/* recursive copy of a directory; dst must not exist (the caller checked) */
int copy_tree(const char *src, const char *dst) {
    if (wu_mkdir_one(dst)) { fprintf(stderr, "cp: %s: cannot create\n", dst); return 1; }
    int count = 0, rc = 0;
    WuEnt *e = wu_list_dir(src, &count);
    if (!e) { fprintf(stderr, "cp: %s: cannot read\n", src); return 1; }
    for (int i = 0; i < count; i++) {
        char *s2 = wu_path_join(src, e[i].name);
        char *d2 = wu_path_join(dst, e[i].name);
        if (e[i].isdir) rc |= copy_tree(s2, d2);
        else if (wu_copy_file(s2, d2)) { fprintf(stderr, "cp: %s: cannot copy\n", s2); rc = 1; }
        free(s2); free(d2);
    }
    wu_free_ents(e, count);
    return rc;
}


int rm_tree_quiet(const char *path) { /* for mv's cross-volume fallback */
    int count = 0, rc = 0;
    WuEnt *e = wu_list_dir(path, &count);
    if (e) {
        for (int i = 0; i < count; i++) {
            char *full = wu_path_join(path, e[i].name);
            if (e[i].isdir) rc |= rm_tree_quiet(full);
            else if (wu_unlink_one(full)) rc = 1;
            free(full);
        }
        wu_free_ents(e, count);
    }
    if (wu_rmdir_one(path)) rc = 1;
    return rc;
}


/* copies a dir (recursively) to a path that does not exist yet */
int copy_dir_into(const char *src, const char *dst) {
    if (wu_exists(dst)) { fprintf(stderr, "cp: %s: exists\n", dst); return 1; }
    return copy_tree(src, dst);
}


/* moves one operand into dst (dst normalized by the caller); 0 ok, 1 error */
int move_operand(const char *src, const char *dst) {
    int r = wu_move_one(src, dst);
    if (r == 0) return 0;
    if (wu_is_dir(src)) { /* cross-volume directory: copy then delete */
        if (copy_dir_into(src, dst)) return 1;
        rm_tree_quiet(src);
        return 0;
    }
    /* cross-volume file: copy + unlink */
    if (wu_copy_file(src, dst)) { fprintf(stderr, "mv: %s: cannot move\n", src); return 1; }
    if (wu_unlink_one(src)) { fprintf(stderr, "mv: %s: copied but not removed\n", src); return 1; }
    return 0;
}


/* shared operand loop for cp and mv: sources... dst */
int copymove(int argc, char **argv, const char *prog, int recursive) {
    if (argc < 3) { fprintf(stderr, "%s: need a destination\n", prog); return 2; }
    const char *dst = argv[argc - 1];
    int dst_is_dir = wu_is_dir(dst);
    if (argc > 3 && !dst_is_dir) { fprintf(stderr, "%s: %s: not a directory\n", prog, dst); return 1; }
    int is_cp = strcmp(prog, "cp") == 0;
    int rc = 0;
    for (int k = 1; k < argc - 1; k++) {
        const char *src = argv[k];
        if (!wu_exists(src)) { fprintf(stderr, "%s: %s: no such file\n", prog, src); rc = 1; continue; }
        char *target;
        if (dst_is_dir) {
            const char *base = src;
            for (const char *q = src; *q; q++) if (*q == '/' || *q == '\\') base = q + 1;
            target = wu_path_join(dst, base);
        } else {
            target = wu_strdup_n(dst, strlen(dst));
        }
        if (wu_is_dir(src)) {
            if (!recursive) {
                fprintf(stderr, "%s: %s: is a directory (use -r)\n", prog, src);
                rc = 1;
            } else if (is_cp) {
                if (copy_dir_into(src, target)) rc = 1;
            } else if (move_operand(src, target)) {
                rc = 1;
            }
        } else if (is_cp) {
            if (wu_copy_file(src, target)) { fprintf(stderr, "cp: %s: cannot copy\n", src); rc = 1; }
        } else if (move_operand(src, target)) {
            rc = 1;
        }
        free(target);
    }
    return rc;
}


/* stats one path into a WuEnt; dispname is what ls prints (a "." or ".." row keeps the
 * short name). Returns 0 or -1. Public since round 27: find and du use it too. */
int wu_stat_ent(const char *path, const char *dispname, WuEnt *e) {
#ifdef _WIN32
    wchar_t *w = wish_utf16(path);
    WIN32_FIND_DATAW fd;
    HANDLE h = w ? FindFirstFileW(w, &fd) : INVALID_HANDLE_VALUE;
    free(w);
    if (h == INVALID_HANDLE_VALUE) return -1;
    FindClose(h);
    e->size = ((long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
    e->mtime = filetime_to_time(&fd.ftLastWriteTime);
    e->isdir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    e->readonly = (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0;
#else
    struct stat st;
    if (stat(path, &st)) return -1;
    e->size = (long long)st.st_size;
    e->mtime = (long long)st.st_mtime;
    e->isdir = S_ISDIR(st.st_mode);
    e->readonly = access(path, W_OK) != 0;
#endif
    e->alloc = wu_alloc_of(path, e->size, e->isdir);
    e->name = (char *)dispname; /* borrowed: the caller owns the storage */
    return 0;
}

