/* rmdir — the rmdir applet, one file per tool (wish 0.5.0: the wave files are gone;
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

/* ------------------------------------------------------------------ rmdir --- */

int wu_rmdir(int argc, char **argv) {
    int parents = 0, i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'p') parents = 1;
            else { fprintf(stderr, "rmdir: unknown flag -%c\n", *p); return 2; }
        }
    }
    if (i >= argc) { fputs("rmdir: no operands\n", stderr); return 2; }
    int rc = 0;
    for (int k = i; k < argc; k++) {
        char *p = w2_strdup(argv[k]);
        size_t n = strlen(p);
        while (n > 1 && w2_is_sep(p[n - 1])) p[--n] = 0;
        if (wu_rmdir_one(p)) {
            fprintf(stderr, "rmdir: %s: %s\n", p, wu_is_dir(p) ? "directory not empty" : "cannot remove");
            rc = 1;
        } else if (parents) {
            /* strip one component at a time and rmdir each ancestor, stopping quietly at
             * the first failure, like GNU */
            for (;;) {
                size_t cut = 0;
                int found = 0;
                for (size_t q = strlen(p); q > 0; q--)
                    if (w2_is_sep(p[q - 1])) { cut = q - 1; found = 1; break; }
                if (!found || cut == 0) break;
                p[cut] = 0;
                n = cut;
                while (n > 1 && w2_is_sep(p[n - 1])) p[--n] = 0;
                if (n == 0) break;
                if (wu_rmdir_one(p)) break;
            }
        }
        free(p);
    }
    return rc;
}

