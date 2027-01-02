/* wish_parse.c — the parser: a token chain becomes segments of pipelines of commands.
 *   line    := segment (( && | || | ; | & ) segment)*
 *   segment := [!] command ( | command )*
 *   command := (word | redirect)*     (an all-redirect command is legal: `> f` alone)
 * A leading ! negates the pipeline status; a leading [[ marks the command for the [[ evaluator
 * (its words stay unexpanded); << / <<- introduce heredocs (the bodies arrive separately).
 * Pure C, no platform code. */
#include "wish.h"

static int is_redirect(int kind) {
    return kind == TK_IN || kind == TK_OUT || kind == TK_APPEND || kind == TK_OUT2 || kind == TK_APPEND2 || kind == TK_ALL;
}

static int redirect_kind(int tk) {
    switch (tk) {
        case TK_IN: return R_IN;
        case TK_OUT: return R_OUT;
        case TK_APPEND: return R_APPEND;
        case TK_OUT2: return R_OUT2;
        case TK_APPEND2: return R_APPEND2;
        case TK_ALL: return R_ALL;
    }
    return R_OUT;
}

static void parse_fail(const char *what) { fprintf(stderr, "wish: %s\n", what); }

static Cmd *cmd_free_one(Cmd *c) {
    if (!c) return NULL;
    word_free(c->argv);
    free(c->group);
    Redirect *r = c->redirs;
    while (r) { Redirect *n = r->next; free(r->file); free(r->hd_body); free(r); r = n; }
    Cmd *n = c->pipe_next;
    free(c);
    return n;
}

void seg_free(Seg *s) {
    while (s) {
        Seg *n = s->next;
        for (Cmd *c = s->cmds; c;) c = cmd_free_one(c);
        free(s);
        s = n;
    }
}

static void parse_argv_add(Cmd *c, Word *w) {
    if (!c->argv) { c->argv = w; }
    else { Word *q = c->argv; while (q->next) q = q->next; q->next = w; }
}

/* Parses one command: words and redirections until a control token. Returns 0 on success.
 * A [[ command keeps going across && and || (they become literal words for the evaluator)
 * until the closing ]] — after it the normal connector rules apply again. A standalone {
 * at a command position opens a brace group: the body is the raw source between the braces
 * and runs through the compound layer; a brace anywhere else is a plain word (echo }). */
static int parse_command(Tok **tp, Cmd *c) {
    Tok *t = *tp;
    int dbl_open = 0;
    if (t->kind == TK_WORD && t->word && t->word->head && !strcmp(t->word->head->text, "[[")) dbl_open = 1;
    while (t->kind != TK_EOF) {
        if (t->kind == TK_LBRACE && !c->argv && !c->group) {
            /* { body; } — collect to the matching }, keeping the raw source text */
            if (!t->spos || !*t->spos) { parse_fail("bad { token"); return 1; }
            const char *body_start = t->spos + 1;
            int depth = 1;
            Tok *w = t->next;
            Tok *close = NULL;
            while (w && w->kind != TK_EOF) {
                if (w->kind == TK_LBRACE) depth++;
                else if (w->kind == TK_RBRACE) { depth--; if (!depth) { close = w; break; } }
                w = w->next;
            }
            if (!close || !close->spos || close->spos < body_start) {
                parse_fail("a { group needs a matching }"); return 1;
            }
            Buf gb; buf_init(&gb);
            buf_putn(&gb, body_start, (size_t)(close->spos - body_start));
            c->group = buf_take(&gb);
            t = close->next;
            continue; /* trailing redirections (} > f) still attach below */
        }
        if (t->kind == TK_LBRACE || t->kind == TK_RBRACE) {
            /* not at a command position (or a stray }): a plain word, bash's echo } */
            Word *w = word_new();
            word_add(w, t->kind == TK_LBRACE ? "{" : "}", P_LITERAL);
            parse_argv_add(c, w);
            t = t->next;
            continue;
        }
        if (t->kind == TK_WORD) {
            int closes_dbl = 0;
            if (c->dbl && dbl_open && t->word && t->word->head && !strcmp(t->word->head->text, "]]")) closes_dbl = 1;
            if (!c->argv) {
                if (t->word && t->word->head && !strcmp(t->word->head->text, "[[")) { c->dbl = 1; dbl_open = 1; }
                c->argv = t->word;
            }
            else {
                Word *w = c->argv;
                while (w->next) w = w->next;
                w->next = t->word;
            }
            t->word = NULL;
            t = t->next;
            if (closes_dbl) dbl_open = 0;
            continue;
        }
        if (c->dbl && dbl_open && (t->kind == TK_AND || t->kind == TK_OR)) {
            /* && / || inside [[ ]] are the evaluator's operators, not connectors */
            Word *w = word_new();
            word_add(w, t->kind == TK_AND ? "&&" : "||", P_LITERAL);
            if (!c->argv) { c->argv = w; }
            else {
                Word *q = c->argv;
                while (q->next) q = q->next;
                q->next = w;
            }
            t = t->next;
            continue;
        }
        if (t->kind == TK_HEREDOC || t->kind == TK_HEREDOC_DASH) {
            int hd_dash = (t->kind == TK_HEREDOC_DASH); /* read before t advances */
            t = t->next;
            if (t->kind != TK_WORD) { parse_fail("a heredoc needs a delimiter"); return 1; }
            Redirect *r = (Redirect *)calloc(1, sizeof(Redirect));
            if (!r) { fputs("wish: out of memory\n", stderr); exit(2); }
            r->kind = R_HEREDOC;
            r->hd_dash = hd_dash;
            r->hd_expand = !t->word->quoted;
            r->file = expand_word(t->word);
            word_free(t->word); /* the delimiter word itself is consumed */
            t->word = NULL;
            if (!c->redirs) { c->redirs = r; }
            else { Redirect *q = c->redirs; while (q->next) q = q->next; q->next = r; }
            t = t->next;
            continue;
        }
        if (is_redirect(t->kind)) {
            int k = redirect_kind(t->kind);
            t = t->next;
            if (t->kind != TK_WORD) { parse_fail("a redirection needs a file name"); return 1; }
            Redirect *r = (Redirect *)calloc(1, sizeof(Redirect));
            if (!r) { fputs("wish: out of memory\n", stderr); exit(2); }
            r->kind = k;
            r->file = expand_word(t->word); /* redirection targets expand now; globs use the first match */
            word_free(t->word); /* the target word itself is consumed */
            t->word = NULL;
            if (!c->redirs) { c->redirs = r; }
            else { Redirect *q = c->redirs; while (q->next) q = q->next; q->next = r; }
            t = t->next;
            continue;
        }
        if (t->kind == TK_DUP21) {
            Redirect *r = (Redirect *)calloc(1, sizeof(Redirect));
            if (!r) { fputs("wish: out of memory\n", stderr); exit(2); }
            r->kind = R_DUP21;
            r->file = NULL;
            if (!c->redirs) { c->redirs = r; }
            else { Redirect *q = c->redirs; while (q->next) q = q->next; q->next = r; }
            t = t->next;
            continue;
        }
        break; /* a control token: the command is done */
    }
    *tp = t;
    return 0;
}

/* Parses one pipeline segment. Returns NULL when the segment is empty (only possible at EOF). */
static Seg *parse_segment(Tok **tp) {
    Tok *t = *tp;
    if (t->kind == TK_EOF) return NULL;
    Seg *s = (Seg *)calloc(1, sizeof(Seg));
    if (!s) { fputs("wish: out of memory\n", stderr); exit(2); }

    /* a leading ! negates the whole pipeline */
    if (t->kind == TK_WORD && t->word && t->word->head && !strcmp(t->word->head->text, "!")) {
        s->negate = 1;
        word_free(t->word);
        t->word = NULL;
        t = t->next;
    }

    Cmd **tail = &s->cmds;
    for (;;) {
        Cmd *c = (Cmd *)calloc(1, sizeof(Cmd));
        if (!c) { fputs("wish: out of memory\n", stderr); exit(2); }
        if (parse_command(&t, c)) { free(c); seg_free(s); return NULL; }
        if (!c->argv && !c->redirs && !c->group) {
            free(c);
            if (t->kind == TK_PIPE) { parse_fail("unexpected |"); seg_free(s); return NULL; }
            continue; /* tolerate stray separators by skipping empty commands */
        }
        *tail = c;
        tail = &c->pipe_next;

        if (t->kind == TK_PIPE) {
            t = t->next;
            continue;
        }
        break;
    }
    /* segment connector */
    if (t->kind == TK_AND) { s->conn = C_AND; t = t->next; }
    else if (t->kind == TK_OR) { s->conn = C_OR; t = t->next; }
    else if (t->kind == TK_SEMI) { s->conn = C_SEQ; t = t->next; }
    else if (t->kind == TK_BG) { s->bg = 1; s->conn = C_SEQ; t = t->next; }
    else if (t->kind == TK_EOF) { s->conn = C_SEQ; }
    else { parse_fail("unexpected token"); seg_free(s); return NULL; }
    *tp = t;
    return s;
}

Seg *parse_line(Tok *t) {
    if (!t || t->kind == TK_EOF) return NULL;
    Seg *head = NULL, **tail = &head;
    while (t->kind != TK_EOF) {
        Seg *s = parse_segment(&t);
        if (!s) { seg_free(head); return NULL; }
        *tail = s;
        tail = &s->next;
    }
    return head;
}
