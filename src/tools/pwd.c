/* pwd — the pwd applet, one file per tool (wish 0.5.0: the wave files are gone;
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

/* ============================================================== the applets === */

int wu_pwd(int argc, char **argv) {
    (void)argc; (void)argv;
#ifdef _WIN32
    wchar_t buf[4096];
    DWORD n = GetCurrentDirectoryW(4096, buf);
    if (!n || n >= 4096) { fputs("pwd: cannot read the current directory\n", stderr); return 1; }
    char *u = wish_utf8(buf);
    if (!u) return 1;
    puts(u);
    free(u);
    return 0;
#else
    char buf[4096];
    if (!getcwd(buf, sizeof buf)) { fputs("pwd: cannot read the current directory\n", stderr); return 1; }
    puts(buf);
    return 0;
#endif
}

