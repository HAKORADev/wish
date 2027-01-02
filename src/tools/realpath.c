/* realpath — the realpath applet, one file per tool (wish 0.5.0: the wave files are gone;
 * helpers used only here stay static, shared helpers live in core/wu_util.c).
 * Split out of: wu_wave4.c. */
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

int wu_realpath(int argc, char **argv) {
    int mode = 0; /* 0 default (all but last must exist), 1 = -e, 2 = -m */
    int i = 1, ddash = -1, anyop = 0;
    /* GNU permutes: -e/-m are collected wherever they appear, operands keep their order */
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) { anyop = 1; continue; }
        if (strcmp(a, "--") == 0) { ddash = i; break; }
        if (strcmp(a, "-e") == 0) { mode = 1; continue; }
        if (strcmp(a, "-m") == 0) { mode = 2; continue; }
        fflush(stdout); fprintf(stderr, "realpath: unknown flag %s\n", a);
        return 2;
    }
    if (!anyop) {
        fputs("realpath: missing operand\nusage: realpath [-e|-m] PATH...\n", stderr);
        return 1; /* GNU exits 1 on a missing operand */
    }
    char *cwd = w4_cwd();
    int rc = 0;
    for (int k = 1; k < argc; k++) {
        const char *in0 = argv[k];
        if ((ddash < 0 || k < ddash) && in0[0] == '-' && in0[1]) continue; /* flags above */
        /* GNU strips trailing slashes from the operand before the existence walk
         * ("nope/" resolves like "nope"); keep a bare "/" as the root */
        char clean[W4_PATH_MAX];
        size_t cl = strlen(in0);
        while (cl > 1 && in0[cl - 1] == '/') cl--;
        if (cl >= sizeof clean) { fflush(stdout); fprintf(stderr, "realpath: %s: path too long\n", in0); rc = 1; continue; }
        memcpy(clean, in0, cl);
        clean[cl] = 0;
        const char *in = clean;
        char out[W4_PATH_MAX];
        int ok = 0;
        if (!in[0]) { fflush(stdout); fprintf(stderr, "realpath: : No such file or directory\n"); rc = 1; continue; }
#ifdef _WIN32
        int nz = wu_path_normalize(in, cwd, 1, out, sizeof out);
        if (nz == -2) { fflush(stdout); fprintf(stderr, "realpath: %s: drive-relative paths are out of scope\n", in); rc = 1; continue; }
        if (nz != 0) { fflush(stdout); fprintf(stderr, "realpath: %s: path too long\n", in); rc = 1; continue; }
        if (mode != 2) {
            int ex = w4_win_exists(out, mode == 1);
            if (ex == -1) { fflush(stdout); fprintf(stderr, "realpath: %s: No such file or directory\n", in); rc = 1; continue; }
            if (ex == -2) { fflush(stdout); fprintf(stderr, "realpath: %s: out of memory\n", in); rc = 1; continue; }
        }
        ok = 1;
#else
        if (mode == 2) {
            if (wu_path_normalize(in, cwd, 0, out, sizeof out) != 0) {
                fflush(stdout); fprintf(stderr, "realpath: %s: path too long\n", in);
                rc = 1;
                continue;
            }
            ok = 1;
        } else if (mode == 1) {
            /* -e: every component must exist, so plain realpath(3) */
            char *r = realpath(in, NULL);
            if (!r) {
                fflush(stdout); fprintf(stderr, "realpath: %s: %s\n", in,
                                        errno == ENOENT ? "No such file or directory" : strerror(errno));
                rc = 1;
                continue;
            }
            int fit = snprintf(out, sizeof out, "%s", r) < (int)sizeof out;
            free(r);
            if (!fit) { fflush(stdout); fprintf(stderr, "realpath: %s: path too long\n", in); rc = 1; continue; }
            ok = 1;
        } else {
            if (w4_canon_posix(in, out, sizeof out) != 0) {
                if (errno == ENOENT) {
                    fflush(stdout); fprintf(stderr, "realpath: %s: No such file or directory\n", in);
                    rc = 1;
                    continue;
                }
                fflush(stdout); fprintf(stderr, "realpath: %s: %s\n", in, strerror(errno));
                rc = 1;
                continue;
            }
            ok = 1;
        }
#endif
        if (ok) puts(out);
    }
    free(cwd);
    return rc;
}

