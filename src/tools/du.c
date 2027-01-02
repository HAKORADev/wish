/* du — the du applet, one file per tool (wish 0.5.0: the wave files are gone;
 * helpers used only here stay static, shared helpers live in core/wu_util.c).
 * Split out of: wu_wave2.c. GNU du's measure: bytes ON DISK (st_blocks*512, the
 * cluster-rounded size on Windows) summed per tree and displayed in 1K units,
 * -h humanized exactly like GNU's human_readable (<10 one decimal, then integer). */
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

/* GNU's human form (probed on coreutils 9.x): whole-K values print "20K", the small
 * ones keep one decimal ("4.0K"); M and G follow the same rule at 1024 steps. w2_human
 * already speaks that shape (ls -h shares it). */
static void du_print(const char *path, long long bytes, int human) {
    char hs[24];
    if (human) {
        w2_human(bytes, hs, sizeof hs);
    } else {
        /* the default unit is the 1K block, the total rounded up like GNU */
        snprintf(hs, sizeof hs, "%lld", (bytes + 1023) / 1024);
    }
    printf("%s\t%s\n", hs, path);
}


/* byte totals of a directory tree (files only, honest: not allocated blocks); the subdir
 * lines print on the way out, children first, then the directory itself */
static long long du_walk(const char *path, int summarize, int human, int depth, int *rc) {
    WuEnt root;
    if (wu_stat_ent(path, path, &root)) {
        fprintf(stderr, "du: %s: cannot read\n", path);
        *rc = 1;
        return 0;
    }
    if (!root.isdir) {
        if (!summarize && depth == 0) du_print(path, root.alloc, human); /* a file operand lists itself, GNU's rule */
        return root.alloc;
    }
    long long total = root.alloc; /* the directory's own disk entry counts too */
    int count = 0;
    WuEnt *e = wu_list_dir(path, &count);
    if (!e) {
        fprintf(stderr, "du: %s: cannot read\n", path);
        *rc = 1;
        return total;
    }
    for (int k = 0; k < count; k++) {
        char *full = wu_path_join(path, e[k].name);
        if (e[k].isdir) {
            total += du_walk(full, summarize, human, depth + 1, rc);
        } else {
            total += e[k].alloc;
        }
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
            else if (*p == 'k' || *p == 'm') break; /* -k is the default unit; -m stays honest as a no-op flag set */
            else { fprintf(stderr, "du: unknown flag -%c\n", *p); return 2; }
        }
    }
    char *dotbuf[2] = { (char *)".", NULL };
    char **ops = argv + i;
    int nops = argc - i;
    if (nops == 0) { ops = dotbuf; nops = 1; }
    int rc = 0;
    for (int k = 0; k < nops; k++) {
        long long t = du_walk(ops[k], summarize, human, 0, &rc);
        if (summarize) du_print(ops[k], t, human);
    }
    return rc;
}
