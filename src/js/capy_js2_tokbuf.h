/*
 * CapyJS 2.0: Pre-tokenized token buffer with O(1) balanced delimiter jumps.
 * Eliminates char-by-char re-lexing inside loops and repeated function calls.
 * Pure freestanding C11 (uses vm->hooks.alloc/free, zero libc malloc).
 */
#ifndef CAPY_JS2_TOKBUF_H
#define CAPY_JS2_TOKBUF_H

#include "capy_js2_eval_internal.h"

struct j2_tokbuf {
  struct j2_tok *toks;
  uint32_t *match; /* matching closing index for '(' / '{' / '[', or UINT32_MAX */
  size_t count;
  size_t cap;
};

struct j2_tokbuf *j2_tokbuf_build(struct j2_vm *vm, const char *src, size_t len);
void j2_tokbuf_free(struct j2_vm *vm, struct j2_tokbuf *tb);
void j2_fn_init_lx(const struct j2_fn *f, struct j2_lx *lx);
int j2_lx_slice_block(struct j2_lx *lx, struct j2_fn *f);
int j2_lx_slice_arrow_expr(struct j2_lx *lx, struct j2_fn *f);

#endif /* CAPY_JS2_TOKBUF_H */
