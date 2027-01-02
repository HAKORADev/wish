/* tr — the tr applet, one file per tool (wish 0.5.0: the wave files are gone;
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

int wu_tr(int argc, char **argv) {
    int del = 0, squeeze = 0, complement = 0, i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1] || strcmp(a, "--") == 0) break;
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'd') del = 1;
            else if (*p == 's') squeeze = 1;
            else if (*p == 'c' || *p == 'C') complement = 1;
            else { fprintf(stderr, "tr: unknown flag -%c\n", *p); return 2; }
        }
    }
    int nops = argc - i;
    if (nops < 1) { fputs("tr: usage: tr [-cds] SET1 [SET2]\n", stderr); return 2; }
    if (!del && !squeeze && nops < 2) {
        fputs("tr: two sets are needed when translating\n", stderr);
        return 1;
    }
    if (del && !squeeze && nops > 1) { fputs("tr: extra operand\n", stderr); return 2; }

    static unsigned char p1[256], o1[256], p2[256], o2[256];
    int n1 = 0, n2 = 0;
    if (wu_tr_build(argv[i], p1, o1, &n1) != 0) {
        fputs("tr: bad set (unknown escape or reversed range)\n", stderr);
        return 1;
    }
    int have_set2 = 0;
    if (nops >= 2) {
        if (wu_tr_build(argv[i + 1], p2, o2, &n2) != 0) {
            fputs("tr: bad set (unknown escape or reversed range)\n", stderr);
            return 1;
        }
        have_set2 = 1;
    }
    if (n1 == 0) { fputs("tr: empty SET1\n", stderr); return 1; }
    if (have_set2 && !del && n2 == 0) { fputs("tr: empty SET2\n", stderr); return 1; }

    /* the effective SET1 after -c: the complement, in ascending byte order */
    unsigned char src[256];
    int nsrc = 0;
    if (complement) {
        for (int b = 0; b < 256; b++)
            if (!p1[b]) src[nsrc++] = (unsigned char)b;
    } else {
        memcpy(src, o1, (size_t)n1);
        nsrc = n1;
    }

    unsigned char delset[256], sqset[256], map[256];
    memset(delset, 0, sizeof delset);
    memset(sqset, 0, sizeof sqset);
    int translate = !del && have_set2;
    for (int b = 0; b < 256; b++) map[b] = (unsigned char)b;
    if (translate) {
        for (int k = 0; k < nsrc; k++) {
            int v = k < n2 ? o2[k] : o2[n2 - 1]; /* a short SET2 repeats its last char, like GNU */
            map[src[k]] = (unsigned char)v;
        }
    }
    if (del) {
        if (complement) { for (int b = 0; b < 256; b++) delset[b] = p1[b] ? 0 : 1; }
        else { for (int k = 0; k < n1; k++) delset[o1[k]] = 1; }
        if (have_set2 && squeeze) memcpy(sqset, p2, sizeof sqset);
    } else if (squeeze) {
        if (translate) memcpy(sqset, p2, sizeof sqset);
        else memcpy(sqset, p1, sizeof p1);
    }

    int last = -1;
    int c;
    while ((c = getchar()) != EOF) {
        unsigned char b = (unsigned char)c;
        if (del && delset[b]) continue;
        if (translate) b = map[b];
        if (squeeze && sqset[b] && b == last) continue;
        last = b;
        putchar(b);
    }
    return 0;
}

