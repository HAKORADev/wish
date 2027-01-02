/* ls — the ls applet, one file per tool (wish 0.5.0: the wave files are gone;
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


typedef struct LsOpt {
    int all, longf, one, columns, rec;
} LsOpt;


/* --------------------------------------------------------------------------- ls --- */

#ifdef _WIN32
static int tty_width(void) {
    HANDLE h = (HANDLE)_get_osfhandle(_fileno(stdout));
    CONSOLE_SCREEN_BUFFER_INFO cs;
    if (GetConsoleScreenBufferInfo(h, &cs)) return cs.srWindow.Right - cs.srWindow.Left + 1;
    return 80;
}
#else
static int tty_width(void) { return 80; } /* the replica has no tty sizing; 80 is fine */
#endif


static void ls_date(long long t, char *out, size_t n) {
    time_t tt = (time_t)t;
    struct tm *tm = localtime(&tt);
    if (tm) strftime(out, n, "%Y-%m-%d %H:%M", tm);
    else snprintf(out, n, "?");
}


static void ls_long(const WuEnt *e) {
    char mode[11], date[32];
    wu_mode_str(e->isdir, e->readonly, mode);
    ls_date(e->mtime, date, sizeof date);
    printf("%s %10lld %s %s\n", mode, e->size, date, e->name);
}


/* prints one directory block (optionally the dot rows, the entries, then -R recursion into
 * the subdirectories in listing order, each with its own header); returns 0 or 1 */
static int ls_dir(const char *path, const LsOpt *o, int *blocks, int header) {
    int count = 0;
    WuEnt *e = wu_list_dir(path, &count);
    if (!e) { fprintf(stderr, "ls: %s: cannot read\n", path); return 1; }
    if ((*blocks)++) printf("\n");
    if (header) printf("%s:\n", path);
    if (o->all) {
        /* . and .. lead the listing, with their own metadata when long-form */
        WuEnt dots[2];
        if (o->longf) {
            char *d1 = wu_path_join(path, ".");
            char *d2 = wu_path_join(path, "..");
            if (wu_stat_ent(d1, ".", &dots[0])) { free(d1); }
            else ls_long(&dots[0]);
            if (wu_stat_ent(d2, "..", &dots[1])) { free(d2); }
            else ls_long(&dots[1]);
            free(d1); free(d2);
        } else {
            printf(".\n..\n");
        }
    }
    if (o->longf) {
        for (int j = 0; j < count; j++) ls_long(&e[j]);
    } else if (o->columns) {
        int width = tty_width(), maxlen = 1;
        for (int j = 0; j < count; j++) {
            int l = (int)strlen(e[j].name);
            if (l > maxlen) maxlen = l;
        }
        int col = maxlen + 2;
        if (col > width) col = width;
        int per = width / col; if (per < 1) per = 1;
        for (int j = 0; j < count; j++) {
            if (j && j % per == 0) printf("\n");
            if (j % per == per - 1 || j == count - 1) printf("%s\n", e[j].name);
            else printf("%-*s", col, e[j].name);
        }
    } else {
        for (int j = 0; j < count; j++) printf("%s\n", e[j].name);
    }
    int rc = 0;
    if (o->rec) {
        for (int j = 0; j < count; j++) {
            if (!e[j].isdir) continue;
            char *full = wu_path_join(path, e[j].name);
            rc |= ls_dir(full, o, blocks, 1);
            free(full);
        }
    }
    wu_free_ents(e, count);
    return rc;
}


int wu_ls(int argc, char **argv) {
    LsOpt o = {0, 0, 0, 0, 0};
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'a') o.all = 1;
            else if (*p == 'l') o.longf = 1;
            else if (*p == '1') o.one = 1;
            else if (*p == 'R') o.rec = 1;
            else { fprintf(stderr, "ls: unknown flag -%c\n", *p); return 2; }
        }
    }
    /* the operands: "." when none were given */
    char *dotbuf[2] = { (char *)".", NULL };
    char **ops = argv + i;
    int nops = argc - i;
    if (nops == 0) { ops = dotbuf; nops = 1; }
    int tty = 0;
#ifdef _WIN32
    tty = _isatty(_fileno(stdout));
#else
    tty = isatty(1);
#endif
    o.columns = tty && !o.longf && !o.one ? 1 : 0;

    int rc = 0, blocks = 0;
    for (int k = 0; k < nops; k++) {
        const char *path = ops[k];
        if (!wu_exists(path)) { fprintf(stderr, "ls: %s: no such file\n", path); rc = 1; continue; }
        if (!wu_is_dir(path)) {
            WuEnt e;
            if (o.longf) {
                if (wu_stat_ent(path, path, &e)) { fprintf(stderr, "ls: %s: cannot read\n", path); rc = 1; continue; }
                if (blocks++) printf("\n");
                ls_long(&e);
            } else {
                if (blocks++) printf("\n");
                printf("%s\n", path);
            }
            continue;
        }
        rc |= ls_dir(path, &o, &blocks, nops > 1 || o.rec);
    }
    return rc;
}

