/* date — the date applet, one file per tool (wish 0.5.0: the wave files are gone;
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

/* ------------------------------------------------------------------- date --- */
/* Honest +FORMAT subset: %Y %m %d %H %M %S %T %F and %% (unknown specifiers pass
 * through literally, like strftime does). -u reads UTC. %T and %F are glibc extensions
 * the Windows CRT lacks, so they are expanded here and the usage's promise holds
 * everywhere. */

/* expands %T -> %H:%M:%S and %F -> %Y-%m-%d, leaving %% and everything else alone */
static void date_expand(const char *f, char *out, size_t n) {
    size_t o = 0;
    for (const char *p = f; *p && o + 12 < n;) {
        if (p[0] == '%' && p[1] == '%') { out[o++] = '%'; out[o++] = '%'; p += 2; }
        else if (p[0] == '%' && p[1] == 'T') { memcpy(out + o, "%H:%M:%S", 8); o += 8; p += 2; }
        else if (p[0] == '%' && p[1] == 'F') { memcpy(out + o, "%Y-%m-%d", 8); o += 8; p += 2; }
        else out[o++] = *p++;
    }
    out[o] = 0;
}


int wu_date(int argc, char **argv) {
    int utc = 0, i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'u') utc = 1;
            else { fprintf(stderr, "date: unknown flag -%c\n", *p); return 2; }
        }
    }
    time_t now = time(NULL);
    struct tm *tm = utc ? gmtime(&now) : localtime(&now);
    if (!tm) { fputs("date: cannot read the clock\n", stderr); return 1; }
    char fmt[1024], buf[256];
    if (i < argc) {
        const char *f = argv[i];
        if (*f != '+') {
            fprintf(stderr, "date: %s: bad operand (a +FORMAT or -u are the options)\n", f);
            return 1;
        }
        date_expand(f + 1, fmt, sizeof fmt);
    } else {
        strftime(fmt, sizeof fmt, "%a %b %d %H:%M:%S %Z %Y", tm); /* C89 specifiers only */
        puts(fmt);
        return 0;
    }
    strftime(buf, sizeof buf, fmt, tm);
    puts(buf);
    return 0;
}

