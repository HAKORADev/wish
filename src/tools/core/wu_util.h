/* wu_util.h — the seam between the per-tool files: the types and prototypes that more
 * than one applet file needs. The definitions live in core/wu_util.c. */
#ifndef WU_UTIL_H
#define WU_UTIL_H

#include "wu.h"

typedef struct StrBuf { char *s; size_t n, cap; } StrBuf;


/* ------------------------------------------------- shared line collection --- */

typedef struct LineBuf { char **v; int n, cap; } LineBuf;


#define W4_PATH_MAX 4096

/* ---- the shared helpers (all defined in core/wu_util.c) ---- */

char *w2_strdup(const char *s);
int w2_is_sep(char c);
int w2_foldcmp(const char *a, const char *b);
void w2_human(long long b, char *out, size_t n);
void sb_putn(StrBuf *b, const char *s, size_t n);
FILE *w2_open_write(const char *path, int append);
void lb_init(LineBuf *b);
void lb_push(LineBuf *b, char *line);
void lb_free(LineBuf *b);
int read_streams(int argc, char **argv, const char *prog, LineBuf *b, int *final_nl);
char *w3_strdup(const char *s);
int w3_read_streams(int argc, char **argv, const char *prog, LineBuf *b);
char *w4_strdup(const char *s);
char *w4_slurp(FILE *f, size_t *len);
char *w4_cwd(void);
int w4_win_exists(const char *abs, int upto_all);
int w4_canon_posix(const char *in, char *out, size_t outn);
int count_opt(int argc, char **argv, const char *prog, long *n, long *bytes, int *quiet, int *verbose, int *ops, int *nops);
void wc_utf8_step(unsigned char c, int *partial, int *want, long long *chars);
int rx_word(unsigned char c);
char *wu_strdup_n(const char *s, size_t n);
int copy_tree(const char *src, const char *dst);
int rm_tree_quiet(const char *path);
int copy_dir_into(const char *src, const char *dst);
int move_operand(const char *src, const char *dst);
int copymove(int argc, char **argv, const char *prog, int recursive);

#endif /* WU_UTIL_H */
