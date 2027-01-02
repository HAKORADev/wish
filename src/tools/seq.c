/* seq — the seq applet, one file per tool (wish 0.5.0: the wave files are gone;
 * helpers used only here stay static, shared helpers live in core/wu_util.c).
 * Split out of: wu_wave3.c. */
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


typedef struct SeqList { char **v; int n, cap; } SeqList;


/* ------------------------------------------------------------ seq --- */
/* Honest scope: -w (zero-pad to the widest value) and -s SEP. Values that are plain integers
 * stay exact in long long arithmetic; anything else goes through doubles printed with %.10g
 * (GNU's plain output shape). No -f printf formats. */

static int w3_seq_is_int(const char *s, long long *out) {
    for (const char *p = s; *p; p++)
        if (*p == '.' || *p == 'e' || *p == 'E') return 0;
    char *end = NULL;
    double v = strtod(s, &end);
    if (end == s || *end) return 0;
    if (v < -9e15 || v > 9e15) return 0;
    long long i = (long long)v;
    if ((double)i != v) return 0;
    *out = i;
    return 1;
}

static void seq_push(SeqList *l, const char *s) {
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 32;
        char **nv = (char **)realloc(l->v, (size_t)l->cap * sizeof(char *));
        if (!nv) wu_die();
        l->v = nv;
    }
    l->v[l->n++] = w3_strdup(s);
}


static void seq_print(SeqList *l, const char *sep, int pad) {
    if (l->n == 0) return; /* an empty range prints nothing at all, like GNU */
    size_t width = 0;
    if (pad) {
        for (int k = 0; k < l->n; k++) {
            size_t n = strlen(l->v[k]);
            if (n > width) width = n;
        }
    }
    StrBuf b = {NULL, 0, 0};
    for (int k = 0; k < l->n; k++) {
        if (k) sb_putn(&b, sep, strlen(sep));
        if (pad) {
            const char *digits = l->v[k];
            if (*digits == '-') { sb_putn(&b, "-", 1); digits++; }
            for (size_t n = strlen(digits); n < width; n++) sb_putn(&b, "0", 1);
            sb_putn(&b, digits, strlen(digits));
        } else {
            sb_putn(&b, l->v[k], strlen(l->v[k]));
        }
    }
    sb_putn(&b, "\n", 1);
    fwrite(b.s, 1, b.n, stdout);
    free(b.s);
}


int wu_seq(int argc, char **argv) {
    const char *sep = "\n";
    int pad = 0, i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1] || strcmp(a, "--") == 0) break;
        if (strcmp(a, "-w") == 0) { pad = 1; continue; }
        if (a[1] == 's') { /* -s SEP and -sSEP */
            if (a[2]) sep = a + 2;
            else {
                if (i + 1 >= argc) { fputs("seq: -s needs a separator\n", stderr); return 2; }
                sep = argv[++i];
            }
            continue;
        }
        fprintf(stderr, "seq: unknown flag %s\n", a);
        return 2;
    }
    int nops = argc - i;
    if (nops < 1 || nops > 3) { fputs("seq: usage: seq [-w] [-s SEP] [FIRST [STEP]] LAST\n", stderr); return 2; }
    for (int k = 0; k < nops; k++) {
        double probe;
        char *end = NULL;
        probe = strtod(argv[i + k], &end);
        if (end == argv[i + k] || *end) {
            fprintf(stderr, "seq: invalid floating point argument: '%s'\n", argv[i + k]);
            return 1;
        }
        (void)probe;
    }

    SeqList l = {NULL, 0, 0};
    long long fi = 1, st = 1, la = 0;
    int all_int = 1;
    for (int k = 0; k < nops; k++)
        if (!w3_seq_is_int(argv[i + k], &la)) all_int = 0;
    if (all_int) {
        if (nops == 1) la = strtoll(argv[i], NULL, 10);
        else if (nops == 2) { fi = strtoll(argv[i], NULL, 10); la = strtoll(argv[i + 1], NULL, 10); }
        else { fi = strtoll(argv[i], NULL, 10); st = strtoll(argv[i + 1], NULL, 10); la = strtoll(argv[i + 2], NULL, 10); }
        if (nops == 3 && st == 0) {
            fprintf(stderr, "seq: invalid Zero increment value: '%s'\n", argv[i + 1]);
            return 1;
        }
        long long count = 0;
        if (st > 0) {
            if (la >= fi) {
                long long span = la - fi;
                if (span < 0) { fputs("seq: range too wide for exact integers\n", stderr); return 1; }
                count = span / st + 1;
            }
        } else {
            if (fi >= la) {
                long long span = fi - la;
                if (span < 0) { fputs("seq: range too wide for exact integers\n", stderr); return 1; }
                count = span / (-st) + 1;
            }
        }
        char buf[32];
        for (long long k = 0; k < count; k++) {
            snprintf(buf, sizeof buf, "%lld", fi + k * st);
            seq_push(&l, buf);
        }
    } else {
        double fd = 1.0, sd = 1.0, ld = 0.0;
        if (nops == 1) ld = strtod(argv[i], NULL);
        else if (nops == 2) { fd = strtod(argv[i], NULL); ld = strtod(argv[i + 1], NULL); }
        else {
            fd = strtod(argv[i], NULL);
            sd = strtod(argv[i + 1], NULL);
            ld = strtod(argv[i + 2], NULL);
        }
        if (nops == 3 && sd == 0.0) {
            fprintf(stderr, "seq: invalid Zero increment value: '%s'\n", argv[i + 1]);
            return 1;
        }
        double cur = fd, prev = 0;
        char buf[40];
        int first = 1;
        for (;;) {
            if (sd > 0 ? cur > ld : cur < ld) break;
            if (!first && cur == prev) break; /* a step too small to advance ends the loop */
            snprintf(buf, sizeof buf, "%.10g", cur);
            seq_push(&l, buf);
            prev = cur;
            cur += sd;
            first = 0;
            if (l.n > 10000000) { fputs("seq: range too wide\n", stderr); return 1; }
        }
    }
    seq_print(&l, sep, pad);
    for (int k = 0; k < l.n; k++) free(l.v[k]);
    free(l.v);
    return 0;
}

