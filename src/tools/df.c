/* df — the df applet, one file per tool (wish 0.5.0: the wave files are gone;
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

/* -------------------------------------------------------------------- df --- */

static int df_query(const char *name, const char *path, int human) {
#ifdef _WIN32
    wchar_t *w = wish_utf16(path);
    if (!w) return -1;
    ULARGE_INTEGER availq, totalq, freeq;
    int ok = GetDiskFreeSpaceExW(w, &availq, &totalq, &freeq) != 0;
    free(w);
    if (!ok) return -1;
    long long total = (long long)totalq.QuadPart;
    long long avail = (long long)availq.QuadPart;
#else
    struct statvfs st;
    if (statvfs(path, &st)) return -1;
    long long total = (long long)st.f_blocks * (long long)st.f_frsize;
    long long avail = (long long)st.f_bavail * (long long)st.f_frsize;
#endif
    long long used = total - avail;
    long long denom = used + avail;
    int pct = denom > 0 ? (int)(used * 100 / denom) : 0;
    char ts[24], us[24], as[24];
    if (human) {
        w2_human(total, ts, sizeof ts);
        w2_human(used, us, sizeof us);
        w2_human(avail, as, sizeof as);
    } else {
        snprintf(ts, sizeof ts, "%lld", total);
        snprintf(us, sizeof us, "%lld", used);
        snprintf(as, sizeof as, "%lld", avail);
    }
    printf("%-12s %12s %12s %12s %4d%% %s\n", name, ts, us, as, pct, path);
    return 0;
}


int wu_df(int argc, char **argv) {
    int human = 0, i = 1, rc = 0;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'h') human = 1;
            else { fprintf(stderr, "df: unknown flag -%c\n", *p); return 2; }
        }
    }
    printf("%-12s %12s %12s %12s %5s %s\n", "filesystem", "total", "used", "avail", "use%", "on");
    if (i < argc) {
        for (int k = i; k < argc; k++)
            if (df_query(argv[k], argv[k], human)) {
                fprintf(stderr, "df: %s: cannot read the filesystem\n", argv[k]);
                rc = 1;
            }
        return rc;
    }
#ifdef _WIN32
    DWORD mask = GetLogicalDrives(); /* no operands: every drive, like GNU's mount table */
    for (int letter = 0; letter < 26; letter++) {
        if (!(mask & (1u << letter))) continue;
        char root[4] = { (char)('A' + letter), ':', '\\', 0 };
        if (df_query(root, root, human)) continue; /* an empty drive is skipped quietly */
    }
#else
    if (df_query(".", ".", human)) { fputs("df: cannot read the filesystem\n", stderr); rc = 1; }
#endif
    return rc;
}

