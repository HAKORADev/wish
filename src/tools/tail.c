/* tail — the tail applet, one file per tool (wish 0.5.0: the wave files are gone;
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

/* ----------------------------------------------------------------------- tail --- */

/* prints the last n lines via a ring buffer of line copies */
static long tail_stream(FILE *f, long n) {
    if (n <= 0) { /* still read to EOF so a pipe behaves, but print nothing */
        char *line = NULL; size_t cap = 0;
        while (wu_read_line(f, &line, &cap)) { if (n > 0) fputs(line, stdout); }
        free(line);
        return 0;
    }
    char **ring = (char **)calloc((size_t)n, sizeof(char *));
    if (!ring) wu_die();
    long count = 0, at = 0;
    char *line = NULL;
    size_t cap = 0;
    while (wu_read_line(f, &line, &cap)) {
        free(ring[at]);
        ring[at] = line;
        line = NULL; cap = 0;
        at = (at + 1) % n;
        count++;
    }
    free(line);
    long start = count < n ? 0 : at; /* at is the oldest slot once the buffer wrapped */
    long show = count < n ? count : n;
    for (long k = 0; k < show; k++) fputs(ring[(start + k) % n], stdout);
    for (long k = 0; k < n; k++) free(ring[k]);
    free(ring);
    return show;
}


/* tail -c N: the last N bytes (the whole stream is buffered; honest for terminal use) */
static void tail_bytes(FILE *f, long n) {
    size_t cap = 65536, len = 0;
    char *all = (char *)malloc(cap);
    if (!all) wu_die();
    size_t got;
    while ((got = fread(all + len, 1, cap - len, f)) > 0) {
        len += got;
        if (len == cap) { cap *= 2; char *p = (char *)realloc(all, cap); if (!p) wu_die(); all = p; }
    }
    if (n > 0 && (size_t)n < len) fwrite(all + len - (size_t)n, 1, (size_t)n, stdout);
    else fwrite(all, 1, len, stdout);
    free(all);
}


int wu_tail(int argc, char **argv) {
    long n, bytes;
    int quiet, verbose, nops;
    int *ops = (int *)malloc((size_t)(argc > 1 ? argc : 2) * sizeof(int));
    if (!ops) wu_die();
    int bad = count_opt(argc, argv, "tail", &n, &bytes, &quiet, &verbose, ops, &nops) < 0;
    if (bad) { free(ops); return 2; }
    if (nops == 0) {
        if (verbose) printf("==> standard input <==\n");
        if (bytes >= 0) tail_bytes(stdin, bytes); else tail_stream(stdin, n);
        free(ops);
        return 0;
    }
    int rc = 0;
    for (int j = 0; j < nops; j++) {
        int k = ops[j];
        if (verbose || (nops > 1 && !quiet)) printf("%s==> %s <==\n", j > 0 ? "\n" : "", argv[k]);
        FILE *f = wu_open_read(argv[k]);
        if (!f) { wu_print_open_error("tail", argv[k]); rc = 1; continue; }
        if (bytes >= 0) tail_bytes(f, bytes); else tail_stream(f, n);
        wu_close_read(f);
    }
    free(ops);
    return rc;
}

