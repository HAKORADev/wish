/* env — the env applet, one file per tool (wish 0.5.0: the wave files are gone;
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

#ifdef _WIN32
static int w3_env_snapshot(char ***out) {
    wchar_t *blk = GetEnvironmentStringsW();
    if (!blk) { *out = NULL; return 0; }
    int cap = 32, n = 0;
    char **v = (char **)malloc((size_t)cap * sizeof(char *));
    if (!v) wu_die();
    for (const wchar_t *p = blk; *p; p += wcslen(p) + 1) {
        char *s = wish_utf8(p);
        if (!s) continue;
        if (n == cap) {
            cap *= 2;
            char **nv = (char **)realloc(v, (size_t)cap * sizeof(char *));
            if (!nv) wu_die();
            v = nv;
        }
        v[n++] = s;
    }
    FreeEnvironmentStringsW(blk);
    *out = v;
    return n;
}
#else
extern char **environ;
static int w3_env_snapshot(char ***out) {
    int n = 0;
    while (environ[n]) n++;
    char **v = (char **)malloc((size_t)(n > 0 ? n : 1) * sizeof(char *));
    if (!v) wu_die();
    for (int k = 0; k < n; k++) v[k] = environ[k];
    *out = v;
    return n;
}
#endif


int wu_env(int argc, char **argv) {
    int empty = 0, i = 1;
    char **unsets = (char **)calloc((size_t)(argc > 1 ? argc : 2), sizeof(char *));
    char **sets = (char **)calloc((size_t)(argc > 1 ? argc : 2), sizeof(char *));
    if (!unsets || !sets) wu_die();
    int nunsets = 0, nsets = 0;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        if (strcmp(a, "--") == 0) { i++; break; }
        if (a[1] == 'i' && !a[2]) { empty = 1; continue; }
        if (a[1] == 'u') {
            const char *name = a[2] ? a + 2 : NULL;
            if (!name && i + 1 < argc) name = argv[++i];
            if (!name) { fputs("env: -u needs a name\n", stderr); return 2; }
            if (strchr(name, '=')) { fputs("env: -u needs a name without =\n", stderr); return 2; }
            unsets[nunsets++] = (char *)name;
            continue;
        }
        fprintf(stderr, "env: unknown flag %s\n", a);
        return 2;
    }
    /* assignments first; the first non-assignment starts the command */
    int cmd_at = -1;
    for (int k = i; k < argc; k++) {
        const char *eq = strchr(argv[k], '=');
        if (eq && eq != argv[k]) sets[nsets++] = argv[k];
        else { cmd_at = k; break; }
    }

    char **base = NULL;
    int nbase = w3_env_snapshot(&base);
    int maxout = nbase + nsets + nunsets + 1;
    char **eff = (char **)malloc((size_t)(maxout > 0 ? maxout : 1) * sizeof(char *));
    if (!eff) wu_die();
    int neff = wu_env_apply(base, nbase, empty, unsets, nunsets, sets, nsets, eff, maxout);
    if (base) free(base);
    free(unsets);
    free(sets);

    if (cmd_at < 0 || cmd_at >= argc) {
        for (int k = 0; k < neff; k++) puts(eff[k]);
        for (int k = 0; k < neff; k++) free(eff[k]);
        free(eff);
        return 0;
    }
    const char *cmd = argv[cmd_at];
    int rc;
#ifdef _WIN32
    wchar_t *cmdw = wish_utf16(cmd);
    if (!cmdw) { rc = 127; }
    else {
        int na = argc - cmd_at + 1;
        wchar_t **av = (wchar_t **)calloc((size_t)na, sizeof(wchar_t *));
        if (!av) wu_die();
        for (int k = 0; k < na - 1; k++) av[k] = wish_utf16(argv[cmd_at + k]);
        av[na - 1] = NULL;
        /* the CRT's _wspawnvpe wants an array of pointers to environment strings (its own
         * format), not the CreateProcess-style sequential block — wave 3 passed the raw
         * block, which the child would have read as pointer garbage; wave 4 fixed it */
        wchar_t **envp = (wchar_t **)calloc((size_t)(neff + 1), sizeof(wchar_t *));
        if (!envp) wu_die();
        for (int k = 0; k < neff; k++) envp[k] = wish_utf16(eff[k]);
        envp[neff] = NULL;
        intptr_t r = _wspawnvpe(_P_WAIT, cmdw, av, envp);
        if (r < 0) fprintf(stderr, "env: %s: command not found\n", cmd);
        rc = r < 0 ? 127 : (int)r;
        free(cmdw);
        for (int k = 0; k < na; k++) free(av[k]);
        free(av);
        for (int k = 0; k < neff; k++) free(envp[k]);
        free(envp);
    }
#else
    char **envp = (char **)calloc((size_t)(neff + 1), sizeof(char *));
    if (!envp) wu_die();
    for (int k = 0; k < neff; k++) envp[k] = eff[k];
    execvpe(cmd, argv + cmd_at, envp);
    fprintf(stderr, "env: %s: %s\n", cmd, strerror(errno));
    rc = 127;
#endif
    for (int k = 0; k < neff; k++) free(eff[k]);
    free(eff);
    return rc;
}

