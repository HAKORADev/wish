/* du — the du applet, one file per tool (wish 0.5.0: the wave files are gone;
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

/* -------------------------------------------------------------------- du --- */

static void du_print(const char *path, long long bytes, int human) {
    char hs[24];
    if (human) w2_human(bytes, hs, sizeof hs);
    else snprintf(hs, sizeof hs, "%lld", bytes);
    printf("%s\t%s\n", hs, path);
}


/* byte totals of a directory tree (files only, honest: not allocated blocks); the subdir
 * lines print on the way out, children first, then the directory itself */
static long long du_walk(const char *path, int summarize, int human, int *rc) {
    WuEnt root;
    if (wu_stat_ent(path, path, &root)) {
        fprintf(stderr, "du: %s: cannot read\n", path);
        *rc = 1;
        return 0;
    }
    if (!root.isdir) {
        if (!summarize) du_print(path, root.size, human);
        return root.size;
    }
    long long total = 0;
    int count = 0;
    WuEnt *e = wu_list_dir(path, &count);
    if (!e) {
        fprintf(stderr, "du: %s: cannot read\n", path);
        *rc = 1;
        return 0;
    }
    for (int k = 0; k < count; k++) {
        char *full = wu_path_join(path, e[k].name);
        if (e[k].isdir) total += du_walk(full, summarize, human, rc);
        else total += e[k].size;
        free(full);
    }
    wu_free_ents(e, count);
    if (!summarize) du_print(path, total, human);
    return total;
}


int wu_du(int argc, char **argv) {
    int summarize = 0, human = 0, i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        for (const char *p = a + 1; *p; p++) {
            if (*p == 's') summarize = 1;
            else if (*p == 'h') human = 1;
            else { fprintf(stderr, "du: unknown flag -%c\n", *p); return 2; }
        }
    }
    char *dotbuf[2] = { (char *)".", NULL };
    char **ops = argv + i;
    int nops = argc - i;
    if (nops == 0) { ops = dotbuf; nops = 1; }
    int rc = 0;
    for (int k = 0; k < nops; k++) {
        long long t = du_walk(ops[k], summarize, human, &rc);
        if (summarize) du_print(ops[k], t, human);
    }
    return rc;
}

