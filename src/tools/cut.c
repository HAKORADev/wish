/* cut — the cut applet, one file per tool (wish 0.5.0: the wave files are gone;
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

static void cut_bytes(const char *line, const WuRange *r, int nr) {
    size_t len = strlen(line);
    for (int k = 0; k < nr; k++) {
        long lo = r[k].lo, hi = r[k].hi;
        if ((size_t)lo > len) break;
        size_t upto = (size_t)hi < len ? (size_t)hi : len;
        fwrite(line + lo - 1, 1, upto - (size_t)(lo - 1), stdout);
    }
    putchar('\n');
}


static void cut_fields(const char *line, char delim, const WuRange *r, int nr, int suppress) {
    if (!strchr(line, delim)) {
        if (!suppress) puts(line); /* no delimiter: the whole line, unless -s */
        return;
    }
    long fno = 1;
    const char *p = line;
    int k = 0, printed = 0;
    StrBuf b = {NULL, 0, 0};
    while (*p && k < nr) {
        const char *nxt = strchr(p, delim);
        size_t flen = nxt ? (size_t)(nxt - p) : strlen(p);
        if (fno >= r[k].lo && fno <= r[k].hi) {
            if (printed) sb_putn(&b, &delim, 1);
            sb_putn(&b, p, flen);
            printed = 1;
        }
        while (k < nr && fno > r[k].hi) k++; /* this range is behind us */
        if (k >= nr) break;
        fno++;
        if (!nxt) break;
        p = nxt + 1;
    }
    sb_putn(&b, "\n", 1);
    fwrite(b.s, 1, b.n, stdout);
    free(b.s);
}


int wu_cut(int argc, char **argv) {
    WuRange *r = NULL;
    int nr = 0, freer = 0;
    char delim = '\t';
    int suppress = 0, mode = 0; /* mode 1 = bytes, 2 = fields */
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        char which = 0;
        const char *val = NULL;
        if (strcmp(a, "-b") == 0 || strcmp(a, "-c") == 0 || strcmp(a, "-d") == 0 ||
            strcmp(a, "-f") == 0 || strcmp(a, "-s") == 0) {
            which = a[1];
        } else if ((a[1] == 'b' || a[1] == 'c' || a[1] == 'd' || a[1] == 'f') && a[2]) {
            which = a[1];
            val = a + 2;
        } else {
            for (const char *p = a + 1; *p; p++) {
                fprintf(stderr, "cut: unknown flag -%c\n", *p);
                return 2;
            }
            continue;
        }
        if (which == 's') { suppress = 1; continue; }
        if (!val) {
            if (i + 1 >= argc) { fprintf(stderr, "cut: -%c needs a value\n", which); return 2; }
            val = argv[++i];
        }
        if (which == 'd') {
            if (strlen(val) != 1) { fputs("cut: the delimiter must be a single character\n", stderr); return 1; }
            delim = val[0];
            continue;
        }
        if (mode && ((mode == 1) == (which == 'f'))) {
            fputs("cut: only one type of list may be specified\n", stderr);
            return 1;
        }
        WuRange *rr = NULL;
        int n = wu_ranges_parse(val, &rr);
        if (n < 0) { fprintf(stderr, "cut: invalid range: %s\n", val); return 1; }
        if (freer) free(r);
        r = rr;
        nr = n;
        freer = 1;
        mode = which == 'f' ? 2 : 1;
    }
    if (!mode) {
        fputs("cut: you must specify a list of bytes, characters, or fields\n", stderr);
        return 1;
    }
    LineBuf b;
    lb_init(&b);
    int rc = w3_read_streams(argc - i + 1, argv + i - 1, "cut", &b);
    for (int k = 0; k < b.n; k++) {
        if (mode == 1) cut_bytes(b.v[k], r, nr);
        else cut_fields(b.v[k], delim, r, nr, suppress);
    }
    if (freer) free(r);
    lb_free(&b);
    return rc;
}

