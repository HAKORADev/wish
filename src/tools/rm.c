/* rm — the rm applet, one file per tool (wish 0.5.0: the wave files are gone;
 * helpers used only here stay static, shared helpers live in core/wu_util.c).
 * Split out of: wu_fs.c. */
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

static int rm_tree(const char *path) {
    if (wu_final_dot(path) || wu_root_like(path)) {
        fprintf(stderr, "rm: refusing to remove '%s' (it is ., .. or a root)\n", path);
        return 1;
    }
    int count = 0, rc = 0;
    WuEnt *e = wu_list_dir(path, &count);
    if (e) {
        for (int i = 0; i < count; i++) {
            char *full = wu_path_join(path, e[i].name);
            if (e[i].isdir) rc |= rm_tree(full);
            else if (wu_unlink_one(full)) fprintf(stderr, "rm: %s: cannot remove\n", full), rc = 1;
            free(full);
        }
        wu_free_ents(e, count);
    }
    if (wu_rmdir_one(path)) { fprintf(stderr, "rm: %s: cannot remove\n", path); rc = 1; }
    return rc;
}


int wu_rm(int argc, char **argv) {
    int rec = 0, force = 0, i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'r' || *p == 'R') rec = 1;
            else if (*p == 'f') force = 1;
            else { fprintf(stderr, "rm: unknown flag -%c\n", *p); return 2; }
        }
    }
    if (i >= argc) { fputs("rm: no operands\n", stderr); return 2; }
    int rc = 0;
    for (int k = i; k < argc; k++) {
        const char *p = argv[k];
        if (wu_final_dot(p) && rec) {
            fprintf(stderr, "rm: refusing to remove '%s' (it is . or ..)\n", p);
            rc = 1;
            continue;
        }
        if (!wu_exists(p)) {
            if (!force) fprintf(stderr, "rm: %s: no such file\n", p), rc = 1;
            continue;
        }
        if (wu_is_dir(p)) {
            if (!rec) { fprintf(stderr, "rm: %s: is a directory (use -r)\n", p); rc = 1; continue; }
            rc |= rm_tree(p);
        } else if (wu_root_like(p) && strlen(p) <= 3) {
            fprintf(stderr, "rm: refusing to remove '%s' (preserve-root)\n", p);
            rc = 1;
        } else if (wu_unlink_one(p)) {
            fprintf(stderr, "rm: %s: cannot remove\n", p);
            rc = 1;
        }
    }
    return rc;
}

