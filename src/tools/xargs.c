/* xargs — the xargs applet, one file per tool (wish 0.5.0: the wave files are gone;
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

static char *w4_strdup_n(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1);
    if (!p) wu_die();
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}


/* converts the GetEnvironmentStringsW block into the CRT's expected array-of-pointers form
 * (the r28 env spawn passed the raw block — that is CreateProcess's format, not the CRT's;
 * fixed in wave 4). *arr points into *blk; free the strings block first, then the array. */
#ifdef _WIN32
static wchar_t **w4_env_arr(wchar_t **blk) {
    wchar_t *b = GetEnvironmentStringsW();
    if (!b) { *blk = NULL; return NULL; }
    *blk = b;
    int n = 0;
    for (const wchar_t *p = b; *p; p += wcslen(p) + 1) n++;
    wchar_t **arr = (wchar_t **)malloc((size_t)(n + 1) * sizeof(wchar_t *));
    if (!arr) { FreeEnvironmentStringsW(b); *blk = NULL; return NULL; }
    int k = 0;
    for (const wchar_t *p = b; *p; p += wcslen(p) + 1) arr[k++] = (wchar_t *)p;
    arr[n] = NULL;
    return arr;
}
#endif


static int w4_spawn(const char *cmd, char **argv, int nargs) {
    (void)nargs; /* the POSIX branch replaces the process and takes argv straight */
#ifdef _WIN32
    wchar_t *cmdw = wish_utf16(cmd);
    if (!cmdw) return 127;
    wchar_t **av = (wchar_t **)calloc((size_t)(nargs + 2), sizeof(wchar_t *));
    if (!av) { free(cmdw); return 126; }
    for (int k = 0; k < nargs; k++) av[k] = wish_utf16(argv[k]);
    wchar_t *blk = NULL;
    wchar_t **env = w4_env_arr(&blk);
    int rc;
    if (!env) rc = 126;
    else {
        intptr_t r = _wspawnvpe(_P_WAIT, cmdw, av, env);
        if (r < 0) {
            rc = (errno == ENOENT) ? 127 : 126;
            fprintf(stderr, "xargs: %s: %s\n", cmd, rc == 127 ? "command not found" : "cannot execute");
        } else rc = (int)r;
        FreeEnvironmentStringsW(blk);
        free(env);
    }
    free(cmdw);
    for (int k = 0; k < nargs; k++) free(av[k]);
    free(av);
    return rc;
#else
    pid_t pid = fork();
    if (pid < 0) { fprintf(stderr, "xargs: fork: %s\n", strerror(errno)); return 126; }
    if (pid == 0) {
        execvp(cmd, argv);
        fprintf(stderr, "xargs: %s: %s\n", cmd, errno == ENOENT ? "command not found" : strerror(errno));
        _exit(errno == ENOENT ? 127 : 126);
    }
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return 126;
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    return 125;
#endif
}


/* GNU -I substitution: every occurrence of STR in `s` becomes `item`; malloc'd */
static char *w4_ireplace(const char *s, const char *str, const char *item) {
    size_t sl = strlen(str), il = strlen(item);
    size_t hits = 0;
    for (const char *p = s; (p = strstr(p, str)) != NULL; p += sl) hits++;
    char *out = (char *)malloc(strlen(s) + hits * (il > sl ? il - sl : 0) + 1);
    if (!out) wu_die();
    char *w = out;
    const char *p = s;
    for (;;) {
        const char *h = strstr(p, str);
        if (!h) { strcpy(w, p); break; }
        memcpy(w, p, (size_t)(h - p));
        w += h - p;
        memcpy(w, item, il);
        w += il;
        p = h + sl;
    }
    return out;
}


int wu_xargs(int argc, char **argv) {
    int nul = 0, norun = 0, trace = 0;
    long per = -1;               /* -n N */
    const char *delim = NULL;    /* -d C */
    const char *istr = NULL;     /* -I STR */
    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        if (strcmp(a, "--") == 0) { i++; break; }
        if (strcmp(a, "-0") == 0) { nul = 1; delim = NULL; continue; }
        if (strcmp(a, "-r") == 0) { norun = 1; continue; }
        if (strcmp(a, "-t") == 0) { trace = 1; continue; }
        if (a[1] == 'n') {
            const char *v = a[2] ? a + 2 : NULL;
            if (!v && i + 1 < argc) v = argv[++i];
            if (!v || !*v || atol(v) < 1) { fputs("xargs: -n needs a positive number\n", stderr); return 2; }
            per = atol(v);
            istr = NULL; /* GNU: -n and -I are mutually exclusive */
            continue;
        }
        if (a[1] == 'd') {
            const char *v = a[2] ? a + 2 : NULL;
            if (!v && i + 1 < argc) v = argv[++i];
            if (!v || !*v) { fputs("xargs: -d needs a delimiter character\n", stderr); return 2; }
            if (v[1]) { fputs("xargs: -d takes one character\n", stderr); return 2; }
            delim = v;
            nul = 0;
            continue;
        }
        if (a[1] == 'I') {
            const char *v = a[2] ? a + 2 : NULL;
            if (!v && i + 1 < argc) v = argv[++i];
            if (!v || !*v) { fputs("xargs: -I needs a replace string\n", stderr); return 2; }
            istr = v;
            per = -1;
            continue;
        }
        fprintf(stderr, "xargs: unknown flag %s\n", a);
        return 2;
    }
    const char *cmd = i < argc ? argv[i] : NULL;
    int ninit = argc - i - (cmd ? 1 : 0);
    char **init = cmd ? argv + i + 1 : NULL;
    if (istr && ninit == 0) { fputs("xargs: -I needs initial arguments to substitute into\n", stderr); return 2; }

    /* collect stdin whole, then split per the mode; each item consumes at least one byte of
     * the buffer, so len + 2 slots can never overflow */
    size_t len;
    char *buf = w4_slurp(stdin, &len);
    int icap = (int)(len + 2);
    char **items = (char **)malloc((size_t)icap * sizeof(char *));
    if (!items) wu_die();
    int nitems = 0;
    if (nul) {
        /* exact NUL-separated items; the buffer carries them as embedded NULs */
        char *p = buf, *end = buf + len;
        while (p < end) {
            items[nitems++] = p;
            p += strlen(p) + 1;
        }
    } else if (delim) {
        /* exact single-character-separated items, newlines stay ordinary bytes */
        char *p = buf, *end = buf + len, *start = buf;
        while (p < end) {
            if (*p == delim[0]) {
                *p = 0;
                items[nitems++] = start;
                start = p + 1;
            }
            p++;
        }
        if (start < end) items[nitems++] = start;
    } else if (istr) {
        /* -I: one item per line, trimmed, blank lines skipped */
        char *p = buf;
        while (p <= buf + len) {
            char *nl = p < buf + len ? strchr(p, '\n') : NULL;
            size_t n = nl ? (size_t)(nl - p) : strlen(p);
            while (n > 0 && (p[0] == ' ' || p[0] == '\t' || p[0] == '\r')) { p++; n--; }
            while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t' || p[n - 1] == '\r')) n--;
            if (n > 0 && nitems < icap) { items[nitems] = w4_strdup_n(p, n); nitems++; }
            if (!nl) break;
            p = nl + 1;
        }
    } else {
        nitems = wu_xargs_split(buf, items, icap);
    }
    int owned = istr ? 1 : 0; /* -I items are strdup'd, the rest point into buf */

    int worst = 0, saw123 = 0;
    if (nitems == 0 && !norun) {
        /* GNU runs the command once with no items when input is empty and -r is absent;
         * the child's argv[0] must be the command name itself (execvp convention) */
        if (!cmd) { char *noargs[1]; noargs[0] = (char *)"echo"; wu_echo(1, noargs); }
        else {
            char **av = (char **)malloc((size_t)(ninit + 2) * sizeof(char *));
            if (!av) wu_die();
            av[0] = (char *)cmd;
            for (int j = 0; j < ninit; j++) av[1 + j] = init[j];
            av[ninit + 1] = NULL;
            int rc = w4_spawn(cmd, av, ninit + 1);
            free(av);
            if (rc == 126 || rc == 127) worst = rc;
            else if (rc > 0) saw123 = 1;
        }
    }
    if (istr && worst == 0) {
        /* the guard above rejects -I with no initial arguments, so cmd is non-NULL here */
        for (int k = 0; k < nitems; k++) {
            char **av = (char **)malloc((size_t)(ninit + 2) * sizeof(char *));
            if (!av) wu_die();
            av[0] = (char *)cmd;
            for (int j = 0; j < ninit; j++) av[1 + j] = w4_ireplace(init[j], istr, items[k]);
            if (trace) {
                for (int j = 0; j < ninit + 1; j++) fprintf(stderr, "%s%s", j ? " " : "", av[j]);
                fputc('\n', stderr);
            }
            int rc = w4_spawn(cmd, av, ninit + 1);
            for (int j = 1; j < ninit + 1; j++) free(av[j]); /* av[0] aliases cmd */
            free(av);
            if (rc == 126 || rc == 127) { worst = rc; break; }
            if (rc > 0) saw123 = 1;
        }
    } else if (worst == 0) {
        int at = 0;
        while (at < nitems) {
            int batch = per > 0 ? per : nitems - at;
            if (!cmd) {
                char **av = (char **)malloc((size_t)(batch + 2) * sizeof(char *));
                if (!av) wu_die();
                av[0] = (char *)"echo";
                for (int k = 0; k < batch; k++) av[1 + k] = items[at + k];
                wu_echo(batch + 1, av);
                free(av);
            } else {
                int na = ninit + batch + 1;
                char **av = (char **)malloc((size_t)(na + 1) * sizeof(char *));
                if (!av) wu_die();
                av[0] = (char *)cmd;
                int w = 1;
                for (int j = 0; j < ninit; j++) av[w++] = init[j];
                for (int k = 0; k < batch; k++) av[w++] = items[at + k];
                av[w] = NULL;
                if (trace) {
                    for (int j = 0; j < na; j++) fprintf(stderr, "%s%s", j ? " " : "", av[j]);
                    fputc('\n', stderr);
                }
                int rc = w4_spawn(cmd, av, na);
                free(av);
                if (rc == 126 || rc == 127) { worst = rc; break; }
                if (rc > 0) saw123 = 1;
            }
            at += batch;
        }
    }
    if (owned) for (int k = 0; k < nitems; k++) free(items[k]);
    free(items);
    free(buf);
    if (worst) return worst;
    if (saw123) return 123;
    return 0;
}

