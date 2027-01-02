/* find — the find applet, one file per tool (wish 0.5.0: the wave files are gone;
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


/* ------------------------------------------------------------------- find --- */
/* A GNU-shaped expression tree: tests (-name -iname -type -mtime -newer), actions
 * (-print -delete) and operators ! -a/-and -o/-or with ( ) grouping, GNU's precedence
 * (! binds over -a over -o, adjacent terms join with an implicit -a). Actions fire in
 * evaluation order and return their success, so -print and -delete gate what follows
 * them like GNU. Without ANY action the whole tree runs as ( expr ) -a -print; -delete
 * anywhere makes the walk depth-first (children before their directory, GNU's -depth)
 * and suppresses the wrap. -maxdepth is a global option GNU accepts anywhere in the
 * expression (before or after tests). The literal "." start point is never deleted
 * (GNU's own rule, silent); parse errors carry GNU's wording and exit 1. */

enum { FN_NAME, FN_TYPE, FN_MTIME, FN_NEWER, FN_PRINT, FN_DELETE,
       FN_NOT, FN_AND, FN_OR, FN_TRUE };



typedef struct FNode {
    int kind;
    char *pat;      /* -name/-iname pattern, borrowed from argv */
    int iname;      /* -iname folds the case */
    char type;      /* 'f' or 'd' */
    long mtime_days;
    int mtime_sign; /* -1 fewer, 0 exactly, 1 more */
    char *newer;    /* -newer reference path, borrowed */
    long long newer_mtime; /* filled after the parse, one stat per -newer node */
    struct FNode *l, *r;
} FNode;



typedef struct FParse {
    char **argv;
    int argc;
    int i;
    int err;     /* 1: a message is already out, the caller exits 1 */
    long maxdepth; /* the global -maxdepth value, -1 unlimited */
} FParse;



typedef struct FindWalk {
    const FNode *root;
    long maxdepth; /* -1: unlimited */
    int depthfirst; /* -delete anywhere: children before their directory */
    int rc;
    long long now;
} FindWalk;


static FNode *fnode_new(int kind) {
    FNode *n = (FNode *)calloc(1, sizeof(FNode));
    if (!n) wu_die();
    n->kind = kind;
    return n;
}


static void fnode_free(FNode *n) {
    if (!n) return;
    fnode_free(n->l);
    fnode_free(n->r);
    free(n);
}


static int fp_more(const FParse *p) { return p->i < p->argc && !p->err; }


/* a token that can begin a term: anything except a closer, the -o operator and the end */
static int fp_term_start(const FParse *p) {
    if (!fp_more(p)) return 0;
    const char *a = p->argv[p->i];
    if (!strcmp(a, ")") || !strcmp(a, "-o") || !strcmp(a, "-or")) return 0;
    return 1;
}


static void fp_badop(FParse *p, const char *op) {
    fprintf(stderr, "find: invalid expression; you have used a binary operator '%s' with nothing before it.\n", op);
    p->err = 1;
}


static FNode *find_parse_or(FParse *p);

static FNode *find_parse_and(FParse *p);

static FNode *find_parse_not(FParse *p);


static FNode *find_parse_atom(FParse *p) {
    if (!fp_more(p)) { p->err = 1; return NULL; }
    const char *a = p->argv[p->i];
    if (!strcmp(a, "(")) {
        p->i++;
        FNode *root = find_parse_or(p);
        if (p->err) return root;
        if (!fp_more(p) || strcmp(p->argv[p->i], ")") != 0) {
            fputs("find: invalid expression; I was expecting to find a ')' somewhere but did not see one.\n", stderr);
            p->err = 1;
            fnode_free(root);
            return NULL;
        }
        p->i++;
        return root;
    }
    if (!strcmp(a, ")")) { fputs("find: you have too many ')'\n", stderr); p->err = 1; return NULL; }
    if (!strcmp(a, "-o") || !strcmp(a, "-or")) { fp_badop(p, "-o"); return NULL; }
    if (!strcmp(a, "-a") || !strcmp(a, "-and")) { fp_badop(p, "-a"); return NULL; }
    if (a[0] != '-' && strcmp(a, "!")) {
        /* a path-looking token after the expression began */
        fprintf(stderr, "find: paths must precede expression: `%s'\n", a);
        p->err = 1;
        return NULL;
    }
    if (!strcmp(a, "-maxdepth")) {
        /* a global option: GNU takes it anywhere in the expression, tests may surround it */
        p->i++;
        if (!fp_more(p)) { fputs("find: missing argument to `-maxdepth'\n", stderr); p->err = 1; return NULL; }
        char *end = NULL;
        long v = strtol(p->argv[p->i], &end, 10);
        if (end == p->argv[p->i] || *end || v < 0) {
            fprintf(stderr, "find: Expected a positive decimal integer argument to -maxdepth, but got \xE2\x80\x98%s\xE2\x80\x99\n", p->argv[p->i]);
            p->err = 1;
            return NULL;
        }
        p->maxdepth = v;
        p->i++;
        if (!fp_term_start(p)) return fnode_new(FN_TRUE); /* nothing follows the option */
        return find_parse_not(p); /* the option is transparent to the next term */
    }
    if (!strcmp(a, "-name") || !strcmp(a, "-iname")) {
        p->i++;
        if (!fp_more(p)) { fprintf(stderr, "find: missing argument to `%s'\n", a); p->err = 1; return NULL; }
        FNode *n = fnode_new(FN_NAME);
        n->pat = p->argv[p->i];
        n->iname = (strcmp(a, "-iname") == 0);
        p->i++;
        return n;
    }
    if (!strcmp(a, "-type")) {
        p->i++;
        if (!fp_more(p)) { fputs("find: missing argument to `-type'\n", stderr); p->err = 1; return NULL; }
        const char *t = p->argv[p->i];
        if ((t[0] != 'f' && t[0] != 'd') || t[1]) {
            fprintf(stderr, "find: Unknown argument to -type: %s\n", t);
            p->err = 1;
            return NULL;
        }
        FNode *n = fnode_new(FN_TYPE);
        n->type = t[0];
        p->i++;
        return n;
    }
    if (!strcmp(a, "-mtime")) {
        p->i++;
        if (!fp_more(p)) { fputs("find: missing argument to `-mtime'\n", stderr); p->err = 1; return NULL; }
        const char *tok = p->argv[p->i];
        const char *v = tok;
        int sign = 0;
        if (*v == '-') { sign = -1; v++; }
        else if (*v == '+') { sign = 1; v++; }
        char *end = NULL;
        long d = strtol(v, &end, 10);
        if (end == v || *end) {
            fprintf(stderr, "find: invalid argument `%s' to `-mtime'\n", tok);
            p->err = 1;
            return NULL;
        }
        FNode *n = fnode_new(FN_MTIME);
        n->mtime_days = d;
        n->mtime_sign = sign;
        p->i++;
        return n;
    }
    if (!strcmp(a, "-newer")) {
        p->i++;
        if (!fp_more(p)) { fputs("find: missing argument to `-newer'\n", stderr); p->err = 1; return NULL; }
        FNode *n = fnode_new(FN_NEWER);
        n->newer = p->argv[p->i];
        p->i++;
        return n;
    }
    if (!strcmp(a, "-print")) { p->i++; return fnode_new(FN_PRINT); }
    if (!strcmp(a, "-delete")) { p->i++; return fnode_new(FN_DELETE); }
    fprintf(stderr, "find: unknown predicate `%s'\n", a);
    p->err = 1;
    return NULL;
}


static FNode *find_parse_not(FParse *p) {
    int nots = 0;
    while (fp_more(p) && (!strcmp(p->argv[p->i], "!") || !strcmp(p->argv[p->i], "-not"))) { nots++; p->i++; }
    if (nots && !fp_more(p)) {
        fputs("find: expected an expression after '!'\n", stderr);
        p->err = 1;
        return NULL;
    }
    FNode *a = find_parse_atom(p);
    if (p->err) return a;
    while (nots--) {
        FNode *n = fnode_new(FN_NOT);
        n->l = a;
        a = n;
    }
    return a;
}


static FNode *find_parse_and(FParse *p) {
    FNode *l = find_parse_not(p);
    if (p->err) return l;
    for (;;) {
        int explicit_a = fp_more(p) && (!strcmp(p->argv[p->i], "-a") || !strcmp(p->argv[p->i], "-and"));
        if (explicit_a) {
            p->i++;
            if (!fp_term_start(p)) {
                if (fp_more(p) && (!strcmp(p->argv[p->i], "-o") || !strcmp(p->argv[p->i], "-or"))) {
                    /* GNU: "-name x -a -o" reports the empty -o side (probed) */
                    fp_badop(p, p->argv[p->i]);
                    fnode_free(l);
                    return NULL;
                }
                if (!fp_more(p)) {
                    fputs("find: expected an expression after '-a'\n", stderr);
                    p->err = 1;
                    fnode_free(l);
                    return NULL;
                }
                break; /* a ')': the caller's group check handles it */
            }
        } else if (!fp_term_start(p)) break; /* no implicit term follows */
        FNode *r = find_parse_not(p);
        if (p->err) { fnode_free(l); return r; }
        FNode *n = fnode_new(FN_AND);
        n->l = l;
        n->r = r;
        l = n;
    }
    return l;
}


static FNode *find_parse_or(FParse *p) {
    FNode *l = find_parse_and(p);
    if (p->err) return l;
    while (fp_more(p) && (!strcmp(p->argv[p->i], "-o") || !strcmp(p->argv[p->i], "-or"))) {
        p->i++;
        if (!fp_term_start(p)) {
            fputs("find: expected an expression after '-o'\n", stderr);
            p->err = 1;
            fnode_free(l);
            return NULL;
        }
        FNode *r = find_parse_and(p);
        if (p->err) { fnode_free(l); return r; }
        FNode *n = fnode_new(FN_OR);
        n->l = l;
        n->r = r;
        l = n;
    }
    return l;
}


static char *fold_dup(const char *s) {
    char *p = w2_strdup(s);
    for (char *q = p; *q; q++) *q = (char)tolower((unsigned char)*q);
    return p;
}


static int find_eval(const FNode *n, FindWalk *w, const char *path, const WuEnt *e) {
    switch (n->kind) {
    case FN_NAME: {
        int r;
        if (n->iname) {
            char *lp = fold_dup(n->pat), *ln = fold_dup(e->name);
            if (!lp || !ln) r = 0;
            else {
                r = wu_fnmatch(lp, ln);
                free(lp);
                free(ln);
            }
        } else {
            r = wu_fnmatch(n->pat, e->name);
        }
        return r == 1;
    }
    case FN_TYPE:
        return (n->type == 'd') == (e->isdir != 0);
    case FN_MTIME: {
        long age = (long)((w->now - e->mtime) / 86400);
        if (age < 0) age = 0;
        if (n->mtime_sign < 0) return age < n->mtime_days;
        if (n->mtime_sign > 0) return age > n->mtime_days;
        return age == n->mtime_days;
    }
    case FN_NEWER:
        return e->mtime > n->newer_mtime;
    case FN_PRINT:
        puts(path);
        return 1;
    case FN_DELETE:
        /* the literal "." start point stays, like GNU's own -delete (silent) */
        if (wu_final_dot(path) || wu_root_like(path)) return 1;
        if (e->isdir) {
            if (wu_rmdir_one(path)) {
                fprintf(stderr, "find: cannot delete '%s': %s\n", path, strerror(errno));
                w->rc = 1;
                return 0;
            }
        } else if (wu_unlink_one(path)) {
            fprintf(stderr, "find: cannot delete '%s': %s\n", path, strerror(errno));
            w->rc = 1;
            return 0;
        }
        return 1;
    case FN_NOT:
        return !find_eval(n->l, w, path, e);
    case FN_AND:
        return find_eval(n->l, w, path, e) && find_eval(n->r, w, path, e);
    case FN_OR:
        return find_eval(n->l, w, path, e) || find_eval(n->r, w, path, e);
    case FN_TRUE:
        return 1;
    }
    return 0;
}


static int find_has_delete(const FNode *n) {
    if (!n) return 0;
    if (n->kind == FN_DELETE) return 1;
    return find_has_delete(n->l) || find_has_delete(n->r);
}


/* an action anywhere (-print or -delete) suppresses GNU's implicit -print wrap */
static int find_has_action(const FNode *n) {
    if (!n) return 0;
    if (n->kind == FN_PRINT || n->kind == FN_DELETE) return 1;
    return find_has_action(n->l) || find_has_action(n->r);
}


/* stat every -newer reference once, into its own node (each -newer keeps its own mtime) */
static int find_fill_newer(FNode *n) {
    if (!n) return 0;
    if (n->kind == FN_NEWER) {
        WuEnt ref;
        if (wu_stat_ent(n->newer, n->newer, &ref)) {
            fprintf(stderr, "find: \xE2\x80\x98%s\xE2\x80\x99: No such file or directory\n", n->newer);
            return 1;
        }
        n->newer_mtime = ref.mtime;
        return 0;
    }
    return find_fill_newer(n->l) || find_fill_newer(n->r);
}


static void find_children(FindWalk *w, const char *path, int depth);


static void find_walk(FindWalk *w, const char *path, const WuEnt *ent, int depth) {
    int descend = ent->isdir && (w->maxdepth < 0 || depth < w->maxdepth);
    if (w->depthfirst) {
        /* -delete implies -depth: children go first so a directory can be removed */
        if (descend) find_children(w, path, depth);
        find_eval(w->root, w, path, ent);
    } else {
        find_eval(w->root, w, path, ent);
        if (descend) find_children(w, path, depth);
    }
}


static void find_children(FindWalk *w, const char *path, int depth) {
    int count = 0;
    WuEnt *e = wu_list_dir(path, &count);
    if (!e) return; /* an unreadable directory is skipped, like GNU's permission path */
    for (int k = 0; k < count; k++) {
        char *full = wu_path_join(path, e[k].name);
        find_walk(w, full, &e[k], depth + 1);
        free(full);
    }
    wu_free_ents(e, count);
}


int wu_find(int argc, char **argv) {
    char **paths = (char **)calloc((size_t)(argc > 1 ? argc : 2), sizeof(char *));
    if (!paths) wu_die();
    FParse fp = { argv, argc, 1, 0, -1 };
    int npaths = 0;
    while (fp.i < fp.argc) {
        const char *a = argv[fp.i];
        if ((a[0] == '-' && a[1]) || !strcmp(a, "(") || !strcmp(a, ")") || !strcmp(a, "!")) break;
        paths[npaths++] = (char *)a;
        fp.i++;
    }
    if (npaths == 0) paths[npaths++] = (char *)".";
    FNode *root = fp_term_start(&fp) ? find_parse_or(&fp) : fnode_new(FN_TRUE);
    if (fp.err) {
        fnode_free(root);
        free(paths);
        return 1;
    }
    if (fp.i < fp.argc) { /* only a stray ')' can stop the parse */
        fputs("find: you have too many ')'\n", stderr);
        fnode_free(root);
        free(paths);
        return 1;
    }
    if (find_fill_newer(root)) {
        fnode_free(root);
        free(paths);
        return 1;
    }
    if (!find_has_action(root)) {
        /* GNU: with no action in the expression, the whole tree is wrapped in -print */
        FNode *andn = fnode_new(FN_AND);
        andn->l = root;
        andn->r = fnode_new(FN_PRINT);
        root = andn;
    }
    FindWalk w = { root, fp.maxdepth, find_has_delete(root) ? 1 : 0, 0,
                   (long long)time(NULL) };
    int rc = 0;
    for (int k = 0; k < npaths; k++) {
        const char *base = paths[k]; /* -name tests the basename, even for the start point */
        for (const char *q = paths[k]; *q; q++)
            if (*q == '/' || *q == '\\') base = q + 1;
        WuEnt e;
        if (wu_stat_ent(paths[k], base, &e)) {
            fprintf(stderr, "find: \xE2\x80\x98%s\xE2\x80\x99: No such file or directory\n", paths[k]);
            rc = 1;
            continue;
        }
        find_walk(&w, paths[k], &e, 0);
    }
    fnode_free(root);
    free(paths);
    return rc | w.rc;
}

