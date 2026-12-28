/*
 * CapyJS 2.0 (Wave 8/9b/10): Bytecode compiler core, constants, expressions,
 * regex literals, optional chaining (?.), member &&=/||=/??=, default/rest
 * params, `new`, compound member assignment, `delete`, functions/arrows.
 */
#include "capy_js2_bc.h"
#include "capy_js2_tokbuf.h"

#include <string.h>

int bc_fail(struct bc_comp *c) { c->failed = 1; return 0; }

static int bc_grow_code(struct bc_comp *c) {
  struct j2_bc *bc = c->bc;
  uint32_t ncap = bc->code_cap ? bc->code_cap * 2u : 64u;
  struct j2_bc_ins *nc;
  if (ncap > BC_MAX_CODE) return bc_fail(c);
  nc = (struct j2_bc_ins *)j2_raw_alloc(c->vm, (size_t)ncap * sizeof(*nc));
  if (!nc) return bc_fail(c);
  if (bc->code) {
    memcpy(nc, bc->code, (size_t)bc->code_len * sizeof(*nc));
    j2_raw_free(c->vm, bc->code, (size_t)bc->code_cap * sizeof(*nc));
  }
  bc->code = nc; bc->code_cap = ncap;
  return 1;
}

uint32_t bc_emit(struct bc_comp *c, uint8_t op, uint8_t aux, uint16_t a, uint32_t b) {
  uint32_t pc;
  if (c->failed) return 0u;
  if (c->bc->code_len >= c->bc->code_cap && !bc_grow_code(c)) return 0u;
  pc = c->bc->code_len++;
  c->bc->code[pc].op = op; c->bc->code[pc].aux = aux;
  c->bc->code[pc].a = a;   c->bc->code[pc].b = b;
  return pc;
}

void bc_patch(struct bc_comp *c, uint32_t pc, uint32_t target) {
  if (!c->failed && pc < c->bc->code_len) {
    c->bc->code[pc].b = target;
    if (target > c->max_jmp_target) c->max_jmp_target = target;
  }
}

void bc_stk(struct bc_comp *c, int delta) {
  int ns = (int)c->cur_stack + delta;
  if (ns < 0) ns = 0;
  c->cur_stack = (uint32_t)ns;
  if (c->cur_stack > c->max_stack) c->max_stack = c->cur_stack;
  if (c->max_stack > 1024u) bc_fail(c);
}

uint32_t bc_add_num(struct bc_comp *c, double v) {
  struct j2_bc *bc = c->bc;
  uint32_t i;
  for (i = 0u; i < bc->num_len; ++i)
    if (bc->nums[i] == v) return i;
  if (bc->num_len >= bc->num_cap) {
    uint32_t ncap = bc->num_cap ? bc->num_cap * 2u : 16u;
    double *nn;
    if (ncap > BC_MAX_CONST) { bc_fail(c); return 0u; }
    nn = (double *)j2_raw_alloc(c->vm, (size_t)ncap * sizeof(*nn));
    if (!nn) { bc_fail(c); return 0u; }
    if (bc->nums) {
      memcpy(nn, bc->nums, (size_t)bc->num_len * sizeof(*nn));
      j2_raw_free(c->vm, bc->nums, (size_t)bc->num_cap * sizeof(*nn));
    }
    bc->nums = nn; bc->num_cap = ncap;
  }
  bc->nums[bc->num_len] = v;
  return bc->num_len++;
}

uint32_t bc_add_str(struct bc_comp *c, const char *s, size_t len) {
  struct j2_bc *bc = c->bc;
  uint32_t i;
  if (len > BC_MAX_STRBUF) { bc_fail(c); return 0u; }
  for (i = 0u; i < bc->str_len; ++i) {
    if (bc->strs[i].len == len &&
        (len == 0u || memcmp(bc->str_buf + bc->strs[i].off, s, len) == 0))
      return i;
  }
  if (bc->str_len >= bc->str_cap) {
    uint32_t ncap = bc->str_cap ? bc->str_cap * 2u : 16u;
    struct j2_bc_str *ns;
    if (ncap > BC_MAX_CONST) { bc_fail(c); return 0u; }
    ns = (struct j2_bc_str *)j2_raw_alloc(c->vm, (size_t)ncap * sizeof(*ns));
    if (!ns) { bc_fail(c); return 0u; }
    if (bc->strs) {
      memcpy(ns, bc->strs, (size_t)bc->str_len * sizeof(*ns));
      j2_raw_free(c->vm, bc->strs, (size_t)bc->str_cap * sizeof(*ns));
    }
    bc->strs = ns; bc->str_cap = ncap;
  }
  if (bc->sbuf_len + len + 1u > bc->sbuf_cap) {
    uint32_t ncap = bc->sbuf_cap ? bc->sbuf_cap * 2u : 128u;
    char *nb;
    while (ncap < bc->sbuf_len + len + 1u) {
      if (ncap >= BC_MAX_STRBUF) { bc_fail(c); return 0u; }
      ncap *= 2u;
    }
    if (ncap > BC_MAX_STRBUF) ncap = BC_MAX_STRBUF;
    if (bc->sbuf_len + len + 1u > ncap) { bc_fail(c); return 0u; }
    nb = (char *)j2_raw_alloc(c->vm, ncap);
    if (!nb) { bc_fail(c); return 0u; }
    if (bc->str_buf) {
      memcpy(nb, bc->str_buf, bc->sbuf_len);
      j2_raw_free(c->vm, bc->str_buf, bc->sbuf_cap);
    }
    bc->str_buf = nb; bc->sbuf_cap = ncap;
  }
  i = bc->str_len++;
  bc->strs[i].off = bc->sbuf_len;
  bc->strs[i].len = (uint32_t)len;
  if (len > 0u) memcpy(bc->str_buf + bc->sbuf_len, s, len);
  bc->str_buf[bc->sbuf_len + len] = '\0';
  bc->sbuf_len += (uint32_t)len + 1u;
  return i;
}

uint32_t bc_add_unesc(struct bc_comp *c, const char *s, size_t len) {
  char sbuf[512];
  char *buf = sbuf;
  size_t i = 0u, o = 0u;
  uint32_t idx;
  if (len >= BC_MAX_STRBUF) { bc_fail(c); return 0u; }
  if (len >= sizeof(sbuf)) {
    buf = (char *)j2_raw_alloc(c->vm, len + 1u);
    if (!buf) { bc_fail(c); return 0u; }
  }
  while (i < len) {
    char ch = s[i++];
    if (ch == '\\' && i < len) {
      char e = s[i++];
      if (e == 'n') ch = '\n';
      else if (e == 'r') ch = '\r';
      else if (e == 't') ch = '\t';
      else if (e == '0') ch = '\0';
      else ch = e;
    }
    buf[o++] = ch;
  }
  idx = bc_add_str(c, o ? buf : "", o);
  if (buf != sbuf) j2_raw_free(c->vm, buf, len + 1u);
  return idx;
}

uint32_t bc_add_try(struct bc_comp *c, struct j2_bc_try tr) {
  struct j2_bc *bc = c->bc;
  if (bc->try_len >= bc->try_cap) {
    uint32_t ncap = bc->try_cap ? bc->try_cap * 2u : 4u;
    struct j2_bc_try *nt;
    if (ncap > 64u) { bc_fail(c); return 0u; }
    nt = (struct j2_bc_try *)j2_raw_alloc(c->vm, (size_t)ncap * sizeof(*nt));
    if (!nt) { bc_fail(c); return 0u; }
    if (bc->tries) {
      memcpy(nt, bc->tries, (size_t)bc->try_len * sizeof(*nt));
      j2_raw_free(c->vm, bc->tries, (size_t)bc->try_cap * sizeof(*nt));
    }
    bc->tries = nt; bc->try_cap = ncap;
  }
  bc->tries[bc->try_len] = tr;
  return bc->try_len++;
}

uint32_t bc_add_fn(struct bc_comp *c, const struct j2_bc_fn_tmpl *ft) {
  struct j2_bc *bc = c->bc;
  if (bc->fn_len >= BC_MAX_FNS) { bc_fail(c); return 0u; }
  if (bc->fn_len >= bc->fn_cap) {
    uint32_t ncap = bc->fn_cap ? bc->fn_cap * 2u : 8u;
    struct j2_bc_fn_tmpl *nf;
    if (ncap > BC_MAX_FNS) ncap = BC_MAX_FNS;
    nf = (struct j2_bc_fn_tmpl *)j2_raw_alloc(c->vm, (size_t)ncap * sizeof(*nf));
    if (!nf) { bc_fail(c); return 0u; }
    if (bc->fns) {
      memcpy(nf, bc->fns, (size_t)bc->fn_len * sizeof(*nf));
      j2_raw_free(c->vm, bc->fns, (size_t)bc->fn_cap * sizeof(*nf));
    }
    bc->fns = nf; bc->fn_cap = ncap;
  }
  bc->fns[bc->fn_len] = *ft;
  return bc->fn_len++;
}

int bc_find_loc(const struct bc_comp *c, const char *s, size_t len) {
  int i;
  if (c->is_script || c->use_env) return -1;
  for (i = (int)c->loc_len - 1; i >= 0; --i)
    if (c->locs[i].len == len && memcmp(c->locs[i].name, s, len) == 0)
      return (int)c->locs[i].slot;
  return -1;
}

int bc_decl_loc(struct bc_comp *c, const char *s, size_t len,
                uint8_t is_const, int is_var) {
  int i;
  if (c->is_script || c->use_env) return -1;
  if (is_var) {
    for (i = (int)c->loc_len - 1; i >= 0; --i)
      if (c->locs[i].len == len && memcmp(c->locs[i].name, s, len) == 0)
        return (int)c->locs[i].slot;
  } else {
    for (i = (int)c->loc_len - 1; i >= 0 && c->locs[i].depth == c->scope_depth; --i)
      if (c->locs[i].len == len && memcmp(c->locs[i].name, s, len) == 0)
        return (int)c->locs[i].slot;
  }
  if (c->bc->nlocals >= BC_MAX_LOCALS || c->loc_len >= BC_MAX_LOCALS) {
    bc_fail(c); return -1;
  }
  {
    uint16_t slot = c->bc->nlocals++;
    c->locs[c->loc_len].name = s; c->locs[c->loc_len].len = (uint16_t)len;
    c->locs[c->loc_len].slot = slot; c->locs[c->loc_len].is_const = is_const;
    c->locs[c->loc_len].depth = c->scope_depth;
    c->loc_len++;
    if (c->bc->loc_const) c->bc->loc_const[slot] = is_const;
    return (int)slot;
  }
}

void bc_pop_scope(struct bc_comp *c, uint8_t target_depth) {
  while (c->loc_len > 0u && c->locs[c->loc_len - 1u].depth > target_depth) c->loc_len--;
  c->scope_depth = target_depth;
}

static int bc_is_reserved_bad(const struct j2_tok *t) {
  return j2_tk_kw(t, "function") || j2_tk_kw(t, "async") || j2_tk_kw(t, "await") ||
         j2_tk_kw(t, "class") || j2_tk_kw(t, "super") || j2_tk_kw(t, "new") ||
         j2_tk_kw(t, "delete") || j2_tk_kw(t, "eval") || j2_tk_kw(t, "arguments") ||
         j2_tk_kw(t, "import") || j2_tk_kw(t, "yield") || j2_tk_kw(t, "with");
}

static int bc_op_prec(const struct j2_tok *t) {
  switch (t->k) {
  case TK_POW: return 13;
  case TK_STAR: case TK_SLASH: case TK_MOD: return 12;
  case TK_PLUS: case TK_MINUS: return 11;
  case TK_SHL: case TK_SHR: case TK_USHR: return 10;
  case TK_LT: case TK_LE: case TK_GT: case TK_GE: return 9;
  case TK_EE: case TK_EEE: case TK_NE: case TK_NEE: return 8;
  case TK_AMP: return 7;
  case TK_CARET: return 6;
  case TK_PIPE: return 5;
  case TK_AND: return 4;
  case TK_OR: case TK_NULLISH: return 3;
  case TK_ID: return (j2_tk_kw(t, "instanceof") || j2_tk_kw(t, "in")) ? 9 : -1;
  default: return -1;
  }
}

static uint8_t bc_bin_op(const struct j2_tok *t) {
  switch (t->k) {
  case TK_PLUS: return OP_ADD; case TK_MINUS: return OP_SUB;
  case TK_STAR: return OP_MUL; case TK_SLASH: return OP_DIV;
  case TK_MOD: return OP_MOD; case TK_POW: return OP_POW;
  case TK_AMP: return OP_BAND; case TK_PIPE: return OP_BOR;
  case TK_CARET: return OP_BXOR; case TK_SHL: return OP_SHL;
  case TK_SHR: return OP_SHR; case TK_USHR: return OP_USHR;
  case TK_LT: return OP_LT; case TK_LE: return OP_LE;
  case TK_GT: return OP_GT; case TK_GE: return OP_GE;
  case TK_EE: return OP_EQ; case TK_NE: return OP_NE;
  case TK_EEE: return OP_EEE; case TK_NEE: return OP_NEE;
  case TK_ID:
    if (j2_tk_kw(t, "instanceof")) return OP_INSTANCEOF;
    if (j2_tk_kw(t, "in")) return OP_IN;
    return OP_NOP;
  default: return OP_NOP;
  }
}

static uint8_t bc_compound_op(enum j2_tk k) {
  if (k == TK_PEQ) return OP_ADD;
  if (k == TK_MEQ) return OP_SUB;
  if (k == TK_SEQ) return OP_MUL;
  if (k == TK_DEQ) return OP_DIV;
  if (k == TK_CEQ) return OP_MOD;
  return OP_NOP;
}

static uint8_t bc_sc_jop(enum j2_tk k) {
  return (k == TK_AND_EQ) ? OP_JMP_IF_FALSE_K
       : (k == TK_OR_EQ) ? OP_JMP_IF_TRUE_K : OP_JMP_IF_NN_K;
}

int bc_parse_fn_tmpl(struct bc_comp *c, int is_async, int is_decl, int is_method,
                     struct j2_bc_fn_tmpl *ft) {
  struct j2_lx *lx = c->lx;
  struct j2_fn tmp;
  memset(ft, 0, sizeof(*ft));
  memset(&tmp, 0, sizeof(tmp));
  ft->name_idx = UINT32_MAX; ft->rest_idx = -1;
  ft->is_async = (uint8_t)is_async;
  if (lx->cur.k == TK_STAR) return bc_fail(c);
  if (!is_method) {
    if (lx->cur.k == TK_ID) {
      ft->name_idx = bc_add_str(c, lx->cur.p, lx->cur.len);
      j2_lx_next(lx);
    } else if (is_decl) return bc_fail(c);
  }
  if (lx->cur.k != TK_LP) return bc_fail(c);
  j2_lx_next(lx);
  while (!c->failed && lx->cur.k != TK_RP && lx->cur.k != TK_EOF) {
    int is_rest = 0;
    if (ft->param_count >= BC_MAX_PARAMS) return bc_fail(c);
    if (lx->cur.k == TK_ELLIP) {
      ft->rest_idx = (int16_t)ft->param_count; is_rest = 1; j2_lx_next(lx);
    }
    if (lx->cur.k != TK_ID) return bc_fail(c);
    ft->param_idx[ft->param_count] = bc_add_str(c, lx->cur.p, lx->cur.len);
    j2_lx_next(lx);
    if (lx->cur.k == TK_EQ) {
      int pd = 0, bd = 0;
      const char *ds;
      if (is_rest) return bc_fail(c);
      j2_lx_next(lx);
      ds = (lx->cur.k == TK_STR || lx->cur.k == TK_TMPL || lx->cur.k == TK_RE)
               ? (lx->cur.p - 1) : lx->cur.p;
      while (lx->cur.k != TK_EOF) {
        if (lx->cur.k == TK_LP) pd++;
        else if (lx->cur.k == TK_RP) { if (pd == 0) break; pd--; }
        else if (lx->cur.k == TK_LB) bd++;
        else if (lx->cur.k == TK_RB && bd > 0) bd--;
        else if (lx->cur.k == TK_COMMA && pd == 0 && bd == 0) break;
        j2_lx_next(lx);
      }
      ft->def_src[ft->param_count] = ds;
      ft->def_len[ft->param_count] = (size_t)(lx->cur.p - ds);
    }
    ft->param_count++;
    if (lx->cur.k == TK_COMMA) {
      if (is_rest) return bc_fail(c);
      j2_lx_next(lx);
    } else break;
  }
  if (lx->cur.k != TK_RP) return bc_fail(c);
  j2_lx_next(lx);
  if (lx->cur.k != TK_LB || !j2_lx_slice_block(lx, &tmp)) return bc_fail(c);
  ft->body_src = tmp.body_src; ft->body_len = tmp.body_len;
  ft->body_tb = tmp.body_tb; ft->body_tpos = tmp.body_tpos; ft->body_tend = tmp.body_tend;
  return !c->failed;
}

int bc_emit_fn_lit(struct bc_comp *c, int is_async, int is_decl, uint32_t *out_name_idx) {
  struct j2_bc_fn_tmpl ft;
  if (!bc_parse_fn_tmpl(c, is_async, is_decl, 0, &ft)) return 0;
  bc_emit(c, OP_MAKE_FN, 0u, 0u, bc_add_fn(c, &ft));
  bc_stk(c, 1);
  if (out_name_idx) *out_name_idx = ft.name_idx;
  return !c->failed;
}

static int bc_try_arrow(struct bc_comp *c, int is_async) {
  struct j2_lx *lx = c->lx, save = *lx;
  struct j2_bc_fn_tmpl ft;
  struct j2_fn tmp;
  memset(&ft, 0, sizeof(ft)); memset(&tmp, 0, sizeof(tmp));
  ft.name_idx = UINT32_MAX; ft.rest_idx = -1;
  ft.is_arrow = 1u; ft.is_async = (uint8_t)is_async;
  if (lx->cur.k == TK_ID && !bc_is_reserved_bad(&lx->cur)) {
    ft.param_idx[ft.param_count++] = bc_add_str(c, lx->cur.p, lx->cur.len);
    j2_lx_next(lx);
    if (lx->cur.k != TK_ARROW) { *lx = save; return 0; }
  } else if (lx->cur.k == TK_LP) {
    j2_lx_next(lx);
    while (lx->cur.k != TK_RP && lx->cur.k != TK_EOF) {
      int is_rest = 0;
      if (ft.param_count >= BC_MAX_PARAMS) { *lx = save; return 0; }
      if (lx->cur.k == TK_ELLIP) { ft.rest_idx = (int16_t)ft.param_count; is_rest = 1; j2_lx_next(lx); }
      if (lx->cur.k != TK_ID) { *lx = save; return 0; }
      ft.param_idx[ft.param_count] = bc_add_str(c, lx->cur.p, lx->cur.len);
      j2_lx_next(lx);
      if (lx->cur.k == TK_EQ) {
        int pd = 0, bd = 0;
        const char *ds;
        if (is_rest) { *lx = save; return 0; }
        j2_lx_next(lx);
        ds = (lx->cur.k == TK_STR || lx->cur.k == TK_TMPL || lx->cur.k == TK_RE) ? (lx->cur.p - 1) : lx->cur.p;
        while (lx->cur.k != TK_EOF) {
          if (lx->cur.k == TK_LP) pd++;
          else if (lx->cur.k == TK_RP) { if (pd == 0) break; pd--; }
          else if (lx->cur.k == TK_LB) bd++;
          else if (lx->cur.k == TK_RB && bd > 0) bd--;
          else if (lx->cur.k == TK_COMMA && pd == 0 && bd == 0) break;
          j2_lx_next(lx);
        }
        ft.def_src[ft.param_count] = ds; ft.def_len[ft.param_count] = (size_t)(lx->cur.p - ds);
      }
      ft.param_count++;
      if (lx->cur.k == TK_COMMA) { if (is_rest) { *lx = save; return 0; } j2_lx_next(lx); }
      else break;
    }
    if (lx->cur.k != TK_RP) { *lx = save; return 0; }
    j2_lx_next(lx);
    if (lx->cur.k != TK_ARROW) { *lx = save; return 0; }
  } else return 0;
  j2_lx_next(lx);
  if (lx->cur.k == TK_LB) {
    if (!j2_lx_slice_block(lx, &tmp)) { bc_fail(c); return 1; }
    ft.is_expr_body = 0u;
  } else {
    if (!j2_lx_slice_arrow_expr(lx, &tmp)) { bc_fail(c); return 1; }
    ft.is_expr_body = 1u;
  }
  ft.body_src = tmp.body_src; ft.body_len = tmp.body_len;
  ft.body_tb = tmp.body_tb; ft.body_tpos = tmp.body_tpos; ft.body_tend = tmp.body_tend;
  bc_emit(c, OP_MAKE_FN, 0u, 0u, bc_add_fn(c, &ft)); bc_stk(c, 1);
  return 1;
}

static void bc_primary(struct bc_comp *c, int depth) {
  struct j2_lx *lx = c->lx;
  if (c->failed || depth > BC_MAX_DEPTH) { bc_fail(c); return; }
  if (j2_tk_kw(&lx->cur, "async")) {
    struct j2_lx save = *lx;
    j2_lx_next(lx);
    if (j2_tk_kw(&lx->cur, "function")) { j2_lx_next(lx); (void)bc_emit_fn_lit(c, 1, 0, NULL); return; }
    if (bc_try_arrow(c, 1)) return;
    *lx = save;
  }
  if (j2_tk_kw(&lx->cur, "function")) { j2_lx_next(lx); (void)bc_emit_fn_lit(c, 0, 0, NULL); return; }
  if (j2_tk_kw(&lx->cur, "class")) { (void)bc_emit_class(c, 0, depth + 1); return; }
  if ((lx->cur.k == TK_ID || lx->cur.k == TK_LP) &&
      !j2_tk_kw(&lx->cur, "true") && !j2_tk_kw(&lx->cur, "false") &&
      !j2_tk_kw(&lx->cur, "null") && !j2_tk_kw(&lx->cur, "undefined") &&
      !j2_tk_kw(&lx->cur, "this") && !j2_tk_kw(&lx->cur, "new") &&
      !j2_tk_kw(&lx->cur, "typeof") && !j2_tk_kw(&lx->cur, "delete")) {
    if (bc_try_arrow(c, 0)) return;
  }
  if (lx->cur.k == TK_NUM) {
    bc_emit(c, OP_PUSH_NUM, 0u, 0u, bc_add_num(c, lx->cur.num)); bc_stk(c, 1); j2_lx_next(lx); return;
  }
  if (lx->cur.k == TK_STR) {
    bc_emit(c, OP_PUSH_STR, 0u, 0u, bc_add_unesc(c, lx->cur.p, lx->cur.len)); bc_stk(c, 1); j2_lx_next(lx); return;
  }
  if (lx->cur.k == TK_TMPL) {
    const char *tp = lx->cur.p; size_t tl = lx->cur.len;
    j2_lx_next(lx); bc_emit_tmpl(c, tp, tl, depth + 1); return;
  }
  if (lx->cur.k == TK_RE) {
    uint32_t pi = bc_add_str(c, lx->cur.p, lx->cur.len);
    uint32_t fi = bc_add_str(c, lx->cur.flags ? lx->cur.flags : "", lx->cur.flen);
    bc_emit(c, OP_NEW_REGEX, 0u, (uint16_t)(fi & 0xFFFFu), pi); bc_stk(c, 1); j2_lx_next(lx); return;
  }
  if (j2_tk_kw(&lx->cur, "true") || j2_tk_kw(&lx->cur, "false")) {
    bc_emit(c, OP_PUSH_BOOL, 0u, (uint16_t)(lx->cur.p[0] == 't'), 0u); bc_stk(c, 1); j2_lx_next(lx); return;
  }
  if (j2_tk_kw(&lx->cur, "null")) { bc_emit(c, OP_PUSH_NULL, 0u, 0u, 0u); bc_stk(c, 1); j2_lx_next(lx); return; }
  if (j2_tk_kw(&lx->cur, "undefined")) { bc_emit(c, OP_PUSH_UNDEF, 0u, 0u, 0u); bc_stk(c, 1); j2_lx_next(lx); return; }
  if (j2_tk_kw(&lx->cur, "this")) { bc_emit(c, OP_PUSH_THIS, 0u, 0u, 0u); bc_stk(c, 1); j2_lx_next(lx); return; }
  if (lx->cur.k == TK_LP) {
    j2_lx_next(lx); bc_expr(c, 0, depth + 1);
    if (lx->cur.k != TK_RP) { bc_fail(c); return; }
    j2_lx_next(lx);
    if (lx->cur.k == TK_ARROW) bc_fail(c);
    return;
  }
  if (lx->cur.k == TK_LK) { bc_emit_arr_lit(c, depth); return; }
  if (lx->cur.k == TK_LB) { bc_emit_obj_lit(c, depth); return; }
  if (lx->cur.k == TK_ID && !bc_is_reserved_bad(&lx->cur)) {
    const char *np = lx->cur.p; size_t nl = lx->cur.len;
    int slot;
    j2_lx_next(lx);
    if (lx->cur.k == TK_ARROW) { bc_fail(c); return; }
    slot = bc_find_loc(c, np, nl);
    if (slot >= 0) bc_emit(c, OP_GET_LOC, 0u, (uint16_t)slot, 0u);
    else bc_emit(c, OP_GET_G, 0u, 0u, bc_add_str(c, np, nl));
    bc_stk(c, 1);
    return;
  }
  bc_fail(c);
}

static void bc_postfix(struct bc_comp *c, int depth) {
  struct j2_lx *lx = c->lx;
  uint32_t opt_jmps[16], nopt = 0u, k;
  if (j2_tk_kw(&lx->cur, "new")) {
    uint16_t argc = 0u; int sp = 0;
    j2_lx_next(lx);
    bc_primary(c, depth + 1);
    while (!c->failed && (lx->cur.k == TK_DOT || lx->cur.k == TK_LK)) {
      if (lx->cur.k == TK_DOT) {
        uint32_t si; j2_lx_next(lx);
        if (lx->cur.k != TK_ID) { bc_fail(c); return; }
        si = bc_add_str(c, lx->cur.p, lx->cur.len); j2_lx_next(lx);
        bc_emit(c, OP_GET_PROP, 0u, 0u, si);
      } else {
        j2_lx_next(lx); bc_expr(c, 0, depth + 1);
        if (lx->cur.k != TK_RK) { bc_fail(c); return; }
        j2_lx_next(lx); bc_emit(c, OP_GET_IDX, 0u, 0u, 0u); bc_stk(c, -1);
      }
    }
    if (!c->failed && lx->cur.k == TK_LP) argc = bc_emit_args_ex(c, depth, &sp);
    if (sp) { bc_emit(c, OP_NEW_SPREAD, 0u, 0u, 0u); bc_stk(c, -1); }
    else { bc_emit(c, OP_NEW, 0u, argc, 0u); bc_stk(c, -(int)argc); }
  } else {
    bc_primary(c, depth);
  }
  while (!c->failed) {
    if (lx->cur.k == TK_OPTCH) {
      if (nopt >= 16u) { bc_fail(c); return; }
      opt_jmps[nopt++] = bc_emit(c, OP_JMP_IF_NULLISH_U, 0u, 0u, 0u);
      j2_lx_next(lx);
      if (lx->cur.k == TK_ID) {
        uint32_t si = bc_add_str(c, lx->cur.p, lx->cur.len);
        j2_lx_next(lx);
        if (lx->cur.k == TK_LP) {
          int sp = 0; uint16_t argc = bc_emit_args_ex(c, depth, &sp);
          if (sp) { bc_emit(c, OP_CALL_METHOD_SPREAD, 0u, 0u, si); bc_stk(c, -1); }
          else { bc_emit(c, OP_CALL_METHOD, 0u, argc, si); bc_stk(c, -(int)argc); }
        } else if (lx->cur.k == TK_EQ || lx->cur.k == TK_PP || lx->cur.k == TK_MM) {
          bc_fail(c); return;
        } else bc_emit(c, OP_GET_PROP, 0u, 0u, si);
      } else if (lx->cur.k == TK_LK) {
        j2_lx_next(lx); bc_expr(c, 0, depth + 1);
        if (lx->cur.k != TK_RK) { bc_fail(c); return; }
        j2_lx_next(lx); bc_emit(c, OP_GET_IDX, 0u, 0u, 0u); bc_stk(c, -1);
      } else if (lx->cur.k == TK_LP) {
        int sp = 0; uint16_t argc = bc_emit_args_ex(c, depth, &sp);
        if (sp) { bc_emit(c, OP_CALL_SPREAD, 0u, 0u, 0u); bc_stk(c, -1); }
        else { bc_emit(c, OP_CALL, 0u, argc, 0u); bc_stk(c, -(int)argc); }
      } else { bc_fail(c); return; }
      continue;
    }
    if (lx->cur.k == TK_DOT) {
      uint32_t si; j2_lx_next(lx);
      if (lx->cur.k != TK_ID) { bc_fail(c); return; }
      si = bc_add_str(c, lx->cur.p, lx->cur.len); j2_lx_next(lx);
      if (lx->cur.k == TK_LP) {
        int sp = 0; uint16_t argc = bc_emit_args_ex(c, depth, &sp);
        if (sp) { bc_emit(c, OP_CALL_METHOD_SPREAD, 0u, 0u, si); bc_stk(c, -1); }
        else { bc_emit(c, OP_CALL_METHOD, 0u, argc, si); bc_stk(c, -(int)argc); }
      } else if (nopt == 0u && lx->cur.k == TK_EQ) {
        j2_lx_next(lx); bc_expr(c, 2, depth + 1);
        bc_emit(c, OP_SET_PROP, 0u, 0u, si); bc_stk(c, -1); break;
      } else if (nopt == 0u && (lx->cur.k == TK_PP || lx->cur.k == TK_MM)) {
        uint8_t dec = (uint8_t)(lx->cur.k == TK_MM); j2_lx_next(lx);
        bc_emit(c, OP_INC_PROP, dec, 0u, si); break;
      } else if (nopt == 0u && bc_compound_op(lx->cur.k) != OP_NOP) {
        uint8_t bop = bc_compound_op(lx->cur.k); j2_lx_next(lx);
        bc_emit(c, OP_DUP, 0u, 0u, 0u); bc_stk(c, 1);
        bc_emit(c, OP_GET_PROP, 0u, 0u, si); bc_expr(c, 2, depth + 1);
        bc_emit(c, bop, 0u, 0u, 0u); bc_stk(c, -1);
        bc_emit(c, OP_SET_PROP, 0u, 0u, si); bc_stk(c, -1); break;
      } else if (nopt == 0u && (lx->cur.k == TK_AND_EQ || lx->cur.k == TK_OR_EQ || lx->cur.k == TK_NULL_EQ)) {
        uint8_t jop = bc_sc_jop(lx->cur.k); uint32_t jdrop, jend;
        j2_lx_next(lx);
        bc_emit(c, OP_DUP, 0u, 0u, 0u); bc_stk(c, 1);
        bc_emit(c, OP_GET_PROP, 0u, 0u, si);
        jdrop = bc_emit(c, jop, 0u, 0u, 0u); bc_stk(c, -1);
        bc_expr(c, 2, depth + 1); bc_emit(c, OP_SET_PROP, 0u, 0u, si); bc_stk(c, -1);
        jend = bc_emit(c, OP_JMP, 0u, 0u, 0u);
        bc_patch(c, jdrop, c->bc->code_len); bc_emit(c, OP_NIP, 0u, 0u, 0u);
        bc_patch(c, jend, c->bc->code_len); break;
      } else bc_emit(c, OP_GET_PROP, 0u, 0u, si);
    } else if (lx->cur.k == TK_LK) {
      j2_lx_next(lx); bc_expr(c, 0, depth + 1);
      if (lx->cur.k != TK_RK) { bc_fail(c); return; }
      j2_lx_next(lx);
      if (nopt == 0u && lx->cur.k == TK_EQ) {
        j2_lx_next(lx); bc_expr(c, 2, depth + 1);
        bc_emit(c, OP_SET_IDX, 0u, 0u, 0u); bc_stk(c, -2); break;
      } else if (nopt == 0u && (lx->cur.k == TK_PP || lx->cur.k == TK_MM)) {
        uint8_t dec = (uint8_t)(lx->cur.k == TK_MM); j2_lx_next(lx);
        bc_emit(c, OP_INC_IDX, dec, 0u, 0u); bc_stk(c, -1); break;
      } else if (nopt == 0u && bc_compound_op(lx->cur.k) != OP_NOP) {
        uint8_t bop = bc_compound_op(lx->cur.k); j2_lx_next(lx);
        bc_emit(c, OP_DUP2, 0u, 0u, 0u); bc_stk(c, 2);
        bc_emit(c, OP_GET_IDX, 0u, 0u, 0u); bc_stk(c, -1); bc_expr(c, 2, depth + 1);
        bc_emit(c, bop, 0u, 0u, 0u); bc_stk(c, -1);
        bc_emit(c, OP_SET_IDX, 0u, 0u, 0u); bc_stk(c, -2); break;
      } else if (nopt == 0u && (lx->cur.k == TK_AND_EQ || lx->cur.k == TK_OR_EQ || lx->cur.k == TK_NULL_EQ)) {
        uint8_t jop = bc_sc_jop(lx->cur.k); uint32_t jdrop, jend;
        j2_lx_next(lx);
        bc_emit(c, OP_DUP2, 0u, 0u, 0u); bc_stk(c, 2);
        bc_emit(c, OP_GET_IDX, 0u, 0u, 0u); bc_stk(c, -1);
        jdrop = bc_emit(c, jop, 0u, 0u, 0u); bc_stk(c, -1);
        bc_expr(c, 2, depth + 1); bc_emit(c, OP_SET_IDX, 0u, 0u, 0u); bc_stk(c, -2);
        jend = bc_emit(c, OP_JMP, 0u, 0u, 0u);
        bc_patch(c, jdrop, c->bc->code_len);
        bc_emit(c, OP_NIP, 0u, 0u, 0u); bc_emit(c, OP_NIP, 0u, 0u, 0u);
        bc_patch(c, jend, c->bc->code_len); break;
      } else { bc_emit(c, OP_GET_IDX, 0u, 0u, 0u); bc_stk(c, -1); }
    } else if (lx->cur.k == TK_LP) {
      int sp = 0; uint16_t argc = bc_emit_args_ex(c, depth, &sp);
      if (sp) { bc_emit(c, OP_CALL_SPREAD, 0u, 0u, 0u); bc_stk(c, -1); }
      else { bc_emit(c, OP_CALL, 0u, argc, 0u); bc_stk(c, -(int)argc); }
    } else break;
  }
  for (k = 0u; k < nopt; ++k) bc_patch(c, opt_jmps[k], c->bc->code_len);
}

static void bc_emit_inc_target(struct bc_comp *c, uint8_t flags, int depth) {
  struct j2_lx *lx = c->lx;
  if (lx->cur.k == TK_ID && !bc_is_reserved_bad(&lx->cur)) {
    const char *np = lx->cur.p; size_t nl = lx->cur.len;
    int slot = bc_find_loc(c, np, nl);
    j2_lx_next(lx);
    if (lx->cur.k == TK_DOT || lx->cur.k == TK_LK) {
      if (slot >= 0) bc_emit(c, OP_GET_LOC, 0u, (uint16_t)slot, 0u);
      else bc_emit(c, OP_GET_G, 0u, 0u, bc_add_str(c, np, nl));
      bc_stk(c, 1);
      while (!c->failed && (lx->cur.k == TK_DOT || lx->cur.k == TK_LK)) {
        if (lx->cur.k == TK_DOT) {
          uint32_t si; j2_lx_next(lx);
          if (lx->cur.k != TK_ID) { bc_fail(c); return; }
          si = bc_add_str(c, lx->cur.p, lx->cur.len); j2_lx_next(lx);
          if (lx->cur.k != TK_DOT && lx->cur.k != TK_LK) { bc_emit(c, OP_INC_PROP, flags, 0u, si); return; }
          bc_emit(c, OP_GET_PROP, 0u, 0u, si);
        } else {
          j2_lx_next(lx); bc_expr(c, 0, depth + 1);
          if (lx->cur.k != TK_RK) { bc_fail(c); return; }
          j2_lx_next(lx);
          if (lx->cur.k != TK_DOT && lx->cur.k != TK_LK) { bc_emit(c, OP_INC_IDX, flags, 0u, 0u); bc_stk(c, -1); return; }
          bc_emit(c, OP_GET_IDX, 0u, 0u, 0u); bc_stk(c, -1);
        }
      }
      bc_fail(c); return;
    }
    if (slot >= 0) bc_emit(c, OP_INC_LOC, flags, (uint16_t)slot, 0u);
    else bc_emit(c, OP_INC_G, flags, 0u, bc_add_str(c, np, nl));
    bc_stk(c, 1); return;
  }
  bc_fail(c);
}

static void bc_emit_delete(struct bc_comp *c, int depth) {
  struct j2_lx *lx = c->lx; int did_step = 0;
  bc_primary(c, depth + 1);
  while (!c->failed && (lx->cur.k == TK_DOT || lx->cur.k == TK_LK)) {
    did_step = 1;
    if (lx->cur.k == TK_DOT) {
      uint32_t si; j2_lx_next(lx);
      if (lx->cur.k != TK_ID) { bc_fail(c); return; }
      si = bc_add_str(c, lx->cur.p, lx->cur.len); j2_lx_next(lx);
      if (lx->cur.k != TK_DOT && lx->cur.k != TK_LK) { bc_emit(c, OP_DELETE_PROP, 0u, 0u, si); return; }
      bc_emit(c, OP_GET_PROP, 0u, 0u, si);
    } else {
      j2_lx_next(lx); bc_expr(c, 0, depth + 1);
      if (lx->cur.k != TK_RK) { bc_fail(c); return; }
      j2_lx_next(lx);
      if (lx->cur.k != TK_DOT && lx->cur.k != TK_LK) { bc_emit(c, OP_DELETE_IDX, 0u, 0u, 0u); bc_stk(c, -1); return; }
      bc_emit(c, OP_GET_IDX, 0u, 0u, 0u); bc_stk(c, -1);
    }
  }
  if (!did_step) { bc_emit(c, OP_POP, 0u, 0u, 0u); bc_stk(c, -1); bc_emit(c, OP_PUSH_BOOL, 0u, 1u, 0u); bc_stk(c, 1); }
}

static void bc_unary(struct bc_comp *c, int depth) {
  struct j2_lx *lx = c->lx;
  if (c->failed || depth > BC_MAX_DEPTH) { bc_fail(c); return; }
  if (lx->cur.k == TK_PP || lx->cur.k == TK_MM) {
    uint8_t flags = (uint8_t)((lx->cur.k == TK_MM ? 1u : 0u) | 2u);
    j2_lx_next(lx); bc_emit_inc_target(c, flags, depth + 1); return;
  }
  if (lx->cur.k == TK_BANG) { j2_lx_next(lx); bc_unary(c, depth + 1); bc_emit(c, OP_NOT, 0u, 0u, 0u); return; }
  if (lx->cur.k == TK_MINUS) { j2_lx_next(lx); bc_unary(c, depth + 1); bc_emit(c, OP_NEG, 0u, 0u, 0u); return; }
  if (lx->cur.k == TK_PLUS) { j2_lx_next(lx); bc_unary(c, depth + 1); bc_emit(c, OP_POS, 0u, 0u, 0u); return; }
  if (lx->cur.k == TK_TILDE) { j2_lx_next(lx); bc_unary(c, depth + 1); bc_emit(c, OP_BIT_NOT, 0u, 0u, 0u); return; }
  if (j2_tk_kw(&lx->cur, "typeof")) { j2_lx_next(lx); bc_unary(c, depth + 1); bc_emit(c, OP_TYPEOF, 0u, 0u, 0u); return; }
  if (j2_tk_kw(&lx->cur, "delete")) { j2_lx_next(lx); bc_emit_delete(c, depth + 1); return; }
  if (j2_tk_kw(&lx->cur, "void")) {
    j2_lx_next(lx); bc_unary(c, depth + 1);
    bc_emit(c, OP_POP, 0u, 0u, 0u); bc_emit(c, OP_PUSH_UNDEF, 0u, 0u, 0u); return;
  }
  bc_postfix(c, depth);
}

static void bc_emit_assign_id(struct bc_comp *c, const char *np, size_t nl,
                              enum j2_tk op, int depth) {
  int slot = bc_find_loc(c, np, nl);
  uint32_t si = (slot < 0) ? bc_add_str(c, np, nl) : 0u;
  if (op == TK_PP || op == TK_MM) {
    uint8_t dec = (uint8_t)(op == TK_MM);
    if (slot >= 0) bc_emit(c, OP_INC_LOC, dec, (uint16_t)slot, 0u);
    else bc_emit(c, OP_INC_G, dec, 0u, si);
    bc_stk(c, 1); return;
  }
  if (op == TK_AND_EQ || op == TK_OR_EQ || op == TK_NULL_EQ) {
    uint32_t jp;
    if (slot >= 0) bc_emit(c, OP_GET_LOC, 0u, (uint16_t)slot, 0u);
    else bc_emit(c, OP_GET_G, 0u, 0u, si);
    bc_stk(c, 1);
    jp = bc_emit(c, bc_sc_jop(op), 0u, 0u, 0u); bc_stk(c, -1);
    bc_expr(c, 2, depth + 1);
    if (slot >= 0) bc_emit(c, OP_SET_LOC, 0u, (uint16_t)slot, 0u);
    else bc_emit(c, OP_SET_G, 0u, 0u, si);
    bc_patch(c, jp, c->bc->code_len); return;
  }
  if (op == TK_EQ) bc_expr(c, 2, depth + 1);
  else {
    uint8_t bop = bc_compound_op(op);
    if (bop == OP_NOP) { bc_fail(c); return; }
    if (slot >= 0) bc_emit(c, OP_GET_LOC, 0u, (uint16_t)slot, 0u);
    else bc_emit(c, OP_GET_G, 0u, 0u, si);
    bc_stk(c, 1); bc_expr(c, 2, depth + 1);
    bc_emit(c, bop, 0u, 0u, 0u); bc_stk(c, -1);
  }
  if (slot >= 0) bc_emit(c, OP_SET_LOC, 0u, (uint16_t)slot, 0u);
  else bc_emit(c, OP_SET_G, 0u, 0u, si);
}

static void bc_expr_one(struct bc_comp *c, int min_prec, int depth) {
  struct j2_lx *lx = c->lx;
  if (c->failed || depth > BC_MAX_DEPTH) { bc_fail(c); return; }
  if (min_prec <= 2 && lx->cur.k == TK_ID && !bc_is_reserved_bad(&lx->cur)) {
    struct j2_lx save = *lx; const char *np = lx->cur.p; size_t nl = lx->cur.len;
    j2_lx_next(lx);
    if (lx->cur.k == TK_EQ || lx->cur.k == TK_PEQ || lx->cur.k == TK_MEQ ||
        lx->cur.k == TK_SEQ || lx->cur.k == TK_DEQ || lx->cur.k == TK_CEQ ||
        lx->cur.k == TK_PP || lx->cur.k == TK_MM ||
        lx->cur.k == TK_AND_EQ || lx->cur.k == TK_OR_EQ || lx->cur.k == TK_NULL_EQ) {
      enum j2_tk op = lx->cur.k; j2_lx_next(lx);
      bc_emit_assign_id(c, np, nl, op, depth); return;
    }
    *lx = save;
  }
  bc_unary(c, depth);
  while (!c->failed) {
    int prec = bc_op_prec(&lx->cur); enum j2_tk op;
    if (prec < min_prec) break;
    op = lx->cur.k;
    if (op == TK_AND || op == TK_OR || op == TK_NULLISH) {
      uint8_t jop = (op == TK_AND) ? OP_JMP_IF_FALSE_K
                  : (op == TK_OR) ? OP_JMP_IF_TRUE_K : OP_JMP_IF_NN_K;
      uint32_t jp; j2_lx_next(lx);
      jp = bc_emit(c, jop, 0u, 0u, 0u); bc_stk(c, -1);
      bc_expr(c, prec + 1, depth + 1);
      bc_patch(c, jp, c->bc->code_len); continue;
    }
    {
      uint8_t bop = bc_bin_op(&lx->cur);
      if (bop == OP_NOP) { bc_fail(c); return; }
      j2_lx_next(lx);
      bc_expr(c, op == TK_POW ? prec : prec + 1, depth + 1);
      bc_emit(c, bop, 0u, 0u, 0u); bc_stk(c, -1);
    }
  }
  if (!c->failed && min_prec <= 2 && lx->cur.k == TK_Q) {
    uint32_t jf, je; j2_lx_next(lx);
    jf = bc_emit(c, OP_JMP_IF_FALSE, 0u, 0u, 0u); bc_stk(c, -1);
    bc_expr(c, 2, depth + 1);
    if (lx->cur.k != TK_COLON) { bc_fail(c); return; }
    j2_lx_next(lx); je = bc_emit(c, OP_JMP, 0u, 0u, 0u); bc_stk(c, -1);
    bc_patch(c, jf, c->bc->code_len); bc_expr_one(c, 2, depth + 1);
    bc_patch(c, je, c->bc->code_len);
  }
}

void bc_expr(struct bc_comp *c, int min_prec, int depth) {
  bc_expr_one(c, min_prec, depth);
  while (!c->failed && min_prec == 0 && c->lx->cur.k == TK_COMMA) {
    j2_lx_next(c->lx);
    bc_emit(c, OP_POP, 0u, 0u, 0u); bc_stk(c, -1);
    bc_expr_one(c, 2, depth + 1);
  }
}

static void bc_free_one(struct j2_vm *vm, struct j2_bc *bc) {
  if (!bc) return;
  if (bc->code) j2_raw_free(vm, bc->code, (size_t)bc->code_cap * sizeof(*bc->code));
  if (bc->nums) j2_raw_free(vm, bc->nums, (size_t)bc->num_cap * sizeof(*bc->nums));
  if (bc->strs) j2_raw_free(vm, bc->strs, (size_t)bc->str_cap * sizeof(*bc->strs));
  if (bc->str_buf) j2_raw_free(vm, bc->str_buf, bc->sbuf_cap);
  if (bc->tries) j2_raw_free(vm, bc->tries, (size_t)bc->try_cap * sizeof(*bc->tries));
  if (bc->fns) j2_raw_free(vm, bc->fns, (size_t)bc->fn_cap * sizeof(*bc->fns));
  if (bc->loc_const) j2_raw_free(vm, bc->loc_const, BC_MAX_LOCALS);
  j2_raw_free(vm, bc, sizeof(*bc));
}

static struct j2_bc *bc_alloc(struct j2_vm *vm, int is_script) {
  struct j2_bc *bc = (struct j2_bc *)j2_raw_alloc(vm, sizeof(*bc));
  if (!bc) return NULL;
  memset(bc, 0, sizeof(*bc));
  bc->is_script = (uint8_t)is_script; bc->rest_idx = -1;
  if (!is_script) {
    bc->loc_const = (uint8_t *)j2_raw_alloc(vm, BC_MAX_LOCALS);
    if (!bc->loc_const) { j2_raw_free(vm, bc, sizeof(*bc)); return NULL; }
    memset(bc->loc_const, 0, BC_MAX_LOCALS);
  }
  return bc;
}

static int bc_scan_has_fn(struct j2_lx lx) {
  while (lx.cur.k != TK_EOF) {
    if (lx.cur.k == TK_ARROW || j2_tk_kw(&lx.cur, "function") || j2_tk_kw(&lx.cur, "class"))
      return 1;
    j2_lx_next(&lx);
  }
  return 0;
}

struct j2_bc *j2_bc_compile_fn(struct j2_vm *vm, struct j2_fn *f) {
  struct bc_comp comp; struct j2_lx lx; struct j2_bc *bc; size_t i;
  if (!vm || !f || f->super_ctor || f->param_count > BC_MAX_PARAMS || f->body_len == 0u)
    return NULL;
  if (f->rest_idx >= 0 && f->rest_idx != (int)f->param_count - 1) return NULL;
  bc = bc_alloc(vm, 0);
  if (!bc) return NULL;
  memset(&comp, 0, sizeof(comp));
  comp.vm = vm; comp.bc = bc; comp.lx = &lx;
  bc->rest_idx = (int16_t)f->rest_idx;
  j2_fn_init_lx(f, &lx);
  if (bc_scan_has_fn(lx)) { comp.use_env = 1; bc->has_closures = 1u; }
  for (i = 0u; i < f->param_count; ++i) {
    if (!f->params[i]) { bc_fail(&comp); break; }
    if (comp.use_env) bc->param_str_idx[i] = bc_add_str(&comp, f->params[i]->data, f->params[i]->len);
    else if (bc_decl_loc(&comp, f->params[i]->data, f->params[i]->len, 0u, 0) != (int)i) {
      bc_fail(&comp); break;
    }
  }
  bc->nparams = (uint16_t)f->param_count;
  if (f->def_src && f->def_len) {
    for (i = 0u; i < f->param_count && !comp.failed; ++i) {
      if (f->def_src[i] && f->def_len[i] > 0u) {
        struct j2_lx dlx, *slx = comp.lx;
        uint32_t jskip;
        if (comp.use_env) bc_emit(&comp, OP_GET_G, 0u, 0u, bc->param_str_idx[i]);
        else bc_emit(&comp, OP_GET_LOC, 0u, (uint16_t)i, 0u);
        bc_stk(&comp, 1);
        bc_emit(&comp, OP_PUSH_UNDEF, 0u, 0u, 0u); bc_stk(&comp, 1);
        bc_emit(&comp, OP_EEE, 0u, 0u, 0u); bc_stk(&comp, -1);
        jskip = bc_emit(&comp, OP_JMP_IF_FALSE, 0u, 0u, 0u); bc_stk(&comp, -1);
        memset(&dlx, 0, sizeof(dlx));
        dlx.s = f->def_src[i]; dlx.len = f->def_len[i]; dlx.allow_re = 1;
        j2_lx_next(&dlx); comp.lx = &dlx;
        bc_expr(&comp, 2, 0);
        if (dlx.cur.k != TK_EOF) bc_fail(&comp);
        comp.lx = slx;
        if (comp.use_env) bc_emit(&comp, OP_DEF_G, 2u, 0u, bc->param_str_idx[i]);
        else bc_emit(&comp, OP_SET_LOC_POP, 1u, (uint16_t)i, 0u);
        bc_stk(&comp, -1); bc_patch(&comp, jskip, bc->code_len);
      }
    }
  }
  if (f->is_expr_body) {
    bc_expr(&comp, 0, 0);
    if (lx.cur.k != TK_EOF) bc_fail(&comp);
    bc_emit(&comp, OP_RET, 0u, 0u, 0u);
  } else {
    while (!comp.failed && lx.cur.k != TK_EOF) bc_stmt(&comp, 0);
    bc_emit(&comp, OP_RET_UNDEF, 0u, 0u, 0u);
  }
  if (comp.failed) { bc_free_one(vm, bc); return NULL; }
  bc->max_stack = (uint16_t)(comp.max_stack + 4u);
  bc->next = vm->bc_list; vm->bc_list = bc;
  return bc;
}

struct j2_bc *j2_bc_compile_script(struct j2_vm *vm, struct j2_lx *lx) {
  struct bc_comp comp; struct j2_bc *bc;
  if (!vm || !lx) return NULL;
  bc = bc_alloc(vm, 1);
  if (!bc) return NULL;
  memset(&comp, 0, sizeof(comp));
  comp.vm = vm; comp.bc = bc; comp.lx = lx; comp.is_script = 1;
  while (!comp.failed && lx->cur.k != TK_EOF) bc_stmt(&comp, 0);
  if (!comp.failed && comp.has_last_pop &&
      comp.last_pop_pc == bc->code_len - 1u &&
      bc->code[comp.last_pop_pc].op == OP_POP) {
    bc->code[comp.last_pop_pc].op = OP_RET;
  } else {
    bc_emit(&comp, OP_RET_UNDEF, 0u, 0u, 0u);
  }
  if (comp.failed) { bc_free_one(vm, bc); return NULL; }
  bc->max_stack = (uint16_t)(comp.max_stack + 4u);
  bc->next = vm->bc_list; vm->bc_list = bc;
  return bc;
}
