/*
 * CapyJS 2.0 (Wave 9b): Bytecode statement compiler (split from bc_emit.c).
 * Handles blocks (w/ env push/pop in closure mode), var/let/const, if/else,
 * while, do..while, for, switch/case/default, try/catch/finally, throw,
 * nested function declarations, break/continue, return.
 */
#include "capy_js2_bc.h"

#include <string.h>

void bc_var_decl(struct bc_comp *c, int is_const, int is_var, int depth) {
  struct j2_lx *lx = c->lx;
  while (!c->failed) {
    const char *np; size_t nl;
    int slot;
    if (lx->cur.k != TK_ID) { bc_fail(c); return; }
    np = lx->cur.p; nl = lx->cur.len;
    j2_lx_next(lx);
    slot = bc_decl_loc(c, np, nl, (uint8_t)is_const, is_var);
    if (lx->cur.k == TK_EQ) {
      j2_lx_next(lx);
      bc_expr(c, 2, depth + 1);
    } else {
      bc_emit(c, OP_PUSH_UNDEF, 0u, 0u, 0u); bc_stk(c, 1);
    }
    if (slot >= 0) {
      bc_emit(c, OP_SET_LOC_POP, 1u, (uint16_t)slot, 0u);
    } else {
      uint8_t aux = (uint8_t)((is_const ? 1u : 0u) | (is_var ? 2u : 0u));
      bc_emit(c, OP_DEF_G, aux, 0u, bc_add_str(c, np, nl));
    }
    bc_stk(c, -1);
    if (lx->cur.k == TK_COMMA) { j2_lx_next(lx); continue; }
    break;
  }
  if (lx->cur.k == TK_SEMI) j2_lx_next(lx);
}

void bc_push_loop(struct bc_comp *c, int is_switch, int is_iter) {
  if (c->loop_len >= BC_MAX_LOOPS) { bc_fail(c); return; }
  memset(&c->loops[c->loop_len], 0, sizeof(c->loops[0]));
  c->loops[c->loop_len].scope_depth = c->scope_depth;
  c->loops[c->loop_len].is_switch = (uint8_t)is_switch;
  c->loops[c->loop_len].is_iter = (uint8_t)is_iter;
  c->loops[c->loop_len].iter_depth = c->iter_depth;
  c->loops[c->loop_len].try_depth = c->try_depth;
  c->loops[c->loop_len].env_depth = c->env_depth;
  c->loop_len++;
}

void bc_pop_loop(struct bc_comp *c, uint32_t brk_t, uint32_t cnt_t) {
  struct bc_loop *lp;
  uint32_t i;
  if (c->loop_len == 0u) return;
  lp = &c->loops[--c->loop_len];
  for (i = 0u; i < lp->brk_len; ++i) bc_patch(c, lp->brk_pcs[i], brk_t);
  for (i = 0u; i < lp->cnt_len; ++i) bc_patch(c, lp->cnt_pcs[i], cnt_t);
}

void bc_emit_expr_pop(struct bc_comp *c, int depth) {
  uint32_t len = c->bc->code_len;
  bc_expr(c, 0, depth);
  if (!c->failed && c->bc->code_len > len &&
      c->max_jmp_target < c->bc->code_len - 1u &&
      c->bc->code[c->bc->code_len - 1u].op == OP_SET_LOC) {
    c->bc->code[c->bc->code_len - 1u].op = OP_SET_LOC_POP;
    bc_stk(c, -1);
  } else {
    bc_emit(c, OP_POP, 0u, 0u, 0u); bc_stk(c, -1);
  }
}

static void bc_stmt_switch(struct bc_comp *c, int depth) {
  struct j2_lx *lx = c->lx, scan;
  uint32_t case_jmp[32], ncases = 0u, def_jmp = 0u, has_def = 0u;
  uint32_t case_pc[32], def_pc = 0u, end_jmp, ci = 0u, k;
  int bd = 0;
  j2_lx_next(lx); /* consume 'switch' */
  if (lx->cur.k != TK_LP) { bc_fail(c); return; }
  j2_lx_next(lx);
  bc_expr(c, 0, depth + 1);
  if (lx->cur.k != TK_RP) { bc_fail(c); return; }
  j2_lx_next(lx);
  if (lx->cur.k != TK_LB) { bc_fail(c); return; }
  j2_lx_next(lx);
  scan = *lx;
  while (!c->failed && scan.cur.k != TK_EOF) {
    if (scan.cur.k == TK_LB) { bd++; j2_lx_next(&scan); continue; }
    if (scan.cur.k == TK_RB) { if (bd == 0) break; bd--; j2_lx_next(&scan); continue; }
    if (bd == 0 && j2_tk_kw(&scan.cur, "case")) {
      struct j2_lx save;
      j2_lx_next(&scan);
      if (ncases >= 32u) { bc_fail(c); return; }
      save = *lx; *lx = scan;
      bc_emit(c, OP_DUP, 0u, 0u, 0u); bc_stk(c, 1);
      bc_expr(c, 0, depth + 1);
      if (lx->cur.k != TK_COLON) { *lx = save; bc_fail(c); return; }
      j2_lx_next(lx);
      scan = *lx; *lx = save;
      bc_emit(c, OP_EEE, 0u, 0u, 0u); bc_stk(c, -1);
      case_jmp[ncases++] = bc_emit(c, OP_JMP_IF_TRUE, 0u, 0u, 0u);
      bc_stk(c, -1);
      continue;
    }
    if (bd == 0 && j2_tk_kw(&scan.cur, "default")) {
      j2_lx_next(&scan);
      if (scan.cur.k != TK_COLON || has_def) { bc_fail(c); return; }
      has_def = 1u; j2_lx_next(&scan);
      continue;
    }
    j2_lx_next(&scan);
  }
  def_jmp = bc_emit(c, OP_JMP, 0u, 0u, 0u);
  bc_stk(c, -1);
  bc_push_loop(c, 1, 0);
  while (!c->failed && lx->cur.k != TK_RB && lx->cur.k != TK_EOF) {
    if (j2_tk_kw(&lx->cur, "case")) {
      int pd = 0, kd = 0;
      j2_lx_next(lx);
      while (lx->cur.k != TK_EOF) {
        if (lx->cur.k == TK_LP) pd++;
        else if (lx->cur.k == TK_RP && pd > 0) pd--;
        else if (lx->cur.k == TK_LB) kd++;
        else if (lx->cur.k == TK_RB && kd > 0) kd--;
        else if (lx->cur.k == TK_COLON && pd == 0 && kd == 0) break;
        j2_lx_next(lx);
      }
      if (lx->cur.k != TK_COLON || ci >= ncases) { bc_fail(c); return; }
      j2_lx_next(lx);
      case_pc[ci++] = c->bc->code_len;
      continue;
    }
    if (j2_tk_kw(&lx->cur, "default")) {
      j2_lx_next(lx);
      if (lx->cur.k != TK_COLON) { bc_fail(c); return; }
      j2_lx_next(lx);
      def_pc = c->bc->code_len;
      continue;
    }
    bc_stmt(c, depth + 1);
  }
  if (lx->cur.k != TK_RB || ci != ncases) { bc_fail(c); return; }
  j2_lx_next(lx);
  end_jmp = bc_emit(c, OP_JMP, 0u, 0u, 0u);
  for (k = 0u; k < ncases; ++k) {
    bc_patch(c, case_jmp[k], c->bc->code_len);
    bc_emit(c, OP_POP, 0u, 0u, 0u);
    bc_emit(c, OP_JMP, 0u, 0u, case_pc[k]);
  }
  bc_patch(c, def_jmp, c->bc->code_len);
  bc_emit(c, OP_POP, 0u, 0u, 0u);
  if (has_def) bc_emit(c, OP_JMP, 0u, 0u, def_pc);
  bc_patch(c, end_jmp, c->bc->code_len);
  bc_pop_loop(c, c->bc->code_len, 0u);
}

static void bc_stmt_try(struct bc_comp *c, int depth) {
  struct j2_lx *lx = c->lx;
  struct j2_bc_try tr;
  uint32_t ti, after_try = 0u, after_catch = 0u;
  int has_catch = 0, has_finally = 0;
  struct j2_lx catch_lx, save_lx;
  const char *en = NULL; size_t el = 0u;
  memset(&tr, 0, sizeof(tr));
  if (c->try_depth >= BC_MAX_TRIES) { bc_fail(c); return; }
  j2_lx_next(lx); /* consume 'try' */
  if (lx->cur.k != TK_LB) { bc_fail(c); return; }
  tr.sp = (uint16_t)c->cur_stack;
  ti = bc_add_try(c, tr);
  bc_emit(c, OP_TRY_PUSH, 0u, 0u, ti);
  c->try_depth++;
  bc_stmt(c, depth + 1);
  if (j2_tk_kw(&lx->cur, "catch")) {
    has_catch = 1;
    j2_lx_next(lx);
    if (lx->cur.k == TK_LP) {
      j2_lx_next(lx);
      if (lx->cur.k == TK_ID) { en = lx->cur.p; el = lx->cur.len; j2_lx_next(lx); }
      if (lx->cur.k != TK_RP) { bc_fail(c); return; }
      j2_lx_next(lx);
    }
    if (lx->cur.k != TK_LB) { bc_fail(c); return; }
    catch_lx = *lx;
    j2_lx_skip_balanced(lx, TK_LB, TK_RB);
  }
  if (j2_tk_kw(&lx->cur, "finally")) has_finally = 1;
  if (!has_catch && !has_finally) { bc_fail(c); return; }
  if (has_finally) {
    bc_emit(c, OP_FIN_ENTER, 0u, 0u, 0u);
    after_try = bc_emit(c, OP_JMP, 0u, 0u, 0u);
  } else {
    bc_emit(c, OP_TRY_POP, 0u, 0u, 0u);
    after_try = bc_emit(c, OP_JMP, 0u, 0u, 0u);
  }
  c->bc->tries[ti].has_catch = (uint8_t)has_catch;
  c->bc->tries[ti].has_finally = (uint8_t)has_finally;
  if (has_catch) {
    uint8_t sd = c->scope_depth;
    c->bc->tries[ti].catch_pc = c->bc->code_len;
    save_lx = *lx; *lx = catch_lx;
    if (c->is_script || c->use_env) {
      if (c->env_depth >= BC_MAX_ENVS) { bc_fail(c); return; }
      bc_emit(c, OP_PUSH_ENV, 0u, 0u, 0u); c->env_depth++;
      if (en) {
        bc_emit(c, OP_CATCH_VAL, 0u, 0u, 0u); bc_stk(c, 1);
        bc_emit(c, OP_DEF_G, 0u, 0u, bc_add_str(c, en, el)); bc_stk(c, -1);
      }
      j2_lx_next(lx); /* '{' */
      while (!c->failed && lx->cur.k != TK_RB && lx->cur.k != TK_EOF)
        bc_stmt(c, depth + 1);
      if (lx->cur.k != TK_RB) { bc_fail(c); return; }
      j2_lx_next(lx);
      bc_emit(c, OP_POP_ENV, 0u, 0u, 0u); c->env_depth--;
    } else {
      c->scope_depth++;
      if (en) {
        int slot = bc_decl_loc(c, en, el, 0u, 0);
        if (slot >= 0) {
          bc_emit(c, OP_CATCH_VAL, 0u, 0u, 0u); bc_stk(c, 1);
          bc_emit(c, OP_SET_LOC_POP, 1u, (uint16_t)slot, 0u); bc_stk(c, -1);
        }
      }
      j2_lx_next(lx); /* '{' */
      while (!c->failed && lx->cur.k != TK_RB && lx->cur.k != TK_EOF)
        bc_stmt(c, depth + 1);
      if (lx->cur.k != TK_RB) { bc_fail(c); return; }
      j2_lx_next(lx);
      bc_pop_scope(c, sd);
    }
    *lx = save_lx;
    if (has_finally) {
      bc_emit(c, OP_FIN_ENTER, 0u, 0u, 0u);
      after_catch = bc_emit(c, OP_JMP, 0u, 0u, 0u);
      (void)after_catch;
    }
  }
  c->try_depth--;
  if (has_finally) {
    uint32_t fin_pc = c->bc->code_len;
    c->bc->tries[ti].finally_pc = fin_pc;
    bc_patch(c, after_try, fin_pc);
    if (has_catch) bc_patch(c, after_catch, fin_pc);
    j2_lx_next(lx); /* consume 'finally' */
    if (lx->cur.k != TK_LB) { bc_fail(c); return; }
    c->try_fin_depth++;
    bc_stmt(c, depth + 1);
    c->try_fin_depth--;
    bc_emit(c, OP_FIN_END, 0u, 0u, ti);
  } else {
    bc_patch(c, after_try, c->bc->code_len);
  }
}

void bc_stmt(struct bc_comp *c, int depth) {
  struct j2_lx *lx = c->lx;
  if (c->failed || depth > BC_MAX_DEPTH) { bc_fail(c); return; }
  c->has_last_pop = 0;
  if (lx->cur.k == TK_SEMI) { j2_lx_next(lx); return; }
  if (lx->cur.k == TK_LB) {
    uint8_t sd = c->scope_depth;
    int push_env = (c->use_env && c->env_depth < BC_MAX_ENVS);
    if (push_env) { bc_emit(c, OP_PUSH_ENV, 0u, 0u, 0u); c->env_depth++; }
    c->scope_depth++;
    j2_lx_next(lx);
    while (!c->failed && lx->cur.k != TK_RB && lx->cur.k != TK_EOF)
      bc_stmt(c, depth + 1);
    if (lx->cur.k != TK_RB) { bc_fail(c); return; }
    j2_lx_next(lx);
    bc_pop_scope(c, sd);
    if (push_env) { bc_emit(c, OP_POP_ENV, 0u, 0u, 0u); c->env_depth--; }
    return;
  }
  if (j2_tk_kw(&lx->cur, "async")) {
    struct j2_lx save = *lx;
    j2_lx_next(lx);
    if (j2_tk_kw(&lx->cur, "function")) {
      uint32_t ni = UINT32_MAX;
      j2_lx_next(lx);
      if (bc_emit_fn_lit(c, 1, 1, &ni) && ni != UINT32_MAX) {
        const struct j2_bc_str *ns = &c->bc->strs[ni];
        int slot = bc_decl_loc(c, c->bc->str_buf + ns->off, ns->len, 0u, 1);
        if (slot >= 0) bc_emit(c, OP_SET_LOC_POP, 1u, (uint16_t)slot, 0u);
        else bc_emit(c, OP_DEF_G, 2u, 0u, ni);
        bc_stk(c, -1);
      }
      return;
    }
    *lx = save;
  }
  if (j2_tk_kw(&lx->cur, "function")) {
    uint32_t ni = UINT32_MAX;
    j2_lx_next(lx);
    if (bc_emit_fn_lit(c, 0, 1, &ni) && ni != UINT32_MAX) {
      const struct j2_bc_str *ns = &c->bc->strs[ni];
      int slot = bc_decl_loc(c, c->bc->str_buf + ns->off, ns->len, 0u, 1);
      if (slot >= 0) bc_emit(c, OP_SET_LOC_POP, 1u, (uint16_t)slot, 0u);
      else bc_emit(c, OP_DEF_G, 2u, 0u, ni);
      bc_stk(c, -1);
    }
    return;
  }
  if (j2_tk_kw(&lx->cur, "class")) { (void)bc_emit_class(c, 1, depth + 1); return; }
  if (j2_tk_kw(&lx->cur, "let") || j2_tk_kw(&lx->cur, "var") || j2_tk_kw(&lx->cur, "const")) {
    int is_c = j2_tk_kw(&lx->cur, "const"), is_v = j2_tk_kw(&lx->cur, "var");
    j2_lx_next(lx);
    bc_var_decl(c, is_c, is_v, depth);
    return;
  }
  if (j2_tk_kw(&lx->cur, "return")) {
    if (c->is_script) { bc_fail(c); return; }
    j2_lx_next(lx);
    if (lx->cur.k == TK_SEMI || lx->cur.k == TK_RB || lx->cur.k == TK_EOF) {
      bc_emit(c, OP_RET_UNDEF, 0u, 0u, 0u);
    } else {
      bc_expr(c, 0, depth + 1);
      bc_emit(c, OP_RET, 0u, 0u, 0u); bc_stk(c, -1);
    }
    if (lx->cur.k == TK_SEMI) j2_lx_next(lx);
    return;
  }
  if (j2_tk_kw(&lx->cur, "throw")) {
    j2_lx_next(lx);
    bc_expr(c, 0, depth + 1);
    bc_emit(c, OP_THROW, 0u, 0u, 0u); bc_stk(c, -1);
    if (lx->cur.k == TK_SEMI) j2_lx_next(lx);
    return;
  }
  if (j2_tk_kw(&lx->cur, "try")) { bc_stmt_try(c, depth); return; }
  if (j2_tk_kw(&lx->cur, "switch")) { bc_stmt_switch(c, depth); return; }
  if (j2_tk_kw(&lx->cur, "if")) {
    uint32_t jf;
    j2_lx_next(lx);
    if (lx->cur.k != TK_LP) { bc_fail(c); return; }
    j2_lx_next(lx);
    bc_expr(c, 0, depth + 1);
    if (lx->cur.k != TK_RP) { bc_fail(c); return; }
    j2_lx_next(lx);
    jf = bc_emit(c, OP_JMP_IF_FALSE, 0u, 0u, 0u); bc_stk(c, -1);
    bc_stmt(c, depth + 1);
    if (j2_tk_kw(&lx->cur, "else")) {
      uint32_t je = bc_emit(c, OP_JMP, 0u, 0u, 0u);
      bc_patch(c, jf, c->bc->code_len);
      j2_lx_next(lx);
      bc_stmt(c, depth + 1);
      bc_patch(c, je, c->bc->code_len);
    } else {
      bc_patch(c, jf, c->bc->code_len);
    }
    return;
  }
  if (j2_tk_kw(&lx->cur, "while")) {
    uint32_t cp = c->bc->code_len, jf;
    j2_lx_next(lx);
    if (lx->cur.k != TK_LP) { bc_fail(c); return; }
    j2_lx_next(lx);
    bc_expr(c, 0, depth + 1);
    if (lx->cur.k != TK_RP) { bc_fail(c); return; }
    j2_lx_next(lx);
    jf = bc_emit(c, OP_JMP_IF_FALSE, 0u, 0u, 0u); bc_stk(c, -1);
    bc_push_loop(c, 0, 0);
    bc_stmt(c, depth + 1);
    bc_emit(c, OP_CHARGE, 0u, 0u, 0u);
    bc_emit(c, OP_JMP, 0u, 0u, cp);
    bc_patch(c, jf, c->bc->code_len);
    bc_pop_loop(c, c->bc->code_len, cp);
    return;
  }
  if (j2_tk_kw(&lx->cur, "do")) {
    uint32_t bp = c->bc->code_len, cp;
    j2_lx_next(lx);
    bc_push_loop(c, 0, 0);
    bc_stmt(c, depth + 1);
    cp = c->bc->code_len;
    if (!j2_tk_kw(&lx->cur, "while")) { bc_fail(c); return; }
    j2_lx_next(lx);
    if (lx->cur.k != TK_LP) { bc_fail(c); return; }
    j2_lx_next(lx);
    bc_expr(c, 0, depth + 1);
    if (lx->cur.k != TK_RP) { bc_fail(c); return; }
    j2_lx_next(lx);
    if (lx->cur.k == TK_SEMI) j2_lx_next(lx);
    bc_emit(c, OP_CHARGE, 0u, 0u, 0u);
    bc_emit(c, OP_JMP_IF_TRUE, 0u, 0u, bp); bc_stk(c, -1);
    bc_pop_loop(c, c->bc->code_len, cp);
    return;
  }
  if (j2_tk_kw(&lx->cur, "for")) {
    uint8_t sd = c->scope_depth;
    int push_env = (c->use_env && c->env_depth < BC_MAX_ENVS);
    uint32_t cp, jf = 0u, has_cond = 0u, up, jmp_body;
    struct j2_lx upd_lx, probe;
    int has_upd = 0;
    j2_lx_next(lx);
    if (lx->cur.k != TK_LP) { bc_fail(c); return; }
    j2_lx_next(lx);
    probe = *lx;
    if (j2_tk_kw(&probe.cur, "let") || j2_tk_kw(&probe.cur, "var") || j2_tk_kw(&probe.cur, "const"))
      j2_lx_next(&probe);
    if (probe.cur.k == TK_ID) {
      j2_lx_next(&probe);
      if (j2_tk_kw(&probe.cur, "in") || j2_tk_kw(&probe.cur, "of")) {
        bc_stmt_for_iter(c, depth);
        return;
      }
    }
    if (push_env) { bc_emit(c, OP_PUSH_ENV, 0u, 0u, 0u); c->env_depth++; }
    c->scope_depth++;
    if (j2_tk_kw(&lx->cur, "class")) { (void)bc_emit_class(c, 1, depth + 1); return; }
  if (j2_tk_kw(&lx->cur, "let") || j2_tk_kw(&lx->cur, "var") || j2_tk_kw(&lx->cur, "const")) {
      int is_c = j2_tk_kw(&lx->cur, "const"), is_v = j2_tk_kw(&lx->cur, "var");
      j2_lx_next(lx); bc_var_decl(c, is_c, is_v, depth + 1);
    } else if (lx->cur.k != TK_SEMI) {
      bc_emit_expr_pop(c, depth + 1);
      if (lx->cur.k != TK_SEMI) { bc_fail(c); return; }
      j2_lx_next(lx);
    } else j2_lx_next(lx);
    cp = c->bc->code_len;
    if (lx->cur.k != TK_SEMI) {
      has_cond = 1u;
      bc_expr(c, 0, depth + 1);
      jf = bc_emit(c, OP_JMP_IF_FALSE, 0u, 0u, 0u); bc_stk(c, -1);
    }
    if (lx->cur.k != TK_SEMI) { bc_fail(c); return; }
    j2_lx_next(lx);
    if (lx->cur.k != TK_RP) {
      int pd = 0;
      has_upd = 1; upd_lx = *lx;
      while (lx->cur.k != TK_EOF) {
        if (lx->cur.k == TK_LP) pd++;
        else if (lx->cur.k == TK_RP) { if (pd == 0) break; pd--; }
        j2_lx_next(lx);
      }
    }
    if (lx->cur.k != TK_RP) { bc_fail(c); return; }
    j2_lx_next(lx);
    jmp_body = bc_emit(c, OP_JMP, 0u, 0u, 0u);
    up = c->bc->code_len;
    if (has_upd) {
      struct j2_lx save = *lx;
      *lx = upd_lx;
      bc_emit_expr_pop(c, depth + 1);
      *lx = save;
    }
    bc_emit(c, OP_CHARGE, 0u, 0u, 0u);
    bc_emit(c, OP_JMP, 0u, 0u, cp);
    bc_patch(c, jmp_body, c->bc->code_len);
    bc_push_loop(c, 0, 0);
    bc_stmt(c, depth + 1);
    bc_emit(c, OP_JMP, 0u, 0u, up);
    if (has_cond) bc_patch(c, jf, c->bc->code_len);
    bc_pop_loop(c, c->bc->code_len, up);
    bc_pop_scope(c, sd);
    if (push_env) { bc_emit(c, OP_POP_ENV, 0u, 0u, 0u); c->env_depth--; }
    return;
  }
  if (j2_tk_kw(&lx->cur, "break") || j2_tk_kw(&lx->cur, "continue")) {
    int is_brk = j2_tk_kw(&lx->cur, "break"), idx;
    struct bc_loop *lp;
    j2_lx_next(lx);
    if (lx->cur.k == TK_ID || c->loop_len == 0u) { bc_fail(c); return; }
    if (lx->cur.k == TK_SEMI) j2_lx_next(lx);
    idx = (int)c->loop_len - 1;
    if (!is_brk) {
      while (idx >= 0 && c->loops[idx].is_switch) idx--;
      if (idx < 0) { bc_fail(c); return; }
    }
    lp = &c->loops[idx];
    if (c->try_depth > lp->try_depth || c->env_depth > lp->env_depth ||
        c->iter_depth > lp->iter_depth) {
      bc_fail(c); return; /* crossing try/env/nested-iter boundary falls back cleanly */
    }
    if (is_brk) {
      if (lp->is_iter) bc_emit(c, OP_ITER_POP, 0u, 0u, 0u);
      if (lp->brk_len >= BC_MAX_PATCH) { bc_fail(c); return; }
      lp->brk_pcs[lp->brk_len++] = bc_emit(c, OP_JMP, 0u, 0u, 0u);
    } else {
      if (lp->cnt_len >= BC_MAX_PATCH) { bc_fail(c); return; }
      lp->cnt_pcs[lp->cnt_len++] = bc_emit(c, OP_JMP, 0u, 0u, 0u);
    }
    return;
  }
  if (j2_tk_kw(&lx->cur, "with")) {
    bc_fail(c); return;
  }
  bc_emit_expr_pop(c, depth + 1);
  if (depth == 0 && !c->failed && c->bc->code_len > 0u &&
      c->bc->code[c->bc->code_len - 1u].op == OP_POP) {
    c->last_pop_pc = c->bc->code_len - 1u;
    c->has_last_pop = 1;
  }
  if (lx->cur.k == TK_SEMI) j2_lx_next(lx);
}
