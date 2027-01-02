/* nl — the nl applet, one file per tool (wish 0.5.0: the wave files are gone;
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

/* ------------------------------------------------------------- nl --- */
/* Honest scope: -b a|t|n, -w N, -s SEP, -v N, -i N, -n ln|rn|rz. Non-numbered lines print the
 * number field as spaces, then the separator, then the line — GNU's shape. The number field is
 * capped at 32 columns here (an honest error says so). */

static int w3_parse_long(const char *v, long *out) {
    char *end = NULL;
    long n = strtol(v, &end, 10);
    if (end == v || *end) return 0;
    *out = n;
    return 1;
}


int wu_nl(int argc, char **argv) {
    char bstyle = 't', nfmt = 'r';
    long width = 6, start = 1, step = 1;
    const char *sep = "\t";
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        char k = 0;
        const char *val = NULL;
        if (a[1] == 'b' || a[1] == 'n' || a[1] == 'w' || a[1] == 's' || a[1] == 'v' || a[1] == 'i') {
            k = a[1];
            if (a[2]) val = a + 2;
        } else {
            fprintf(stderr, "nl: unknown flag %s\n", a);
            return 2;
        }
        if (!val) {
            if (i + 1 >= argc) { fprintf(stderr, "nl: -%c needs a value\n", k); return 2; }
            val = argv[++i];
        }
        if (k == 'b') {
            if ((val[0] != 'a' && val[0] != 't' && val[0] != 'n') || val[1]) {
                fputs("nl: -b needs a, t or n\n", stderr);
                return 2;
            }
            bstyle = val[0];
        } else if (k == 'n') {
            if (strcmp(val, "ln") == 0) nfmt = 'l';
            else if (strcmp(val, "rn") == 0) nfmt = 'r';
            else if (strcmp(val, "rz") == 0) nfmt = 'z';
            else { fputs("nl: -n needs ln, rn or rz\n", stderr); return 2; }
        } else {
            if (k == 's') { sep = val; continue; }
            long n;
            if (!w3_parse_long(val, &n)) { fprintf(stderr, "nl: -%c needs a number\n", k); return 2; }
            if (k == 'w') {
                if (n < 1 || n > 32) { fputs("nl: -w needs a width of 1..32\n", stderr); return 2; }
                width = n;
            } else if (k == 'v') start = n;
            else if (k == 'i') step = n;
        }
    }
    LineBuf b;
    lb_init(&b);
    int rc = w3_read_streams(argc - i + 1, argv + i - 1, "nl", &b);
    long num = start;
    char field[40];
    for (int k = 0; k < b.n; k++) {
        const char *line = b.v[k];
        int numbered = 0;
        if (bstyle == 'a') numbered = 1;
        else if (bstyle == 't') numbered = line[0] != 0;
        if (numbered) {
            if (nfmt == 'r') snprintf(field, sizeof field, "%*ld", (int)width, num);
            else if (nfmt == 'l') snprintf(field, sizeof field, "%-*ld", (int)width, num);
            else snprintf(field, sizeof field, "%0*ld", (int)width, num);
            num += step;
            fputs(field, stdout);
            fputs(sep, stdout);
        } else {
            /* GNU pads the whole prefix with spaces — the number field plus the
             * separator's width, not the separator itself */
            snprintf(field, sizeof field, "%*s", (int)(width + strlen(sep)), "");
            fputs(field, stdout);
        }
        puts(line);
    }
    lb_free(&b);
    return rc;
}

