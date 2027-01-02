/* uniq — the uniq applet, one file per tool (wish 0.5.0: the wave files are gone;
 * helpers used only here stay static, shared helpers live in core/wu_util.c).
 * Split out of: wu_wave2.c. */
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

/* ------------------------------------------------------------------- uniq --- */

/* the uniq key comparison with -f/-s/-w applied: skip fields and chars first, then compare
 * at most w characters (w == 0 means the whole rest). GNU's -w window: "ab" and "abc" with
 * -w2 are equal, because only the first two characters are compared. */
static int uniq_equal(const char *a, const char *b, long sf, long sc, long w, int icase) {
    a = wu_uniq_skip(a, sf, sc);
    b = wu_uniq_skip(b, sf, sc);
    if (w > 0) {
        for (long k = 0; k < w; k++) {
            unsigned char ca = (unsigned char)a[k], cb = (unsigned char)b[k];
            if (!ca && !cb) return 1;
            if (icase ? tolower(ca) != tolower(cb) : ca != cb) return 0;
            if (!ca) return 1; /* both ended inside the window */
        }
        return 1;
    }
    return icase ? w2_foldcmp(a, b) == 0 : strcmp(a, b) == 0;
}


int wu_uniq(int argc, char **argv) {
    int count = 0, duponly = 0, uniqonly = 0, icase = 0, i = 1;
    long skipf = 0, skipc = 0, cmpw = 0;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'c') count = 1;
            else if (*p == 'd') duponly = 1;
            else if (*p == 'u') uniqonly = 1;
            else if (*p == 'i') icase = 1;
            else if (*p == 'f' || *p == 's' || *p == 'w') { /* the value rides inline or next */
                char k = *p;
                const char *v = p + 1;
                if (!*v) {
                    if (i + 1 >= argc) { fprintf(stderr, "uniq: -%c needs a number\n", k); return 2; }
                    v = argv[++i];
                }
                char *end = NULL;
                long n = strtol(v, &end, 10);
                if (end == v || *end || n < 0) { fprintf(stderr, "uniq: -%c needs a number\n", k); return 2; }
                if (k == 'f') skipf = n;
                else if (k == 's') skipc = n;
                else cmpw = n;
                break; /* the rest of this argument was the value */
            }
            else { fprintf(stderr, "uniq: unknown flag -%c\n", *p); return 2; }
        }
    }
    LineBuf b;
    lb_init(&b);
    int rc = read_streams(argc - i + 1, argv + i - 1, "uniq", &b, NULL);
    int k = 0;
    while (k < b.n) {
        int j = k + 1;
        while (j < b.n && uniq_equal(b.v[k], b.v[j], skipf, skipc, cmpw, icase)) j++;
        long run = j - k;
        if ((duponly && run < 2) || (uniqonly && run > 1)) { k = j; continue; }
        if (count) printf("%7ld %s\n", run, b.v[k]);
        else puts(b.v[k]);
        k = j;
    }
    lb_free(&b);
    return rc;
}

