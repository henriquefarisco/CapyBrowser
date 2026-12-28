/*
 * CapyJS 2.0: Pre-tokenized token buffer with O(1) balanced delimiter jumps.
 * Eliminates char-by-char re-lexing inside loops and repeated function calls.
 * Pure freestanding C11 (uses vm->hooks.alloc/free, zero libc malloc).
 */
#include "capy_js2_tokbuf.h"

#include <string.h>

#define J2_TB_MAX_TOKENS 262144u
#define J2_TB_STACK_MAX  512u

struct j2_tokbuf *j2_tokbuf_build(struct j2_vm *vm, const char *src, size_t len) {
  struct j2_tokbuf *tb;
  struct j2_lx lx;
  size_t cap, count = 0u;
  uint32_t stack[J2_TB_STACK_MAX];
  enum j2_tk skind[J2_TB_STACK_MAX];
  size_t sp = 0u;

  if (!vm || !src || len == 0u) return NULL;
  cap = len / 3u + 16u;
  if (cap < 32u) cap = 32u;
  if (cap > J2_TB_MAX_TOKENS) cap = J2_TB_MAX_TOKENS;

  tb = (struct j2_tokbuf *)j2_raw_alloc(vm, sizeof(*tb));
  if (!tb) return NULL;
  memset(tb, 0, sizeof(*tb));
  tb->toks = (struct j2_tok *)j2_raw_alloc(vm, cap * sizeof(*tb->toks));
  tb->match = (uint32_t *)j2_raw_alloc(vm, cap * sizeof(*tb->match));
  if (!tb->toks || !tb->match) {
    if (tb->toks) j2_raw_free(vm, tb->toks, cap * sizeof(*tb->toks));
    if (tb->match) j2_raw_free(vm, tb->match, cap * sizeof(*tb->match));
    j2_raw_free(vm, tb, sizeof(*tb));
    return NULL;
  }
  tb->cap = cap;

  memset(&lx, 0, sizeof(lx));
  lx.s = src;
  lx.len = len;
  lx.allow_re = 1;
  for (;;) {
    j2_lx_next(&lx);
    if (lx.cur.k == TK_EOF) break;
    if (count >= tb->cap) {
      size_t ncap = tb->cap * 2u;
      struct j2_tok *nt;
      uint32_t *nm;
      if (ncap > J2_TB_MAX_TOKENS) {
        /* Exceeded token cap — fall back cleanly to raw lexer. */
        j2_tokbuf_free(vm, tb);
        return NULL;
      }
      nt = (struct j2_tok *)j2_raw_alloc(vm, ncap * sizeof(*nt));
      nm = (uint32_t *)j2_raw_alloc(vm, ncap * sizeof(*nm));
      if (!nt || !nm) {
        if (nt) j2_raw_free(vm, nt, ncap * sizeof(*nt));
        if (nm) j2_raw_free(vm, nm, ncap * sizeof(*nm));
        j2_tokbuf_free(vm, tb);
        return NULL;
      }
      memcpy(nt, tb->toks, count * sizeof(*nt));
      memcpy(nm, tb->match, count * sizeof(*nm));
      j2_raw_free(vm, tb->toks, tb->cap * sizeof(*tb->toks));
      j2_raw_free(vm, tb->match, tb->cap * sizeof(*tb->match));
      tb->toks = nt;
      tb->match = nm;
      tb->cap = ncap;
    }
    tb->toks[count] = lx.cur;
    tb->match[count] = UINT32_MAX;
    if (lx.cur.k == TK_LP || lx.cur.k == TK_LB || lx.cur.k == TK_LK) {
      if (sp < J2_TB_STACK_MAX) {
        stack[sp] = (uint32_t)count;
        skind[sp] = lx.cur.k;
        sp++;
      }
    } else if (lx.cur.k == TK_RP || lx.cur.k == TK_RB || lx.cur.k == TK_RK) {
      enum j2_tk want = (lx.cur.k == TK_RP) ? TK_LP
                                            : ((lx.cur.k == TK_RB) ? TK_LB : TK_LK);
      if (sp > 0u && skind[sp - 1u] == want) {
        uint32_t open_i = stack[--sp];
        tb->match[open_i] = (uint32_t)count;
      }
    }
    count++;
  }
  tb->count = count;
  return tb;
}

void j2_tokbuf_free(struct j2_vm *vm, struct j2_tokbuf *tb) {
  if (!vm || !tb) return;
  if (tb->toks) j2_raw_free(vm, tb->toks, tb->cap * sizeof(*tb->toks));
  if (tb->match) j2_raw_free(vm, tb->match, tb->cap * sizeof(*tb->match));
  j2_raw_free(vm, tb, sizeof(*tb));
}

void j2_fn_init_lx(const struct j2_fn *f, struct j2_lx *lx) {
  memset(lx, 0, sizeof(*lx));
  lx->s = f->body_src;
  lx->len = f->body_len;
  lx->allow_re = 1;
  if (f->body_tb) {
    lx->tb = f->body_tb;
    lx->tpos = f->body_tpos;
    lx->tend = f->body_tend;
  }
  j2_lx_next(lx);
}

int j2_lx_slice_block(struct j2_lx *lx, struct j2_fn *f) {
  if (!lx || !f || lx->cur.k != TK_LB) return 0;
  if (lx->tb && lx->tpos > 0u) {
    size_t open_tpos = lx->tpos;
    uint32_t m = lx->tb->match[open_tpos - 1u];
    if (m != UINT32_MAX && (size_t)m < lx->tend) {
      size_t close_tpos = (size_t)m;
      f->body_tb = lx->tb;
      f->body_tpos = open_tpos;
      f->body_tend = close_tpos;
      f->body_src = lx->tb->toks[open_tpos - 1u].p + 1;
      f->body_len = (size_t)(lx->tb->toks[close_tpos].p - f->body_src);
      f->is_expr_body = 0;
      lx->tpos = close_tpos + 1u;
      j2_lx_next(lx);
      return 1;
    }
  }
  {
    int d = 1;
    size_t bs = lx->pos, be;
    j2_lx_next(lx);
    while (lx->cur.k != TK_EOF && d > 0) {
      if (lx->cur.k == TK_LB) d++;
      else if (lx->cur.k == TK_RB) d--;
      if (d > 0) j2_lx_next(lx);
    }
    be = (lx->cur.k != TK_EOF) ? (size_t)(lx->cur.p - lx->s) : lx->len;
    if (lx->cur.k == TK_RB) j2_lx_next(lx);
    f->body_src = lx->s + bs;
    f->body_len = (be >= bs) ? (be - bs) : 0u;
    f->is_expr_body = 0;
    return 1;
  }
}

int j2_lx_slice_arrow_expr(struct j2_lx *lx, struct j2_fn *f) {
  int pd = 0, bd = 0, kd = 0;
  if (!lx || !f) return 0;
  if (lx->tb && lx->tpos > 0u && lx->cur.k != TK_EOF) {
    size_t start_tpos = lx->tpos - 1u, end_tpos;
    while (lx->cur.k != TK_EOF) {
      if (lx->cur.k == TK_LP) pd++;
      else if (lx->cur.k == TK_RP) { if (pd == 0) break; pd--; }
      else if (lx->cur.k == TK_LB) bd++;
      else if (lx->cur.k == TK_RB) { if (bd == 0) break; bd--; }
      else if (lx->cur.k == TK_LK) kd++;
      else if (lx->cur.k == TK_RK) { if (kd == 0) break; kd--; }
      else if (pd == 0 && bd == 0 && kd == 0 &&
               (lx->cur.k == TK_COMMA || lx->cur.k == TK_SEMI)) break;
      j2_lx_next(lx);
    }
    end_tpos = (lx->cur.k == TK_EOF) ? lx->tend : (lx->tpos - 1u);
    f->body_tb = lx->tb;
    f->body_tpos = start_tpos;
    f->body_tend = end_tpos;
    f->body_src = lx->tb->toks[start_tpos].p;
    f->body_len = (end_tpos > start_tpos) ? (size_t)(end_tpos - start_tpos) : 0u;
    f->is_expr_body = 1;
    return 1;
  }
  {
    size_t bs = (size_t)(lx->cur.p - lx->s), be;
    if ((lx->cur.k == TK_STR || lx->cur.k == TK_TMPL || lx->cur.k == TK_RE) &&
        bs > 0u)
      bs--;
    while (lx->cur.k != TK_EOF) {
      if (lx->cur.k == TK_LP) pd++;
      else if (lx->cur.k == TK_RP) { if (pd == 0) break; pd--; }
      else if (lx->cur.k == TK_LB) bd++;
      else if (lx->cur.k == TK_RB) { if (bd == 0) break; bd--; }
      else if (lx->cur.k == TK_LK) kd++;
      else if (lx->cur.k == TK_RK) { if (kd == 0) break; kd--; }
      else if (pd == 0 && bd == 0 && kd == 0 &&
               (lx->cur.k == TK_COMMA || lx->cur.k == TK_SEMI)) break;
      j2_lx_next(lx);
    }
    be = (lx->cur.k != TK_EOF) ? (size_t)(lx->cur.p - lx->s) : lx->len;
    f->body_src = lx->s + bs;
    f->body_len = (be >= bs) ? (be - bs) : 0u;
    f->is_expr_body = 1;
    return 1;
  }
}
