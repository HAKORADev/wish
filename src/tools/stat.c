/* stat — the stat applet, one file per tool (wish 0.5.0: the wave files are gone;
 * helpers used only here stay static, shared helpers live in core/wu_util.c).
 * Split out of: wu_wave3.c. */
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

/* ------------------------------------------------------------ stat --- */
/* Honest scope: a compact default block, and -c with %n %s %F %a %y %Y (plus %% and \n \t).
 * %a comes from the mode string's triads (dirs 777, readonly 444, otherwise 666 here) — the
 * honest note is in the usage. */

static void w3_mtime_str(long long mtime, char *out, size_t n) {
    time_t t = (time_t)mtime;
    struct tm *tm = localtime(&t);
    if (!tm) { snprintf(out, n, "?"); return; }
    strftime(out, n, "%Y-%m-%d %H:%M:%S", tm);
}


static void w3_mode_octal(const char mode[11], char *out, size_t n) {
    int oct = 0;
    for (int t = 0; t < 3; t++) {
        int d = (mode[1 + t * 3] == 'r' ? 4 : 0) + (mode[2 + t * 3] == 'w' ? 2 : 0) +
                (mode[3 + t * 3] == 'x' ? 1 : 0);
        oct = oct * 10 + d;
    }
    snprintf(out, n, "%d", oct);
}


static void w3_stat_block(const char *name, const WuEnt *e) {
    char mode[11], tstr[64];
    wu_mode_str(e->isdir, e->readonly, mode);
    w3_mtime_str(e->mtime, tstr, sizeof tstr);
    printf("  File: %s\n", name);
    printf("  Size: %-16lld  Type: %s\n", e->size, e->isdir ? "directory" : "regular file");
    printf("Access: %-16s  Modify: %s\n", mode, tstr);
}


static void w3_stat_fmt(const char *fmt, const char *name, const WuEnt *e) {
    char mode[11], tstr[64], as[8];
    wu_mode_str(e->isdir, e->readonly, mode);
    w3_mtime_str(e->mtime, tstr, sizeof tstr);
    w3_mode_octal(mode, as, sizeof as);
    for (const char *p = fmt; *p; p++) {
        if (*p != '%') {
            if (*p == '\\' && p[1] == 'n') { putchar('\n'); p++; }
            else if (*p == '\\' && p[1] == 't') { putchar('\t'); p++; }
            else putchar(*p);
            continue;
        }
        switch (*++p) {
            case 'n': fputs(name, stdout); break;
            case 's': printf("%lld", e->size); break;
            case 'F': fputs(e->isdir ? "directory" : "regular file", stdout); break;
            case 'a': fputs(as, stdout); break;
            case 'y': fputs(tstr, stdout); break;
            case 'Y': printf("%lld", e->mtime); break;
            case '%': putchar('%'); break;
            case 0: putchar('%'); p--; break;
            default: putchar('%'); putchar(*p); break;
        }
    }
    putchar('\n');
}


int wu_stat(int argc, char **argv) {
    const char *fmt = NULL;
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        if (a[1] == 'c') {
            fmt = a[2] ? a + 2 : NULL;
            if (!fmt) {
                if (i + 1 >= argc) { fputs("stat: -c needs a format\n", stderr); return 2; }
                fmt = argv[++i];
            }
            continue;
        }
        fprintf(stderr, "stat: unknown flag %s\n", a);
        return 2;
    }
    if (i >= argc) { fputs("stat: missing operand\n", stderr); return 1; }
    int rc = 0, printed = 0;
    for (int k = i; k < argc; k++) {
        WuEnt e;
        if (wu_stat_ent(argv[k], argv[k], &e)) {
            fprintf(stderr, "stat: %s: no such file\n", argv[k]);
            rc = 1;
            continue;
        }
        if (printed && !fmt) putchar('\n'); /* GNU separates blocks with a blank line */
        if (fmt) w3_stat_fmt(fmt, argv[k], &e);
        else w3_stat_block(argv[k], &e);
        printed = 1;
    }
    return rc;
}

