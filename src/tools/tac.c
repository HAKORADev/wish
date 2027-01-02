/* tac — the tac applet, one file per tool (wish 0.5.0: the wave files are gone;
 * helpers used only here stay static, shared helpers live in core/wu_util.c).
 * Split out of: wu_wave4.c. */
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

/* ----------------------------------------------------------- tac --- */
/* Reads each file (or stdin) whole, collects the record boundaries and prints the records in
 * reverse. Default mode records own their trailing separator; -b records own their leading
 * separator, so the first record keeps none. Both match the reference tac byte for byte on
 * the round corpus. */

/* one stream in, reversed records out; returns 0 or 1 (the caller ORs the statuses) */
static int w4_tac_emit(FILE *f, const char *sep, size_t seplen, int before) {
    size_t n, total;
    char *all = w4_slurp(f, &n);
    total = n;
    all[total] = 0;
    /* the separator positions (forward scan); each record owns one separator: the one after
     * it by default, the one before it with -b */
    size_t nsep = 0;
    for (size_t p = 0; p + seplen <= total; ) {
        if (memcmp(all + p, sep, seplen) == 0) { nsep++; p += seplen; }
        else p++;
    }
    /* boundaries: after-mode b[k] = end of record k (its separator included);
     * before-mode  b[k] = start of record k (its separator included); the first record
     * before any separator is [0, s0) with no leading separator. */
    size_t *bounds = (size_t *)malloc((nsep + 4) * sizeof(size_t));
    if (!bounds) wu_die();
    int nb = 0;
    if (!before) {
        bounds[nb++] = 0;
        for (size_t p = 0; p + seplen <= total; ) {
            if (memcmp(all + p, sep, seplen) == 0) { bounds[nb++] = p + seplen; p += seplen; }
            else p++;
        }
        if (bounds[nb - 1] < total) bounds[nb++] = total; /* a last record without a sep */
    } else {
        /* before-mode: boundaries at the separator positions; the tail after the last
         * separator is the last record, and text before the first separator is the head
         * record with no leading separator (bounds[0] = 0) */
        size_t first = (size_t)-1;
        for (size_t p = 0; p + seplen <= total; ) {
            if (memcmp(all + p, sep, seplen) == 0) {
                if (first == (size_t)-1) first = p;
                bounds[nb++] = p;
                p += seplen;
            } else p++;
        }
        if (first == (size_t)-1) { bounds[nb++] = 0; }
        else if (first > 0) {
            memmove(bounds + 1, bounds, (size_t)nb * sizeof(size_t));
            bounds[0] = 0;
            nb++;
        }
        if (bounds[nb - 1] < total) bounds[nb++] = total;
    }
    /* print the records in reverse; zero-length slots (the -b head) emit nothing */
    for (int k = nb - 1; k > 0; k--) {
        size_t lo = bounds[k - 1], hi = bounds[k];
        if (hi > lo) fwrite(all + lo, 1, hi - lo, stdout);
    }
    if (nb > 0) {
        size_t hi = bounds[0];
        if (hi > 0) fwrite(all, 1, hi, stdout);
    }
    free(bounds);
    free(all);
    return 0;
}


int wu_tac(int argc, char **argv) {
    int before = 0, i = 1;
    const char *sep = "\n";
    size_t seplen = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        if (strcmp(a, "--") == 0) { i++; break; }
        if (strcmp(a, "-b") == 0) { before = 1; continue; }
        if (strcmp(a, "-r") == 0) { fputs("tac: -r is not supported (regex separators are out of scope)\n", stderr); return 2; }
        if (a[1] == 's') {
            const char *s = a[2] ? a + 2 : NULL;
            if (!s && i + 1 < argc) s = argv[++i];
            if (!s || !*s) { fputs("tac: -s needs a separator string\n", stderr); return 2; }
            sep = s;
            seplen = strlen(s);
            continue;
        }
        fprintf(stderr, "tac: unknown flag %s\n", a);
        return 2;
    }
    int rc = 0;
    /* GNU tac reverses EACH file's records separately and emits file by file, so the
     * whole-buffer state lives inside the emit step */
    int any = (i < argc);
    for (int k = i; k < argc; k++) {
        FILE *f;
        if (strcmp(argv[k], "-") == 0) f = stdin;
        else {
            f = wu_open_read(argv[k]);
            if (!f) { wu_print_open_error("tac", argv[k]); rc = 1; continue; }
        }
        rc |= w4_tac_emit(f, sep, seplen, before);
        if (f != stdin) wu_close_read(f);
    }
    if (!any) rc |= w4_tac_emit(stdin, sep, seplen, before);
    return rc;
}

