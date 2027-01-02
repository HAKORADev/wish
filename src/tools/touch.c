/* touch — the touch applet, one file per tool (wish 0.5.0: the wave files are gone;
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

int wu_touch(int argc, char **argv) {
    int nocreate = 0, i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'c') nocreate = 1;
            else { fprintf(stderr, "touch: unknown flag -%c\n", *p); return 2; }
        }
    }
    if (i >= argc) { fputs("touch: no operands\n", stderr); return 2; }
    int rc = 0;
    for (int k = i; k < argc; k++) {
        if (wu_touch_file(argv[k])) {
            if (!nocreate || wu_exists(argv[k])) {
                fprintf(stderr, "touch: %s: cannot touch\n", argv[k]);
                rc = 1;
            }
        }
    }
    return rc;
}

