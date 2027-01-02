/* sed — the sed applet, one file per tool (wish 0.5.0: the wave files are gone;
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


/* -------------------------------------------------------------------- sed --- */
/* Commands: s/RE/repl/[g][i] (any delimiter; & is the whole match; \n \t \\ \& escapes),
 * d (delete), p (print), q (quit). Addresses: none, N, $, /RE/, and ranges N,M, /re/,N,
 * /re/,$ and /re/,/re2/ — one address per command plus one optional second endpoint,
 * ANDed in script order like GNU's simple cases; a trailing ! negates the address (the
 * range still tracks open/close, only the answer flips). The pattern subset is grep's BRE
 * half since round 34 WITH \( ) capture groups; replacement \1..\9 (and \0 = the whole
 * match) resolve from the recovered capture spans; pattern-side backrefs (\1 INSIDE the
 * regex) stay out of the engine, printed in wtools' usage.
 * -i[SUFFIX] rewrites each operand in place through a temp file in the same directory and
 * a rename (probed on GNU sed: line numbers restart per file, the last -i wins, a missing
 * operand is exit 2, no operands at all is exit 4 with "no input files", "-" is not stdin
 * under -i, a missing trailing newline survives, permissions are kept). -c is not GNU's:
 * wtools never had one, so none is invented. */

enum { SA_NONE, SA_LINE, SA_LAST, SA_RE };


typedef struct SedAddr {
    int kind;
    long line;
    char *re;
    int has2;
    int kind2;
    long line2;
    char *re2;
} SedAddr;



enum { SC_S, SC_D, SC_P, SC_Q };


typedef struct SedCmd {
    SedAddr addr;
    int op;
    char *re;    /* SC_S */
    char *repl;  /* SC_S */
    int sglobal; /* SC_S: g */
    int sicase;  /* SC_S: i */
    int ere;     /* the -E/-r flavor, invocation-wide (round 32: groups) */
    int closepos; /* SC_S: 1-based offset of the closing delimiter in the script (GNU's
                   * "char N" in the invalid-reference error) */
    int active;  /* range state while running */
    int negate;  /* the address carries ! — the predicate result flips, the range still tracks */
} SedCmd;


static char *w2_strdup_n(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1);
    if (!p) wu_die();
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}


/* reads one address (and optionally a second after a comma) before a command */
static int sed_parse_addr(const char **pp, SedAddr *addr) {
    const char *p = *pp;
    memset(addr, 0, sizeof *addr);
    addr->kind = SA_NONE;
    addr->kind2 = SA_NONE;
    if (*p >= '0' && *p <= '9') {
        addr->kind = SA_LINE;
        addr->line = strtol(p, (char **)&p, 10);
    } else if (*p == '$') {
        addr->kind = SA_LAST;
        p++;
    } else if (*p == '/') {
        p++;
        const char *start = p;
        while (*p && *p != '/') {
            if (*p == '\\' && p[1]) p++;
            p++;
        }
        if (!*p) return -1;
        addr->kind = SA_RE;
        addr->re = w2_strdup_n(start, (size_t)(p - start));
        p++;
    }
    if (*p == ',') {
        p++;
        addr->has2 = 1;
        if (*p >= '0' && *p <= '9') {
            addr->kind2 = SA_LINE;
            addr->line2 = strtol(p, (char **)&p, 10);
        } else if (*p == '$') {
            addr->kind2 = SA_LAST;
            p++;
        } else if (*p == '/') {
            p++;
            const char *start = p;
            while (*p && *p != '/') {
                if (*p == '\\' && p[1]) p++;
                p++;
            }
            if (!*p) return -1;
            addr->kind2 = SA_RE;
            addr->re2 = w2_strdup_n(start, (size_t)(p - start));
            p++;
        } else {
            return -1;
        }
    }
    *pp = p;
    return 0;
}


static int sed_parse_script(const char *script, SedCmd **out, int *ncmds, int ere) {
    int cap = 16, n = 0;
    SedCmd *cmds = (SedCmd *)calloc((size_t)cap, sizeof(SedCmd));
    if (!cmds) wu_die();
    const char *p = script;
    for (;;) {
        while (*p == ';' || *p == '\n') p++;
        if (!*p) break;
        if (n == cap) {
            cap *= 2;
            SedCmd *nc = (SedCmd *)realloc(cmds, (size_t)cap * sizeof(SedCmd));
            if (!nc) wu_die();
            cmds = nc;
        }
        SedCmd *c = &cmds[n];
        memset(c, 0, sizeof *c);
        if (sed_parse_addr(&p, &c->addr)) { fputs("sed: bad address\n", stderr); return -1; }
        if (*p == '!') { c->negate = 1; p++; }
        char op = *p++;
        if (op == 's') {
            if (!*p) { fputs("sed: s needs a delimiter\n", stderr); return -1; }
            char delim = *p++;
            const char *start = p;
            while (*p && *p != delim) { /* an escaped delimiter stays in the text */
                if (*p == '\\' && p[1]) p++;
                p++;
            }
            if (!*p) { fputs("sed: unterminated s command\n", stderr); return -1; }
            c->re = w2_strdup_n(start, (size_t)(p - start));
            p++;
            start = p;
            while (*p && *p != delim) {
                if (*p == '\\' && p[1]) p++;
                p++;
            }
            if (!*p) { fputs("sed: unterminated s command\n", stderr); return -1; }
            c->repl = w2_strdup_n(start, (size_t)(p - start));
            p++;
            c->closepos = (int)(p - script); /* 1-based: GNU's "char N" anchors here */
            while (*p == 'g' || *p == 'i') {
                if (*p == 'g') c->sglobal = 1;
                else c->sicase = 1;
                p++;
            }
            c->op = SC_S;
        } else if (op == 'd' || op == 'p' || op == 'q') {
            c->op = op == 'd' ? SC_D : op == 'p' ? SC_P : SC_Q;
        } else {
            fprintf(stderr, "sed: unknown command '%c'\n", op);
            return -1;
        }
        n++;
    }
    /* every regex is validated once, up front — never silently mis-matched */
    for (int k = 0; k < n; k++) {
        SedCmd *c = &cmds[k];
        c->ere = ere;
        if (c->addr.kind == SA_RE && wu_rx_match_ex(c->addr.re, "", 0, ere) < 0) {
            fputs("sed: bad pattern in address\n", stderr);
            return -1;
        }
        if (c->addr.has2 && c->addr.kind2 == SA_RE && wu_rx_match_ex(c->addr.re2, "", 0, ere) < 0) {
            fputs("sed: bad pattern in address\n", stderr);
            return -1;
        }
        if (c->op == SC_S) {
            if (wu_rx_match_ex(c->re, "", c->sicase, ere) < 0) {
                fputs("sed: bad pattern in s command\n", stderr);
                return -1;
            }
            /* GNU validates \N replacement refs up front and refuses the whole run
             * (probed: "sed: -e expression #1, char 7: invalid reference \1 on `s'
             * command's RHS", rc 1, nothing read); N is the closing delimiter's own
             * 1-based offset in the script, char-for-char on the probes */
            int ng = wu_rx_count_groups(c->re, ere);
            if (ng >= 0) {
                for (const char *q = c->repl; *q; q++) {
                    if (*q != '\\' || !q[1]) continue;
                    q++;
                    if (*q >= '1' && *q <= '9' && *q - '0' > ng) {
                        fprintf(stderr,
                                "sed: -e expression #1, char %d: invalid reference \\%c on `s' command's RHS\n",
                                c->closepos, *q);
                        return -1;
                    }
                }
            }
        }
    }
    *out = cmds;
    *ncmds = n;
    return 0;
}


static void sed_free_cmds(SedCmd *cmds, int n) {
    for (int k = 0; k < n; k++) {
        free(cmds[k].addr.re);
        free(cmds[k].addr.re2);
        free(cmds[k].re);
        free(cmds[k].repl);
    }
    free(cmds);
}


static int sed_addr_on(SedCmd *c, long idx, long total, const char *line) {
    SedAddr *a = &c->addr;
    if (a->kind == SA_NONE) return 1;
    if (!a->has2) {
        switch (a->kind) {
            case SA_LINE: return idx + 1 == a->line;
            case SA_LAST: return idx + 1 == total;
            default: return wu_rx_match_ex(a->re, line, 0, c->ere) == 1;
        }
    }
    int start_hit;
    switch (a->kind) {
        case SA_LINE: start_hit = idx + 1 == a->line; break;
        case SA_LAST: start_hit = idx + 1 == total; break;
        default: start_hit = wu_rx_match_ex(a->re, line, 0, c->ere) == 1; break;
    }
    int end_hit;
    switch (a->kind2) {
        case SA_LINE: end_hit = idx + 1 == a->line2; break;
        case SA_LAST: end_hit = idx + 1 == total; break;
        default: end_hit = wu_rx_match_ex(a->re2, line, 0, c->ere) == 1; break;
    }
    if (!c->active) {
        if (!start_hit) return 0;
        c->active = 1;
        if (end_hit) c->active = 0; /* a one-line range: open and closed on the same line */
        return 1;
    }
    if (end_hit) c->active = 0;
    return 1;
}


/* one s command over the whole line; returns the substitution count or -1. The
 * replacement speaks & (the whole match), \0 (also the whole match, GNU) and the
 * round-34 \1..\9 capture refs (BRE \(..\) and -E (..) groups alike; an unset group
 * expands empty, GNU's rule for a group that did not participate). */
static long sed_subst(const char *re, const char *repl, char **line, int icase, int gflag, int ere) {
    const char *s = *line;
    StrBuf b = {NULL, 0, 0};
    long from = 0, count = 0;
    long caps[20];
    for (;;) {
        long ms, me;
        int r = wu_rx_search_caps(re, s, from, icase, ere, &ms, &me, caps);
        if (r < 0) { free(b.s); return -1; }
        if (r == 0) break;
        sb_putn(&b, s + from, (size_t)(ms - from));
        for (const char *q = repl; *q; q++) { /* & is the whole match, \x the escapes */
            if (*q == '&') { sb_putn(&b, s + ms, (size_t)(me - ms)); continue; }
            if (*q == '\\' && q[1]) {
                q++;
                if (*q >= '0' && *q <= '9') { /* \0 and \1..\9: the capture refs */
                    int g = *q - '0';
                    long a = g == 0 ? ms : caps[g * 2];
                    long z = g == 0 ? me : caps[g * 2 + 1];
                    if (a >= 0 && z >= a) sb_putn(&b, s + a, (size_t)(z - a));
                    continue;
                }
                if (*q == 'n') sb_putn(&b, "\n", 1);
                else if (*q == 't') sb_putn(&b, "\t", 1);
                else sb_putn(&b, q, 1); /* \\ -> \, \& -> &, \/ -> /, \c -> c */
                continue;
            }
            sb_putn(&b, q, 1);
        }
        from = me;
        count++;
        if (!gflag) break;
        if (me == ms) { /* an empty match must advance or we loop forever */
            if (!s[me]) break;
            sb_putn(&b, s + me, 1);
            from = me + 1;
        }
    }
    sb_putn(&b, s + from, strlen(s + from));
    free(*line);
    *line = b.s;
    return count;
}


/* runs the parsed script over one LineBuf, writing the result to out; shared by the stdout
 * path and -i's temp files. final_nl==0 means the source's last line had no trailing
 * newline, so the cycle-end print of that line must not add one (GNU probed: sed 'p' on a
 * newline-less "aa" gives "aa\naa" — p's own copy always ends in \n, only the final print
 * honours the missing newline). */
static void sed_process(LineBuf *b, SedCmd *cmds, int ncmds, FILE *out, int quiet,
                        int final_nl, int *rc) {
    for (long idx = 0; idx < b->n; idx++) {
        char *line = b->v[idx]; /* owned here; subst may hand back a new one */
        int deleted = 0, quit = 0;
        for (int k = 0; k < ncmds && !deleted; k++) {
            SedCmd *c = &cmds[k];
            int hit = sed_addr_on(c, idx, b->n, line);
            if (c->negate) hit = !hit; /* the range state advanced inside; only the answer flips */
            if (!hit) continue;
            switch (c->op) {
                case SC_S:
                    if (sed_subst(c->re, c->repl, &line, c->sicase, c->sglobal, c->ere) < 0) {
                        fputs("sed: bad pattern\n", stderr); /* validated upfront; a guard */
                        *rc = 1;
                        deleted = 1;
                    }
                    break;
                case SC_D: deleted = 1; break;
                case SC_P: fputs(line, out); fputc('\n', out); break; /* p always ends in \n */
                case SC_Q: quit = 1; break;
            }
        }
        if (!deleted && !quiet) { /* -n kills the cycle-end print; p already printed */
            int last = idx == b->n - 1;
            fputs(line, out);
            if (!(last && !final_nl)) fputc('\n', out);
        }
        b->v[idx] = line;
        if (quit) break;
    }
}


/* builds a fresh temp path beside path (same directory so the rename stays atomic); the
 * caller frees. NULL when every candidate name is taken. */
static char *sed_temp_name(const char *path) {
    size_t dl = 0;
    for (const char *q = path; *q; q++)
        if (w2_is_sep(*q)) dl = (size_t)(q - path) + 1;
    size_t need = dl + 64;
    char *name = (char *)malloc(need);
    if (!name) wu_die();
    for (int tryn = 0; tryn < 1000; tryn++) {
        snprintf(name, need, "%.*s.sedtmp%d_%d", (int)dl, path,
#ifdef _WIN32
                 (int)_getpid(),
#else
                 (int)getpid(),
#endif
                 tryn);
        if (wu_exists(name)) continue;
        return name;
    }
    free(name);
    return NULL;
}


/* the -i pass: rewrite each operand in place. GNU probed: line numbers restart per file,
 * any unreadable operand is exit 2 (even when others succeed), "-" is not stdin under -i
 * (GNU says can't read it), the backup keeps the ORIGINAL bytes, and the permissions of
 * the original follow the rewrite (POSIX mode bits; Windows has none to carry here). */
static int sed_inplace(const char *const *paths, int npaths, SedCmd *cmds, int ncmds,
                       int quiet, const char *suffix) { /* the -E flavor rides in the cmds */
    int rc = 0;
    for (int p = 0; p < npaths; p++) {
        const char *path = paths[p];
        if (strcmp(path, "-") == 0) { /* GNU cannot read stdin in place */
            fprintf(stderr, "sed: -: cannot open\n");
            rc = 2;
            continue;
        }
        FILE *f = wu_open_read(path);
        if (!f) { wu_print_open_error("sed", path); rc = 2; continue; }
        LineBuf b;
        lb_init(&b);
        int final_nl = 1;
        char *raw = NULL;
        size_t cap = 0;
        while (wu_read_line(f, &raw, &cap)) {
            size_t n = strlen(raw);
            if (n && raw[n - 1] == '\n') raw[n - 1] = 0;
            else final_nl = 0;
            lb_push(&b, raw);
            raw = NULL;
            cap = 0;
        }
        free(raw);
        wu_close_read(f);
#ifndef _WIN32
        struct stat st;
        int have_mode = stat(path, &st) == 0; /* GNU keeps the original's permissions */
#endif
        char *tmp = sed_temp_name(path);
        if (!tmp) { fprintf(stderr, "sed: %s: cannot create the temp file\n", path); rc = 2; lb_free(&b); continue; }
        FILE *out = w2_open_write(tmp, 0);
        if (!out) {
            fprintf(stderr, "sed: %s: cannot write\n", tmp);
            rc = 2;
            wu_unlink_one(tmp);
            free(tmp);
            lb_free(&b);
            continue;
        }
        int prc = 0;
        sed_process(&b, cmds, ncmds, out, quiet, final_nl, &prc);  /* ere rides in the cmds */
        if (fclose(out) != 0) prc = 2;
        if (prc) { /* a processing failure must not leave a half result */
            wu_unlink_one(tmp);
            free(tmp);
            lb_free(&b);
            if (prc > rc) rc = prc;
            continue;
        }
        if (suffix[0]) { /* the backup keeps the ORIGINAL bytes */
            size_t bl = strlen(path) + strlen(suffix) + 1;
            char *bak = (char *)malloc(bl);
            if (!bak) wu_die();
            snprintf(bak, bl, "%s%s", path, suffix);
            if (wu_copy_file(path, bak)) {
                fprintf(stderr, "sed: %s: cannot create the backup\n", bak);
                rc = 2;
                free(bak);
                wu_unlink_one(tmp);
                free(tmp);
                lb_free(&b);
                continue;
            }
            free(bak);
        }
        if (wu_move_one(tmp, path)) {
            fprintf(stderr, "sed: %s: cannot rename the temp file over it\n", path);
            rc = 2;
            wu_unlink_one(tmp);
        }
#ifndef _WIN32
        else if (have_mode) chmod(path, st.st_mode & 07777);
#endif
        free(tmp);
        lb_free(&b);
    }
    return rc;
}


int wu_sed(int argc, char **argv) {
    int quiet = 0, inplace = 0, ere = 0, i = 1;
    char *suffix = NULL; /* -i's attached suffix; NULL until the first -i, GNU's last wins */
    StrBuf script = {NULL, 0, 0};
    int have_script = 0;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) break;
        if (strcmp(a, "-n") == 0) { quiet = 1; continue; }
        if (strcmp(a, "-E") == 0 || strcmp(a, "-r") == 0) { ere = 1; continue; }
        if (a[1] == 'i') { /* -i or -i.suffix, attached only; a later -i replaces the suffix */
            inplace = 1;
            free(suffix);
            suffix = w2_strdup(a + 2);
            continue;
        }
        if (strcmp(a, "-e") == 0) {
            if (i + 1 >= argc) { fputs("sed: -e needs a script\n", stderr); return 2; }
            i++;
            if (have_script) sb_putn(&script, ";", 1);
            sb_putn(&script, argv[i], strlen(argv[i]));
            have_script = 1;
            continue;
        }
        fprintf(stderr, "sed: unknown flag %s\n", a);
        return 2;
    }
    if (!have_script) {
        if (i >= argc) { fputs("sed: no script\n", stderr); return 2; }
        sb_putn(&script, argv[i], strlen(argv[i]));
        i++;
    }
    SedCmd *cmds = NULL;
    int ncmds = 0;
    if (sed_parse_script(script.s, &cmds, &ncmds, ere)) {
        free(script.s);
        free(suffix);
        return 1; /* GNU: every script compile error (unmatched [, unterminated s,
                   * an invalid \N ref) is exit 1, probed on GNU sed 4.x */
    }
    free(script.s);
    int rc;
    if (inplace) {
        if (i >= argc) { /* GNU: "sed: no input files", exit 4, only under -i */
            fputs("sed: no input files\n", stderr);
            sed_free_cmds(cmds, ncmds);
            free(suffix);
            return 4;
        }
        rc = sed_inplace((const char *const *)argv + i, argc - i, cmds, ncmds, quiet, suffix);
    } else {
        LineBuf b;
        lb_init(&b);
        int fnl;
        rc = read_streams(argc - i + 1, argv + i - 1, "sed", &b, &fnl);
        if (rc) rc = 2; /* GNU: any unreadable operand is exit 2, the rest still runs */
        sed_process(&b, cmds, ncmds, stdout, quiet, fnl, &rc);
        lb_free(&b);
    }
    sed_free_cmds(cmds, ncmds);
    free(suffix);
    return rc;
}

