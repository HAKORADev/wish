/* sort — the sort applet, one file per tool (wish 0.5.0: the wave files are gone;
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

/* ------------------------------------------------------------------- sort --- */

static int g_sort_r, g_sort_n, g_sort_f, g_sort_h, g_sort_k, g_sort_t;

static char g_sort_tc; /* the -t separator when g_sort_t */


static const char *sort_key(const char *s) {
    return wu_sort_key_ex(s, g_sort_k, g_sort_t, g_sort_tc);
}


static int sort_cmp(const void *pa, const void *pb) {
    const char *a = *(const char *const *)pa, *b = *(const char *const *)pb;
    const char *ka = sort_key(a), *kb = sort_key(b);
    int c;
    if (g_sort_n) {
        double na = strtod(ka, NULL), nb = strtod(kb, NULL);
        c = na < nb ? -1 : na > nb ? 1 : 0;
    } else if (g_sort_h) {
        double ha, hb;
        int oka = wu_parse_hnum(ka, &ha), okb = wu_parse_hnum(kb, &hb);
        if (oka && okb) c = ha < hb ? -1 : ha > hb ? 1 : 0;
        else c = strcmp(a, b); /* GNU's last-resort compare for unparseable keys */
    } else {
        c = g_sort_f ? w2_foldcmp(ka, kb) : strcmp(ka, kb);
    }
    if (c == 0) c = strcmp(a, b); /* a deterministic total order behind equal keys */
    return g_sort_r ? -c : c;
}


static int sort_key_equal(const char *a, const char *b) { /* for -u, never reversed */
    const char *ka = sort_key(a), *kb = sort_key(b);
    if (g_sort_n) return strtod(ka, NULL) == strtod(kb, NULL);
    if (g_sort_h) {
        double ha, hb;
        if (wu_parse_hnum(ka, &ha) && wu_parse_hnum(kb, &hb)) return ha == hb;
        return strcmp(a, b) == 0;
    }
    return (g_sort_f ? w2_foldcmp(ka, kb) : strcmp(ka, kb)) == 0;
}


int wu_sort(int argc, char **argv) {
    g_sort_r = g_sort_n = g_sort_f = g_sort_h = g_sort_t = 0;
    g_sort_k = 1;
    int uniq = 0;
    int *ops = (int *)malloc((size_t)(argc > 1 ? argc : 2) * sizeof(int));
    if (!ops) wu_die();
    int nops = 0, i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--") == 0) { i++; break; } /* GNU: everything after is an operand */
        if (a[0] != '-' || !a[1]) { ops[nops++] = i; continue; }
        if (strcmp(a, "-k") == 0) {
            if (i + 1 >= argc || !argv[i + 1][0] || argv[i + 1][0] == '-') {
                fputs("sort: -k needs a field number\n", stderr);
                free(ops);
                return 2;
            }
            g_sort_k = atoi(argv[++i]);
            if (g_sort_k < 1) { fputs("sort: -k needs a field number of 1 or more\n", stderr); free(ops); return 2; }
            continue;
        }
        for (const char *p = a + 1; *p; p++) {
            if (*p == 'r') g_sort_r = 1;
            else if (*p == 'n') g_sort_n = 1;
            else if (*p == 'u') uniq = 1; /* the dedup happens after the sort */
            else if (*p == 'f') g_sort_f = 1;
            else if (*p == 'h') g_sort_h = 1;
            else if (*p == 'k') { /* the -kN inline form rides the same flag loop */
                g_sort_k = atoi(p + 1);
                if (g_sort_k < 1) { fputs("sort: -k needs a field number of 1 or more\n", stderr); free(ops); return 2; }
                break; /* the rest of this argument is the field number */
            }
            else if (*p == 't') { /* -t C: the rest of this argument is the separator, or the next one */
                const char *v = p + 1;
                if (!*v) {
                    if (i + 1 >= argc) { fputs("sort: empty tab\n", stderr); free(ops); return 2; }
                    v = argv[++i];
                }
                if (!*v) { fputs("sort: empty tab\n", stderr); free(ops); return 2; }
                if (v[1]) { fprintf(stderr, "sort: multi-character tab '%s'\n", v); free(ops); return 2; }
                g_sort_t = 1;
                g_sort_tc = v[0];
                break;
            }
            else { fprintf(stderr, "sort: unknown flag -%c\n", *p); free(ops); return 2; }
        }
    }
    for (; i < argc; i++) ops[nops++] = i; /* after "--": everything is an operand */
    if (g_sort_n && g_sort_h) {
        fputs("sort: -h and -n cannot be combined\n", stderr);
        free(ops);
        return 2;
    }
    LineBuf b;
    lb_init(&b);
    char **fargv = (char **)malloc((size_t)(nops + 1) * sizeof(char *));
    if (!fargv) wu_die();
    fargv[0] = (char *)"sort";
    for (int j = 0; j < nops; j++) fargv[j + 1] = argv[ops[j]];
    free(ops);
    int rc = read_streams(nops + 1, fargv, "sort", &b, NULL);
    free(fargv);
    if (rc) { /* GNU sort aborts on the first unreadable input: no output, exit 2 */
        lb_free(&b);
        return 2;
    }
    if (b.n > 1) qsort(b.v, (size_t)b.n, sizeof(char *), sort_cmp);
    for (int k = 0; k < b.n; k++) {
        if (uniq && k > 0 && sort_key_equal(b.v[k - 1], b.v[k])) continue;
        puts(b.v[k]);
    }
    lb_free(&b);
    return rc;
}

