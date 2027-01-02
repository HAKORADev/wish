/* tee — the tee applet, one file per tool (wish 0.5.0: the wave files are gone;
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

/* -------------------------------------------------------------------- tee --- */

int wu_tee(int argc, char **argv) {
    int append = 0, i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'a') append = 1;
            else { fprintf(stderr, "tee: unknown flag -%c\n", *p); return 2; }
        }
    }
    int nfiles = argc - i;
    FILE **out = nfiles ? (FILE **)calloc((size_t)nfiles, sizeof(FILE *)) : NULL;
    if (nfiles && !out) wu_die();
    int rc = 0;
    for (int k = 0; k < nfiles; k++) {
        out[k] = w2_open_write(argv[i + k], append);
        if (!out[k]) { fprintf(stderr, "tee: %s: cannot open\n", argv[i + k]); rc = 1; }
    }
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, stdin)) > 0) {
        fwrite(buf, 1, n, stdout);
        for (int k = 0; k < nfiles; k++) {
            if (out[k] && fwrite(buf, 1, n, out[k]) != n) {
                fprintf(stderr, "tee: %s: write error\n", argv[i + k]);
                fclose(out[k]);
                out[k] = NULL;
                rc = 1;
            }
        }
    }
    for (int k = 0; k < nfiles; k++)
        if (out[k] && fclose(out[k]) != 0) { fprintf(stderr, "tee: %s: write error\n", argv[i + k]); rc = 1; }
    free(out);
    return rc;
}

