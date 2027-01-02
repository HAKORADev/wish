/* echo — the echo applet, one file per tool (wish 0.5.0: the wave files are gone;
 * helpers used only here stay static, shared helpers live in core/wu_util.c).
 * Split out of: wu_text.c. */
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

/* ----------------------------------------------------------------------- echo --- */

/* -n drops the newline, -e interprets the usual escapes; flags must come first, like GNU. */
static void echo_write(const char *s, int esc) {
    if (!esc) { fputs(s, stdout); return; }
    for (const char *p = s; *p; p++) {
        if (*p != '\\') { fputc(*p, stdout); continue; }
        p++;
        switch (*p) {
            case 'n': fputc('\n', stdout); break;
            case 't': fputc('\t', stdout); break;
            case 'r': fputc('\r', stdout); break;
            case 'a': fputc('\a', stdout); break;
            case 'b': fputc('\b', stdout); break;
            case 'f': fputc('\f', stdout); break;
            case 'v': fputc('\v', stdout); break;
            case '\\': fputc('\\', stdout); break;
            case '0': { /* \0NNN octal, GNU style */
                int v = 0, d = 0;
                while (d < 3 && p[1] >= '0' && p[1] <= '7') { v = v * 8 + (p[1] - '0'); p++; d++; }
                fputc(v, stdout);
                break;
            }
            case 0: fputc('\\', stdout); p--; break; /* trailing backslash prints itself */
            default: fputc('\\', stdout); fputc(*p, stdout); break;
        }
    }
}


int wu_echo(int argc, char **argv) {
    int newline = 1, esc = 0, i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1]) {
        if (strcmp(argv[i], "-n") == 0) { newline = 0; i++; continue; }
        if (strcmp(argv[i], "-e") == 0) { esc = 1; i++; continue; }
        if (strcmp(argv[i], "-ne") == 0 || strcmp(argv[i], "-en") == 0) { newline = 0; esc = 1; i++; continue; }
        break;
    }
    int sep = 0;
    for (; i < argc; i++) {
        if (sep) fputc(' ', stdout);
        sep = 1;
        echo_write(argv[i], esc);
    }
    if (newline) fputc('\n', stdout);
    return 0;
}

