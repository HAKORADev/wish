/* head — the head applet, one file per tool (wish 0.5.0: the wave files are gone;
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

/* ----------------------------------------------------------------------- head --- */

static long head_stream(FILE *f, long n) {
    char *line = NULL;
    size_t cap = 0;
    long k = 0;
    while (k < n && wu_read_line(f, &line, &cap)) { fputs(line, stdout); k++; }
    free(line);
    return k;
}


/* head -c N: exactly N bytes, in chunks */
static void head_bytes(FILE *f, long n) {
    char buf[65536];
    while (n > 0) {
        size_t want = n < (long)sizeof buf ? (size_t)n : sizeof buf;
        size_t got = fread(buf, 1, want, f);
        if (!got) break;
        fwrite(buf, 1, got, stdout);
        n -= (long)got;
    }
}


int wu_head(int argc, char **argv) {
    long n, bytes;
    int quiet, verbose, nops;
    int *ops = (int *)malloc((size_t)(argc > 1 ? argc : 2) * sizeof(int));
    if (!ops) wu_die();
    int bad = count_opt(argc, argv, "head", &n, &bytes, &quiet, &verbose, ops, &nops) < 0;
    if (bad) { free(ops); return 2; }
    if (nops == 0) {
        if (verbose) printf("==> standard input <==\n");
        if (bytes >= 0) head_bytes(stdin, bytes); else head_stream(stdin, n);
        free(ops);
        return 0;
    }
    int rc = 0;
    for (int j = 0; j < nops; j++) {
        int k = ops[j];
        if (verbose || (nops > 1 && !quiet)) printf("%s==> %s <==\n", j > 0 ? "\n" : "", argv[k]);
        FILE *f = wu_open_read(argv[k]);
        if (!f) { wu_print_open_error("head", argv[k]); rc = 1; continue; }
        if (bytes >= 0) head_bytes(f, bytes); else head_stream(f, n);
        wu_close_read(f);
    }
    free(ops);
    return rc;
}

