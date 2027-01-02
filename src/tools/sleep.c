/* sleep — the sleep applet, one file per tool (wish 0.5.0: the wave files are gone;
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

/* ------------------------------------------------------------------ sleep --- */

int wu_sleep(int argc, char **argv) {
    if (argc < 2) { fputs("sleep: needs a number of seconds\n", stderr); return 2; }
    double total = 0;
    for (int k = 1; k < argc; k++) {
        char *end = NULL;
        double v = strtod(argv[k], &end);
        if (end == argv[k] || *end || v < 0) {
            fprintf(stderr, "sleep: %s: not a number of seconds\n", argv[k]);
            return 1;
        }
        total += v;
    }
    if (total <= 0) return 0;
#ifdef _WIN32
    DWORD ms = (DWORD)(total * 1000.0 + 0.5);
    if (ms < 1) ms = 1;
    Sleep(ms);
#else
    time_t secs = (time_t)total;
    long nsn = (long)((total - (double)secs) * 1e9 + 0.5);
    if (nsn >= 1000000000L) { nsn -= 1000000000L; secs += 1; }
    struct timespec req, rem;
    req.tv_sec = secs;
    req.tv_nsec = nsn;
    while (nanosleep(&req, &rem) != 0 && errno == EINTR) req = rem;
#endif
    return 0;
}

