/* which — the which applet, one file per tool (wish 0.5.0: the wave files are gone;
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

static char *w3_strdup_n(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1);
    if (!p) wu_die();
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}


/* ---------------------------------------------------------- which --- */
/* Honest scope: names are searched on PATH; -a lists every match instead of the first. A name
 * with a slash is tested as-is. Windows adds the .exe/.com/.bat/.cmd candidates when the name
 * carries no extension. An empty POSIX PATH entry is the current directory (a relative
 * candidate). Exit 0 only when every name was found. */

#ifdef _WIN32
static int w3_name_has_ext(const char *name) {
    const char *b = name;
    for (const char *p = name; *p; p++)
        if (*p == '/' || *p == '\\') b = p + 1;
    return strchr(b, '.') != NULL;
}
#endif


static int w3_executable(const char *path) {
#ifdef _WIN32
    if (wu_is_dir(path)) return 0;
    return wu_exists(path);
#else
    return access(path, X_OK) == 0;
#endif
}


/* tests one directory against one name; 1 when something matched (printed already) */
static int w3_print_matches(const char *dir, const char *name, int all) {
    char *cand[4];
    int nc = 0, found = 0;
    if (!*dir) {
        cand[nc++] = w3_strdup(name);
    } else {
#ifdef _WIN32
        if (w3_name_has_ext(name)) {
            cand[nc++] = wu_path_join(dir, name);
        } else {
            static const char *const exts[] = { ".exe", ".com", ".bat", ".cmd" };
            for (int e = 0; e < 4 && nc < 4; e++) {
                size_t n = strlen(name) + strlen(exts[e]) + 1;
                char *j = (char *)malloc(n);
                if (!j) wu_die();
                snprintf(j, n, "%s%s", name, exts[e]);
                cand[nc++] = wu_path_join(dir, j);
                free(j);
            }
        }
#else
        cand[nc++] = wu_path_join(dir, name);
#endif
    }
    for (int k = 0; k < nc; k++) {
        if (w3_executable(cand[k])) {
            puts(cand[k]);
            found = 1;
            if (!all) break;
        }
        free(cand[k]);
    }
    return found;
}


int wu_which(int argc, char **argv) {
    int all = 0, i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1] || strcmp(a, "--") == 0) break;
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'a') all = 1;
            else { fprintf(stderr, "which: unknown flag -%c\n", *p); return 2; }
        }
    }
    if (i >= argc) { fputs("which: no command given\n", stderr); return 1; }
    const char *path = getenv("PATH");
    if (!path) path = "";
    int rc = 0;
    for (int k = i; k < argc; k++) {
        const char *name = argv[k];
        int found = 0;
        if (strchr(name, '/') || strchr(name, '\\')) {
            if (w3_executable(name)) { puts(name); found = 1; }
        } else {
            const char *p = path;
            for (;;) {
                const char *e = p;
                while (*e && *e != ':' && *e != ';') e++;
                char *dir = w3_strdup_n(p, (size_t)(e - p));
                found = w3_print_matches(dir, name, all);
                free(dir);
                if (found && !all) break;
                if (!*e) break;
                p = e + 1;
            }
        }
        if (!found) rc = 1;
    }
    return rc;
}

