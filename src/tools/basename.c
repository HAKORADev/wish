/* basename — the basename applet, one file per tool (wish 0.5.0: the wave files are gone;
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

/* ------------------------------------------------------- basename dirname --- */

int wu_basename(int argc, char **argv) {
    if (argc < 2 || argc > 3) { fputs("basename: usage: basename NAME [SUFFIX]\n", stderr); return 2; }
    char *p = w2_strdup(argv[1]);
    size_t n = strlen(p);
    while (n > 1 && w2_is_sep(p[n - 1])) p[--n] = 0; /* trailing separators */
    char *b = p;
    for (size_t k = 0; k < n; k++)
        if (w2_is_sep(p[k])) b = p + k + 1;
    if (!*b) b = p; /* an all-separator operand ("/") keeps its root name, like GNU */
    if (argc == 3) {
        /* the suffix is dropped only when something remains, like GNU */
        size_t bl = strlen(b), sl = strlen(argv[2]);
        if (sl > 0 && sl < bl && strcmp(b + bl - sl, argv[2]) == 0) b[bl - sl] = 0;
    }
    puts(b);
    free(p);
    return 0;
}

