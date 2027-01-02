/* readlink — the readlink applet, one file per tool (wish 0.5.0: the wave files are gone;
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

/* ------------------------------------------------------- readlink --- */
/* Honest scope: the immediate target of a symlink or junction. POSIX uses readlink(2);
 * Windows opens the reparse point and decodes it, preferring the print name and stripping
 * the "\??\" device prefix from a substitute name. -f canonicalizes like realpath's default
 * (all but the last component must exist); -n omits the trailing newline. GNU takes exactly
 * one operand without -f. */

#ifdef _WIN32
static USHORT w4_us(const unsigned char *p) { USHORT v; memcpy(&v, p, 2); return v; }
static ULONG w4_ul(const unsigned char *p) { ULONG v; memcpy(&v, p, 4); return v; }

/* 0 ok with *target malloc'd, -1 not a reparse point (or an unsupported tag), -2 other failure
 * (errno set to ENOENT for a missing path) */
static int w4_win_link_target(const char *path, char **target) {
    wchar_t *w = wish_utf16(path);
    if (!w) { errno = ENOMEM; return -2; }
    HANDLE h = CreateFileW(w, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    free(w);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        errno = (e == 2 || e == 3) ? ENOENT : (e == 5 ? EACCES : EINVAL);
        return (e == 2 || e == 3) ? -2 : -1;
    }
    unsigned char buf[16 * 1024];
    DWORD got = 0;
    int ok = DeviceIoControl(h, FSCTL_GET_REPARSE_POINT, NULL, 0, buf, sizeof buf, &got, NULL);
    CloseHandle(h);
    if (!ok) {
        DWORD e = GetLastError();
        errno = (e == 4390 /* ERROR_NOT_A_REPARSE_POINT */) ? EINVAL : EIO;
        return e == 4390 ? -1 : -2;
    }
    ULONG tag = w4_ul(buf);
    /* the per-tag struct starts right after the fixed 8-byte header; the name offsets are
     * relative to that union start and count BYTES of UTF-16 */
    size_t base = 8;
    if (tag != IO_REPARSE_TAG_SYMLINK && tag != IO_REPARSE_TAG_MOUNT_POINT) {
        errno = EINVAL;
        return -1;
    }
    /* both tags share the layout SubstituteNameOffset, SubstituteNameLength,
     * PrintNameOffset, PrintNameLength (the symlink tag then carries a Flags dword) */
    unsigned po = w4_us(buf + base + 4), pl = w4_us(buf + base + 6);
    unsigned so = w4_us(buf + base), sl = w4_us(buf + base + 2);
    const wchar_t *pb = (const wchar_t *)(buf + base);
    const wchar_t *src = NULL;
    unsigned blen = 0;
    if (pl > 0) { src = pb + po / 2; blen = pl / 2; }
    else if (sl > 0) { src = pb + so / 2; blen = sl / 2; }
    else { errno = EINVAL; return -1; }
    wchar_t *wtmp = (wchar_t *)malloc((blen + 1) * sizeof(wchar_t));
    if (!wtmp) { errno = ENOMEM; return -2; }
    size_t wl = 0;
    while (wl < blen && src[wl]) wl++;
    memcpy(wtmp, src, wl * sizeof(wchar_t));
    wtmp[wl] = 0;
    if (wl >= 4 && wtmp[0] == '\\' && wtmp[1] == '?' && wtmp[2] == '?' && wtmp[3] == '\\') {
        memmove(wtmp, wtmp + 4, (wl - 3) * sizeof(wchar_t));
    }
    char *out = wish_utf8(wtmp);
    free(wtmp);
    if (!out) { errno = ENOMEM; return -2; }
    *target = out;
    return 0;
}
#endif


int wu_readlink(int argc, char **argv) {
    int canon = 0, nonl = 0, i = 1, ddash = -1, nops = 0;
    /* GNU permutes: -f/-n are collected wherever they appear, operands keep their order;
     * a "--" ends the flags and its followers are operands even when dash-like */
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) { nops++; continue; } /* an operand */
        if (strcmp(a, "--") == 0) { ddash = i; break; }
        if (strcmp(a, "-f") == 0) { canon = 1; continue; }
        if (strcmp(a, "-n") == 0) { nonl = 1; continue; }
        fprintf(stderr, "readlink: unknown flag %s\n", a);
        return 2;
    }
    if (ddash >= 0) nops += argc - ddash - 1;
    if (nops == 0) {
        fputs("readlink: missing operand\nusage: readlink [-f] [-n] FILE...\n", stderr);
        return 1; /* GNU exits 1 on a missing operand */
    }
    /* GNU's -n only suppresses the newline for a single operand */
    int nonl_eff = nonl && nops == 1;
    int rc = 0;
    for (int k = 1; k < argc; k++) {
        const char *in = argv[k];
        if ((ddash < 0 || k < ddash) && in[0] == '-' && in[1]) continue; /* flags above */
        char *out = NULL;
        int got = 0;
#ifdef _WIN32
        if (canon) {
            char *cwd = w4_cwd();
            char abs[W4_PATH_MAX];
            int nz = wu_path_normalize(in, cwd, 1, abs, sizeof abs);
            free(cwd);
            if (nz != 0) { rc = 1; continue; } /* GNU readlink fails silently */
            int ex = w4_win_exists(abs, 0);
            if (ex != 0) { rc = 1; continue; }
            out = w4_strdup(abs);
            got = 1;
        } else {
            int t = w4_win_link_target(in, &out);
            if (t == 0) got = 1;
            else { rc = 1; continue; } /* GNU readlink fails silently */
        }
#else
        if (canon) {
            /* GNU -f resolves symlinks like realpath's default mode (all but the last
             * component must exist); the Windows branch above stays lexical by design */
            char abs[W4_PATH_MAX];
            if (w4_canon_posix(in, abs, sizeof abs) != 0) { rc = 1; continue; }
            out = w4_strdup(abs);
            got = 1;
        } else {
            size_t cap = 256;
            for (;;) {
                char *b = (char *)malloc(cap);
                if (!b) { fprintf(stderr, "readlink: out of memory\n"); rc = 1; break; }
                ssize_t n = readlink(in, b, cap);
                if (n < 0) {
                    free(b);
                    rc = 1; /* GNU readlink fails silently: no stdout, no stderr */
                    break;
                }
                if ((size_t)n < cap) { b[n] = 0; out = b; got = 1; break; }
                free(b);
                cap *= 2;
            }
        }
#endif
        if (got) {
            if (nonl_eff) fputs(out, stdout);
            else puts(out);
            free(out);
        }
    }
    return rc;
}

