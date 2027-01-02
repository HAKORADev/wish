/* dirname — the dirname applet, one file per tool (wish 0.5.0: the wave files are gone;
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

int wu_dirname(int argc, char **argv) {
    if (argc != 2) { fputs("dirname: usage: dirname NAME\n", stderr); return 2; }
    char *p = w2_strdup(argv[1]);
    size_t n = strlen(p);
    while (n > 1 && w2_is_sep(p[n - 1])) p[--n] = 0;
    size_t cut = 0;
    int found = 0;
    for (size_t k = 0; k < n; k++)
        if (w2_is_sep(p[k])) { cut = k; found = 1; }
    if (!found) { puts("."); free(p); return 0; } /* a bare name lives in "." */
    char rootc = p[cut];
    p[cut] = 0;
    n = cut;
    while (n > 1 && w2_is_sep(p[n - 1])) p[--n] = 0;
    if (n == 0) { p[0] = rootc; p[1] = 0; } /* "/usr" -> "/": the root is the parent */
    puts(p);
    free(p);
    return 0;
}

