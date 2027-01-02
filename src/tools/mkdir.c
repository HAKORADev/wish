/* mkdir — the mkdir applet, one file per tool (wish 0.5.0: the wave files are gone;
 * helpers used only here stay static, shared helpers live in core/wu_util.c).
 * Split out of: wu_fs.c. */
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

/* mkdir with parents: creates every prefix that does not exist yet; returns 0/1.
 * verbose prints GNU's "created directory" line for each dir it really creates. */
static int mkdir_parents(const char *path, int verbose) {
    char *tmp = wu_strdup_n(path, strlen(path));
    size_t n = strlen(tmp);
    while (n > 1 && (tmp[n - 1] == '/' || tmp[n - 1] == '\\')) tmp[--n] = 0; /* trailing seps */
    for (size_t k = 1; k < n; k++) {
#ifdef _WIN32
        if (tmp[k] != '/' && tmp[k] != '\\') continue;
        if (tmp[k - 1] == ':') continue; /* C:\ is not a directory to create */
#else
        if (tmp[k] != '/') continue;
#endif
        char sep = tmp[k];
        tmp[k] = 0;
        int created = 0;
        if (!wu_exists(tmp)) {
            if (wu_mkdir_one(tmp)) {
                fprintf(stderr, "mkdir: %s: cannot create\n", tmp);
                free(tmp);
                return 1;
            }
            created = 1;
        }
        if (verbose && created) fprintf(stderr, "mkdir: created directory '%s'\n", tmp);
        tmp[k] = sep;
    }
    int created = 0;
    if (!wu_exists(tmp)) {
        if (wu_mkdir_one(tmp)) {
            fprintf(stderr, "mkdir: %s: cannot create\n", tmp);
            free(tmp);
            return 1;
        }
        created = 1;
    }
    if (verbose && created) fprintf(stderr, "mkdir: created directory '%s'\n", tmp);
    free(tmp);
    return 0;
}


int wu_mkdir(int argc, char **argv) {
    int parents = 0, verbose = 0, i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'p') parents = 1;
            else if (*p == 'v') verbose = 1;
            else { fprintf(stderr, "mkdir: unknown flag -%c\n", *p); return 2; }
        }
    }
    if (i >= argc) { fputs("mkdir: no operands\n", stderr); return 2; }
    int rc = 0;
    for (int k = i; k < argc; k++) {
        if (wu_exists(argv[k])) {
            if (!parents) { fprintf(stderr, "mkdir: %s: exists\n", argv[k]); rc = 1; }
            continue;
        }
        if (parents) rc |= mkdir_parents(argv[k], verbose);
        else if (wu_mkdir_one(argv[k])) { fprintf(stderr, "mkdir: %s: cannot create\n", argv[k]); rc = 1; }
        else if (verbose) fprintf(stderr, "mkdir: created directory '%s'\n", argv[k]);
    }
    return rc;
}

