/* wc — the wc applet, one file per tool (wish 0.5.0: the wave files are gone;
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

static void wc_one(FILE *f, long long *l, long long *w, long long *b, long long *m) {
    long long lines = 0, words = 0, bytes = 0, chars = 0;
    int inword = 0, partial = 0, want = 0, c;
    while ((c = fgetc(f)) != EOF) {
        bytes++;
        if (c == '\n') lines++;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v') inword = 0;
        else if (!inword) { inword = 1; words++; }
        wc_utf8_step((unsigned char)c, &partial, &want, &chars);
    }
    *l = lines; *w = words; *b = bytes; *m = chars;
}


/* GNU's column order is lines words chars bytes, whatever flag order they came in. The
 * column width is GNU's estimate: 1 (bare) when there are no file operands or exactly one
 * file operand with exactly one column; otherwise the digits of the summed regular-file
 * sizes, floored at 7 when any successfully statted operand is not a regular file (a pipe
 * or "-"). Verified against coreutils' wc.c compute_number_width/get_input_fstatus. */
static int wc_width = 1;


static void wc_print(long long l, long long w, long long m, long long b, int fl, int fw, int fm, int fb, const char *name, int with_name) {
    int sep = 0;
    if (fl) { printf("%*lld", wc_width, l); sep = 1; }
    if (fw) { printf("%s%*lld", sep ? " " : "", wc_width, w); sep = 1; }
    if (fm) { printf("%s%*lld", sep ? " " : "", wc_width, m); sep = 1; }
    if (fb) { printf("%s%*lld", sep ? " " : "", wc_width, b); sep = 1; }
    if (with_name && name) printf(" %s", name);
    printf("\n");
}


/* one operand's width contribution: 0 stat-failed (skipped), 1 regular, 2 non-regular */
static int wc_operand_kind(const char *path, long long *size) {
    *size = 0;
#ifdef _WIN32
    if (strcmp(path, "-") == 0) {
        DWORD t = GetFileType(GetStdHandle(STD_INPUT_HANDLE));
        return t == FILE_TYPE_DISK ? 1 : 2; /* a disk-redirected stdin counts regular */
    }
    wchar_t *w = wish_utf16(path);
    if (!w) return 0;
    WIN32_FILE_ATTRIBUTE_DATA at;
    int ok = GetFileAttributesExW(w, GetFileExInfoStandard, &at);
    free(w);
    if (!ok) return 0;
    *size = ((long long)at.nFileSizeHigh << 32) | at.nFileSizeLow;
    return (at.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 2 : 1;
#else
    struct stat st;
    int r;
    if (strcmp(path, "-") == 0) r = fstat(fileno(stdin), &st);
    else r = stat(path, &st);
    if (r != 0) return 0;
    *size = (long long)st.st_size;
    return S_ISREG(st.st_mode) ? 1 : 2;
#endif
}


int wu_wc(int argc, char **argv) {
    int fl = 0, fw = 0, fm = 0, fb = 0;
    /* GNU permutes: the flags are collected wherever they appear, operands keep order */
    int i, first = argc;
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-l") == 0) fl = 1;
        else if (strcmp(argv[i], "-w") == 0) fw = 1;
        else if (strcmp(argv[i], "-m") == 0) fm = 1;
        else if (strcmp(argv[i], "-c") == 0) fb = 1;
        else if (strcmp(argv[i], "--") == 0) { first = i + 1; break; }
        else if (argv[i][0] != '-' || !argv[i][1]) { if (i < first) first = i; }
    }
    if (!fl && !fw && !fm && !fb) { fl = fw = fb = 1; } /* no flags: GNU's three columns */
    int files = 0;
    for (int k = first; k < argc; k++) {
        if (argv[k][0] == '-' && argv[k][1]) continue; /* a permuted flag */
        files++;
    }
    /* the column width, computed the way coreutils does (see wc_print above). stdin only:
     * GNU still fstats stdin when more than one column is requested, so a piped stdin pads
     * to 7 while a single column stays bare */
    if (files == 0) {
        if ((fl + fw + fm + fb) == 1) {
            wc_width = 1;
        } else {
            long long sz;
            int kind = wc_operand_kind("-", &sz);
            wc_width = 1;
            if (kind == 1) for (; 10 <= sz; sz /= 10) wc_width++;
            if (wc_width < 7 && kind == 2) wc_width = 7;
        }
    } else if (files == 1 && (fl + fw + fm + fb) == 1) {
        wc_width = 1;
    } else {
        long long total = 0;
        int nonreg = 0;
        for (int k = first; k < argc; k++) {
            if (argv[k][0] == '-' && argv[k][1]) continue;
            long long sz;
            int kind = wc_operand_kind(argv[k], &sz);
            if (kind == 2) nonreg = 1;
            else if (kind == 1) {
                if (total > LLONG_MAX / 2) { total = LLONG_MAX; break; }
                total += sz;
            }
        }
        wc_width = 1;
        for (; 10 <= total; total /= 10) wc_width++;
        if (wc_width < 7 && nonreg) wc_width = 7;
    }
    long long tl = 0, tw = 0, tm = 0, tb = 0;
    int rc = 0;
    for (int k = first; k < argc; k++) {
        if (argv[k][0] == '-' && argv[k][1]) continue;
        long long l, w, m, b;
        if (strcmp(argv[k], "-") == 0) { wc_one(stdin, &l, &w, &b, &m); }
        else {
            FILE *f = wu_open_read(argv[k]);
            if (!f) { wu_print_open_error("wc", argv[k]); rc = 1; continue; }
            wc_one(f, &l, &w, &b, &m);
            fclose(f);
        }
        wc_print(l, w, m, b, fl, fw, fm, fb, argv[k], 1);
        tl += l; tw += w; tm += m; tb += b;
    }
    if (files == 0) { wc_one(stdin, &tl, &tw, &tb, &tm); wc_print(tl, tw, tm, tb, fl, fw, fm, fb, NULL, 0); }
    else if (files > 1) wc_print(tl, tw, tm, tb, fl, fw, fm, fb, "total", 1);
    return rc;
}

