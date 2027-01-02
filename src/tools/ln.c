/* ln — the ln applet, one file per tool (wish 0.5.0: the wave files are gone;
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

/* --------------------------------------------------------------------- ln --- */

#ifdef _WIN32
/* ln -s' fallback for stock Windows: a real symlink needs a privilege there, a directory
 * junction needs none, and readlink (wave 4) decodes both — so when CreateSymbolicLinkW
 * fails and the target is an existing directory, ln -s makes a junction instead. The
 * buffer follows the documented REPARSE_DATA_BUFFER mount-point layout byte for byte
 * ( SubstituteName = "\\??\\" + absolute target, its length INCLUDES the terminating
 * NUL; PrintName = the bare target, same NUL rule ), written as raw bytes like wave 4's
 * decoder so the struct packing cannot bite. Returns 1 when the junction exists. */
static int w2_junction_fallback(const char *target, const char *linkname) {
    if (!wu_is_dir(target)) return 0;
    if (wu_mkdir_one(linkname)) return 0;
    wchar_t wcwd[1024];
    DWORD ncwd = GetCurrentDirectoryW(1024, wcwd);
    char *cwd8 = ncwd && ncwd < 1024 ? wish_utf8(wcwd) : NULL;
    char abs[2048];
    wchar_t *wabs = NULL, *wlink = NULL;
    unsigned char *buf = NULL;
    HANDLE h = INVALID_HANDLE_VALUE;
    int ok = 0;
    if (cwd8 && wu_path_normalize(target, cwd8, 1, abs, sizeof abs) == 0) wabs = wish_utf16(abs);
    if (wabs) wlink = wish_utf16(linkname);
    if (wlink) {
        h = CreateFileW(wlink, GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            /* SubstituteName: "\\??\" + target + NUL; PrintName: target + NUL. The length
             * fields count BYTES including the NULs — the mount-point quirk that mklink
             * and every junction reader rely on. */
            size_t wl = wcslen(wabs);
            unsigned subst_b = (unsigned)((wl + 4 + 1) * 2); /* \??\ + target + NUL */
            unsigned print_b = (unsigned)((wl + 1) * 2);
            buf = (unsigned char *)calloc(1, 16 * 1024);
            if (buf) {
                ULONG tag = IO_REPARSE_TAG_MOUNT_POINT;
                USHORT datalen = (USHORT)(8 + subst_b + print_b); /* 4 USHORT fields + strings */
                USHORT off = 0;
                memcpy(buf, &tag, 4);
                memcpy(buf + 4, &datalen, 2);            /* ReparseDataLength */
                /* Reserved (buf+6) stays zero */
                memcpy(buf + 8, &off, 2);                /* SubstituteNameOffset = 0 */
                memcpy(buf + 10, &subst_b, 2);           /* SubstituteNameLength */
                memcpy(buf + 12, &subst_b, 2);           /* PrintNameOffset follows it */
                memcpy(buf + 14, &print_b, 2);           /* PrintNameLength */
                WCHAR sub[2200];
                _snwprintf(sub, 2200, L"\\??\\%ls", wabs);
                memcpy(buf + 16, sub, subst_b);
                memcpy(buf + 16 + subst_b, wabs, print_b); /* print name is the bare target + NUL */
                DWORD got = 0;
                ok = DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, buf, 8 + datalen,
                                     NULL, 0, &got, NULL) != 0;
            }
            CloseHandle(h);
        }
    }
    free(cwd8);
    free(wabs);
    free(wlink);
    free(buf);
    if (!ok) wu_rmdir_one(linkname); /* drop the empty dir so the caller reports honestly */
    return ok ? 1 : 0;
}
#endif


int wu_ln(int argc, char **argv) {
    int sym = 0, force = 0, i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        for (const char *p = a + 1; *p; p++) {
            if (*p == 's') sym = 1;
            else if (*p == 'f') force = 1;
            else { fprintf(stderr, "ln: unknown flag -%c\n", *p); return 2; }
        }
    }
    if (i >= argc || argc - i > 2) { fputs("ln: usage: ln [-sf] target [linkname]\n", stderr); return 2; }
    const char *target = argv[i];
    char *linkname;
    if (argc - i == 2) {
        linkname = w2_strdup(argv[i + 1]);
    } else {
        const char *b = target; /* no linkname: the target's basename in the current dir */
        for (const char *q = target; *q; q++)
            if (w2_is_sep(*q)) b = q + 1;
        linkname = w2_strdup(b);
    }
    if (!*linkname) { fputs("ln: empty link name\n", stderr); free(linkname); return 1; }
    if (force && wu_exists(linkname)) wu_unlink_one(linkname);
    if (wu_exists(linkname)) { fprintf(stderr, "ln: %s: exists\n", linkname); free(linkname); return 1; }
    int ok;
#ifdef _WIN32
    wchar_t *wt = wish_utf16(target), *wl = wish_utf16(linkname);
    if (!wt || !wl) { free(wt); free(wl); free(linkname); return 1; }
    if (sym) {
        /* CreateSymbolicLinkW(link, target, flags): the unprivileged-create flag only
         * exists on newer Windows, so try it and retry without; when both fail and the
         * target is a directory, a junction stands in for the symlink (stock Windows
         * needs no privilege for one) */
        ok = CreateSymbolicLinkW(wl, wt, 0x2) != 0 || CreateSymbolicLinkW(wl, wt, 0) != 0;
        if (!ok) ok = w2_junction_fallback(target, linkname);
    } else {
        ok = CreateHardLinkW(wl, wt, NULL) != 0;
    }
    free(wt);
    free(wl);
#else
    ok = sym ? symlink(target, linkname) == 0 : link(target, linkname) == 0;
#endif
    if (!ok) {
        fprintf(stderr, "ln: %s: cannot create the link%s\n", linkname,
                sym ? " (symlinks need privileges on Windows; a junction works only for directories)" : "");
        free(linkname);
        return 1;
    }
    free(linkname);
    return 0;
}

