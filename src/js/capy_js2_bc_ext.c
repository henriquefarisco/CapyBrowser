/*
 * CapyJS 2.0 (Wave 10): Bytecode emission helpers for modern ES syntax —
 * template literals, array/object/call spread, shorthand/computed/method
 * object literals, for..in/for..of loops, and minimal class lowering.
 * Pure freestanding C11, bounded recursion, safe fallback on unsupported forms.
 */
#include "capy_js2_bc.h"

#include <string.h>

void bc_emit_tmpl(struct bc_comp *c, const char *s, size_t len, int depth) {
  size_t i = 0u, st = 0u;
  int parts = 0;
  char ch;
  if (depth > BC_MAX_DEPTH) { bc_fail(c); return; }
  bc_emit(c, OP_PUSH_STR, 0u, 0u, bc_add_str(c, "", 0u)); bc_stk(c, 1);
  while (!c->failed && i < len) {
    if (s[i] == '\\' && i + 1u < len) {
      if (i > st) {
        bc_emit(c, OP_PUSH_STR, 0u, 0u, bc_add_str(c, s + st, i - st));
        bc_stk(c, 1); bc_emit(c, OP_ADD, 0u, 0u, 0u); bc_stk(c, -1); parts++;
      }
      i++;
      ch = s[i] == 'n' ? '\n' : s[i] == 'r' ? '\r' : s[i] == 't' ? '\t' : s[i];
      bc_emit(c, OP_PUSH_STR, 0u, 0u, bc_add_str(c, &ch, 1u));
      bc_stk(c, 1); bc_emit(c, OP_ADD, 0u, 0u, 0u); bc_stk(c, -1); parts++;
      st = ++i;
    } else if (s[i] == '$' && i + 1u < len && s[i + 1u] == '{') {
      size_t es, ee;
      int d = 1;
      struct j2_lx elx, *saved_lx;
      if (i > st) {
        bc_emit(c, OP_PUSH_STR, 0u, 0u, bc_add_str(c, s + st, i - st));
        bc_stk(c, 1); bc_emit(c, OP_ADD, 0u, 0u, 0u); bc_stk(c, -1); parts++;
      }
      i += 2u; es = i;
      while (i < len && d > 0) {
        if (s[i] == '{') d++;
        else if (s[i] == '}') d--;
        if (d > 0) i++;
      }
      if (d != 0) { bc_fail(c); return; }
      ee = i;
      if (i < len) i++;
      memset(&elx, 0, sizeof(elx));
      elx.s = s + es; elx.len = ee - es; elx.allow_re = 1;
      j2_lx_next(&elx);
      saved_lx = c->lx; c->lx = &elx;
      bc_expr(c, 0, depth + 1);
      if (elx.cur.k != TK_EOF) bc_fail(c);
      c->lx = saved_lx;
      bc_emit(c, OP_ADD, 0u, 0u, 0u); bc_stk(c, -1); parts++;
      st = i;
    } else {
      i++;
    }
  }
  if (!c->failed && i > st) {
    bc_emit(c, OP_PUSH_STR, 0u, 0u, bc_add_str(c, s + st, i - st));
    bc_stk(c, 1); bc_emit(c, OP_ADD, 0u, 0u, 0u); bc_stk(c, -1); parts++;
  }
  (void)parts;
}

static int bc_scan_has_spread(struct j2_lx lx, enum j2_tk close_tk) {
  int pd = 0, bd = 0, kd = 0;
  while (lx.cur.k != TK_EOF) {
    if (lx.cur.k == TK_LP) pd++;
    else if (lx.cur.k == TK_RP) { if (pd == 0 && close_tk == TK_RP) return 0; if (pd > 0) pd--; }
    else if (lx.cur.k == TK_LB) bd++;
    else if (lx.cur.k == TK_RB) { if (bd == 0 && close_tk == TK_RB) return 0; if (bd > 0) bd--; }
    else if (lx.cur.k == TK_LK) kd++;
    else if (lx.cur.k == TK_RK) { if (kd == 0 && close_tk == TK_RK) return 0; if (kd > 0) kd--; }
    else if (pd == 0 && bd == 0 && kd == 0 && lx.cur.k == TK_ELLIP) return 1;
    j2_lx_next(&lx);
  }
  return 0;
}

static int bc_scan_arr_stream(struct j2_lx lx) {
  int pd = 0, bd = 0, kd = 0;
  uint32_t commas = 0u;
  while (lx.cur.k != TK_EOF) {
    if (lx.cur.k == TK_LP) pd++;
    else if (lx.cur.k == TK_RP) { if (pd > 0) pd--; }
    else if (lx.cur.k == TK_LB) bd++;
    else if (lx.cur.k == TK_RB) { if (bd > 0) bd--; }
    else if (lx.cur.k == TK_LK) kd++;
    else if (lx.cur.k == TK_RK) { if (kd == 0 && pd == 0 && bd == 0) return 0; if (kd > 0) kd--; }
    else if (pd == 0 && bd == 0 && kd == 0) {
      if (lx.cur.k == TK_ELLIP) return 1;
      if (lx.cur.k == TK_COMMA && ++commas >= 64u) return 1;
    }
    j2_lx_next(&lx);
  }
  return 0;
}

void bc_emit_arr_lit(struct bc_comp *c, int depth) {
  struct j2_lx *lx = c->lx;
  int stream;
  uint16_t cnt = 0u;
  j2_lx_next(lx); /* consume '[' */
  stream = bc_scan_arr_stream(*lx);
  if (stream) {
    bc_emit(c, OP_NEW_ARR, 0u, 0u, 0u); bc_stk(c, 1);
    while (!c->failed && lx->cur.k != TK_RK && lx->cur.k != TK_EOF) {
      if (lx->cur.k == TK_ELLIP) {
        j2_lx_next(lx);
        bc_expr(c, 2, depth + 1);
        bc_emit(c, OP_ARR_SPREAD, 0u, 0u, 0u); bc_stk(c, -1);
      } else {
        bc_expr(c, 2, depth + 1);
        bc_emit(c, OP_ARR_PUSH, 0u, 0u, 0u); bc_stk(c, -1);
      }
      if (lx->cur.k == TK_COMMA) j2_lx_next(lx);
      else break;
    }
    if (lx->cur.k != TK_RK) { bc_fail(c); return; }
    j2_lx_next(lx);
    return;
  }
  while (!c->failed && lx->cur.k != TK_RK && lx->cur.k != TK_EOF) {
    if (cnt >= 128u) { bc_fail(c); return; }
    bc_expr(c, 2, depth + 1);
    cnt++;
    if (lx->cur.k == TK_COMMA) j2_lx_next(lx);
    else break;
  }
  if (lx->cur.k != TK_RK) { bc_fail(c); return; }
  j2_lx_next(lx);
  bc_emit(c, OP_NEW_ARR, 0u, cnt, 0u);
  bc_stk(c, 1 - (int)cnt);
}

void bc_emit_obj_lit(struct bc_comp *c, int depth) {
  struct j2_lx *lx = c->lx;
  j2_lx_next(lx); /* consume '{' */
  bc_emit(c, OP_NEW_OBJ, 0u, 0u, 0u); bc_stk(c, 1);
  while (!c->failed && lx->cur.k != TK_RB && lx->cur.k != TK_EOF) {
    if (lx->cur.k == TK_ELLIP) {
      j2_lx_next(lx);
      bc_expr(c, 2, depth + 1);
      bc_emit(c, OP_OBJ_SPREAD, 0u, 0u, 0u); bc_stk(c, -1);
    } else if (lx->cur.k == TK_LK) {
      j2_lx_next(lx);
      bc_expr(c, 0, depth + 1);
      if (lx->cur.k != TK_RK) { bc_fail(c); return; }
      j2_lx_next(lx);
      if (lx->cur.k == TK_LP) {
        struct j2_bc_fn_tmpl ft;
        if (!bc_parse_fn_tmpl(c, 0, 0, 1, &ft)) return;
        bc_emit(c, OP_MAKE_FN, 0u, 0u, bc_add_fn(c, &ft)); bc_stk(c, 1);
      } else {
        if (lx->cur.k != TK_COLON) { bc_fail(c); return; }
        j2_lx_next(lx);
        bc_expr(c, 2, depth + 1);
      }
      bc_emit(c, OP_OBJ_SET_DYN, 0u, 0u, 0u); bc_stk(c, -2);
    } else {
      int is_async = 0;
      uint32_t ki;
      const char *id_p = NULL; size_t id_l = 0u;
      if (j2_tk_kw(&lx->cur, "async")) {
        struct j2_lx sv = *lx;
        j2_lx_next(lx);
        if (lx->cur.k == TK_ID) is_async = 1;
        else *lx = sv;
      }
      if (lx->cur.k == TK_STR) {
        ki = bc_add_unesc(c, lx->cur.p, lx->cur.len);
      } else if (lx->cur.k == TK_ID || lx->cur.k == TK_NUM) {
        if (lx->cur.k == TK_ID) { id_p = lx->cur.p; id_l = lx->cur.len; }
        ki = bc_add_str(c, lx->cur.p, lx->cur.len);
      } else {
        bc_fail(c); return;
      }
      j2_lx_next(lx);
      bc_emit(c, OP_PUSH_STR, 0u, 0u, ki); bc_stk(c, 1);
      if (lx->cur.k == TK_COLON) {
        j2_lx_next(lx);
        bc_expr(c, 2, depth + 1);
      } else if (lx->cur.k == TK_LP) {
        struct j2_bc_fn_tmpl ft;
        if (!bc_parse_fn_tmpl(c, is_async, 0, 1, &ft)) return;
        ft.name_idx = ki;
        bc_emit(c, OP_MAKE_FN, 0u, 0u, bc_add_fn(c, &ft)); bc_stk(c, 1);
      } else if (id_p && !is_async && (lx->cur.k == TK_COMMA || lx->cur.k == TK_RB)) {
        int slot = bc_find_loc(c, id_p, id_l);
        if (slot >= 0) bc_emit(c, OP_GET_LOC, 0u, (uint16_t)slot, 0u);
        else bc_emit(c, OP_GET_G, 0u, 0u, ki);
        bc_stk(c, 1);
      } else {
        bc_fail(c); return;
      }
      bc_emit(c, OP_OBJ_SET_DYN, 0u, 0u, 0u); bc_stk(c, -2);
    }
    if (lx->cur.k == TK_COMMA) j2_lx_next(lx);
    else break;
  }
  if (lx->cur.k != TK_RB) { bc_fail(c); return; }
  j2_lx_next(lx);
}

uint16_t bc_emit_args_ex(struct bc_comp *c, int depth, int *is_spread) {
  struct j2_lx *lx = c->lx;
  uint16_t argc = 0u;
  int sp;
  j2_lx_next(lx); /* consume '(' */
  sp = bc_scan_has_spread(*lx, TK_RP);
  if (is_spread) *is_spread = sp;
  if (sp) {
    bc_emit(c, OP_NEW_ARR, 0u, 0u, 0u); bc_stk(c, 1);
    while (!c->failed && lx->cur.k != TK_RP && lx->cur.k != TK_EOF) {
      if (lx->cur.k == TK_ELLIP) {
        j2_lx_next(lx);
        bc_expr(c, 2, depth + 1);
        bc_emit(c, OP_ARR_SPREAD, 0u, 0u, 0u); bc_stk(c, -1);
      } else {
        bc_expr(c, 2, depth + 1);
        bc_emit(c, OP_ARR_PUSH, 0u, 0u, 0u); bc_stk(c, -1);
      }
      if (lx->cur.k == TK_COMMA) j2_lx_next(lx);
      else break;
    }
    if (lx->cur.k != TK_RP) { bc_fail(c); return 0u; }
    j2_lx_next(lx);
    return 1u;
  }
  while (!c->failed && lx->cur.k != TK_RP && lx->cur.k != TK_EOF) {
    if (argc >= 64u) { bc_fail(c); return 0u; }
    bc_expr(c, 2, depth + 1);
    argc++;
    if (lx->cur.k == TK_COMMA) j2_lx_next(lx);
    else break;
  }
  if (lx->cur.k != TK_RP) { bc_fail(c); return 0u; }
  j2_lx_next(lx);
  return argc;
}

int bc_emit_class(struct bc_comp *c, int bind_env, int depth) {
  struct j2_lx *lx = c->lx;
  uint32_t cname_idx = UINT32_MAX;
  uint8_t has_super = 0u;
  uint32_t ctor_fi = UINT32_MAX;
  struct { uint32_t name_idx; uint32_t fn_idx; uint8_t is_static; } meths[32];
  uint32_t nmeths = 0u, k;
  const char *cnp = NULL; size_t cnl = 0u;
  j2_lx_next(lx); /* consume 'class' */
  if (lx->cur.k == TK_ID && !j2_tk_kw(&lx->cur, "extends")) {
    cnp = lx->cur.p; cnl = lx->cur.len;
    cname_idx = bc_add_str(c, cnp, cnl);
    j2_lx_next(lx);
  }
  if (j2_tk_kw(&lx->cur, "extends")) {
    has_super = 1u;
    j2_lx_next(lx);
    bc_expr(c, 15, depth + 1);
  }
  if (lx->cur.k != TK_LB) return bc_fail(c);
  j2_lx_next(lx);
  while (!c->failed && lx->cur.k != TK_RB && lx->cur.k != TK_EOF) {
    uint8_t is_static = 0u, is_async = 0u;
    uint32_t mni, fi;
    struct j2_bc_fn_tmpl ft;
    if (lx->cur.k == TK_SEMI) { j2_lx_next(lx); continue; }
    if (j2_tk_kw(&lx->cur, "static")) { is_static = 1u; j2_lx_next(lx); }
    if (j2_tk_kw(&lx->cur, "async")) { is_async = 1u; j2_lx_next(lx); }
    if (lx->cur.k != TK_ID || nmeths >= 32u) return bc_fail(c);
    if (j2_tk_kw(&lx->cur, "get") || j2_tk_kw(&lx->cur, "set")) {
      struct j2_lx sv = *lx;
      j2_lx_next(lx);
      if (lx->cur.k != TK_LP) return bc_fail(c); /* getter/setter fallback */
      *lx = sv;
    }
    mni = bc_add_str(c, lx->cur.p, lx->cur.len);
    j2_lx_next(lx);
    if (!bc_parse_fn_tmpl(c, is_async, 0, 1, &ft)) return 0;
    ft.name_idx = mni;
    fi = bc_add_fn(c, &ft);
    if (!is_static && c->bc->strs[mni].len == 11u &&
        memcmp(c->bc->str_buf + c->bc->strs[mni].off, "constructor", 11u) == 0) {
      ft.name_idx = cname_idx;
      c->bc->fns[fi] = ft;
      ctor_fi = fi;
    } else {
      meths[nmeths].name_idx = mni;
      meths[nmeths].fn_idx = fi;
      meths[nmeths].is_static = is_static;
      nmeths++;
    }
  }
  if (lx->cur.k != TK_RB) return bc_fail(c);
  j2_lx_next(lx);
  bc_emit(c, OP_MAKE_CLASS, has_super, (uint16_t)(cname_idx == UINT32_MAX ? 0u : 1u), ctor_fi);
  if (cname_idx != UINT32_MAX) c->bc->code[c->bc->code_len - 1u].a = (uint16_t)(cname_idx & 0xFFFFu);
  if (has_super) bc_stk(c, -1);
  bc_stk(c, 1);
  if (cname_idx == UINT32_MAX) {
    /* Encode anonymous via aux bit1. */
    c->bc->code[c->bc->code_len - 1u].aux |= 2u;
  }
  for (k = 0u; k < nmeths; ++k) {
    bc_emit(c, OP_MAKE_FN, 0u, 0u, meths[k].fn_idx); bc_stk(c, 1);
    bc_emit(c, OP_CLASS_METHOD, meths[k].is_static, 0u, meths[k].name_idx);
    bc_stk(c, -1);
  }
  if (bind_env && cnp) {
    int slot = bc_decl_loc(c, cnp, cnl, 0u, 0);
    if (slot >= 0) bc_emit(c, OP_SET_LOC_POP, 1u, (uint16_t)slot, 0u);
    else bc_emit(c, OP_DEF_G, 0u, 0u, cname_idx);
    bc_stk(c, -1);
  }
  return !c->failed;
}

void bc_stmt_for_iter(struct bc_comp *c, int depth) {
  struct j2_lx *lx = c->lx;
  uint8_t sd = c->scope_depth, is_const = 0u, is_var = 0u, is_of = 0u;
  int push_env = (c->use_env && c->env_depth < BC_MAX_ENVS);
  const char *vn; size_t vl;
  int slot;
  uint32_t loop_pc, end_jmp;
  if (c->iter_depth >= BC_MAX_ITERS) { bc_fail(c); return; }
  if (j2_tk_kw(&lx->cur, "const")) { is_const = 1u; j2_lx_next(lx); }
  else if (j2_tk_kw(&lx->cur, "var")) { is_var = 1u; j2_lx_next(lx); }
  else if (j2_tk_kw(&lx->cur, "let")) { j2_lx_next(lx); }
  if (lx->cur.k != TK_ID) { bc_fail(c); return; }
  vn = lx->cur.p; vl = lx->cur.len;
  j2_lx_next(lx);
  is_of = j2_tk_kw(&lx->cur, "of") ? 1u : 0u;
  if (!is_of && !j2_tk_kw(&lx->cur, "in")) { bc_fail(c); return; }
  j2_lx_next(lx);
  bc_expr(c, 0, depth + 1);
  if (lx->cur.k != TK_RP) { bc_fail(c); return; }
  j2_lx_next(lx);
  if (push_env) { bc_emit(c, OP_PUSH_ENV, 0u, 0u, 0u); c->env_depth++; }
  c->scope_depth++;
  slot = bc_decl_loc(c, vn, vl, is_const, (int)is_var);
  bc_emit(c, OP_ITER_PUSH, is_of, 0u, 0u); bc_stk(c, -1);
  c->iter_depth++;
  loop_pc = c->bc->code_len;
  bc_emit(c, OP_CHARGE, 0u, 0u, 0u);
  end_jmp = bc_emit(c, OP_ITER_NEXT, 0u, 0u, 0u); bc_stk(c, 1);
  if (slot >= 0) bc_emit(c, OP_SET_LOC_POP, 1u, (uint16_t)slot, 0u);
  else bc_emit(c, OP_DEF_G, (uint8_t)((is_const ? 1u : 0u) | (is_var ? 2u : 0u)),
               0u, bc_add_str(c, vn, vl));
  bc_stk(c, -1);
  bc_push_loop(c, 0, 1);
  bc_stmt(c, depth + 1);
  bc_emit(c, OP_JMP, 0u, 0u, loop_pc);
  bc_patch(c, end_jmp, c->bc->code_len);
  bc_pop_loop(c, c->bc->code_len, loop_pc);
  c->iter_depth--;
  bc_pop_scope(c, sd);
  if (push_env) { bc_emit(c, OP_POP_ENV, 0u, 0u, 0u); c->env_depth--; }
}
