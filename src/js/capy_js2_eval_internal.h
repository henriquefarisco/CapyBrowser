/*
 * CapyJS 2.0: internal lexer & evaluator header shared across
 * capy_js2_lexer.c, capy_js2_eval.c and capy_js2_stmt.c.
 */
#ifndef CAPY_JS2_EVAL_INTERNAL_H
#define CAPY_JS2_EVAL_INTERNAL_H

#include "capy_js2.h"

enum j2_tk {
  TK_EOF = 0, TK_ID, TK_NUM, TK_STR, TK_RE, TK_TMPL,
  TK_LP, TK_RP, TK_LB, TK_RB, TK_LK, TK_RK,
  TK_SEMI, TK_COMMA, TK_DOT, TK_Q, TK_COLON, TK_ARROW, TK_ELLIP, TK_OPTCH,
  TK_EQ, TK_PEQ, TK_MEQ, TK_SEQ, TK_DEQ, TK_CEQ, TK_AND_EQ, TK_OR_EQ, TK_NULL_EQ,
  TK_PP, TK_MM, TK_EE, TK_EEE, TK_NE, TK_NEE,
  TK_LT, TK_LE, TK_GT, TK_GE,
  TK_PLUS, TK_MINUS, TK_STAR, TK_POW, TK_SLASH, TK_MOD,
  TK_BANG, TK_TILDE, TK_AMP, TK_PIPE, TK_CARET, TK_SHL, TK_SHR, TK_USHR,
  TK_AND, TK_OR, TK_NULLISH
};

struct j2_tok {
  enum j2_tk k;
  const char *p;
  size_t len;
  const char *flags;
  size_t flen;
  double num;
  int can_regex;
};

struct j2_tokbuf;

struct j2_lx {
  const char *s;
  size_t len;
  size_t pos;
  int allow_re;
  struct j2_tok cur;
  const struct j2_tokbuf *tb;
  size_t tpos;
  size_t tend;
};

/* capy_js2_lexer.c */
int j2_lx_id0(char c);
int j2_lx_id(char c);
void j2_lx_next(struct j2_lx *lx);
int j2_tk_kw(const struct j2_tok *t, const char *kw);
struct j2_str *j2_unescape_str(struct j2_vm *vm, const char *s, size_t len);
void j2_lx_skip_balanced(struct j2_lx *lx, enum j2_tk open, enum j2_tk close);
void j2_lx_skip_stmt(struct j2_lx *lx);
void j2_lx_skip_expr(struct j2_lx *lx, int min_prec);

/* capy_js2_eval.c */
int j2_charge(struct j2_vm *vm);
struct j2_val j2_ev_expr(struct j2_vm *vm, struct j2_lx *lx, int min_prec);

/* capy_js2_stmt.c */
void j2_ev_block(struct j2_vm *vm, struct j2_lx *lx, int new_scope);
void j2_ev_stmt(struct j2_vm *vm, struct j2_lx *lx);

#endif /* CAPY_JS2_EVAL_INTERNAL_H */
