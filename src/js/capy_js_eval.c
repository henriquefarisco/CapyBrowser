#include "capy_js_internal.h"

struct capy_js_var *capy_js_find_var(struct capy_js_vm *vm, const char *name,
                                     size_t len) {
  size_t i = vm->var_count;
  while (i > 0) {
    struct capy_js_var *v = &vm->vars[--i];
    if (capy_js_mem_eq(v->name, capy_js_cstr_len(v->name), name, len)) return v;
  }
  return NULL;
}

struct capy_js_var *capy_js_declare_var(struct capy_js_vm *vm, const char *name,
                                        size_t len, int is_const,
                                        const struct capy_js_val *init) {
  size_t i = vm->var_count;
  struct capy_js_var *slot;
  while (i > 0) {
    struct capy_js_var *existing = &vm->vars[--i];
    if (existing->scope_depth < vm->scope_depth) break;
    if (capy_js_mem_eq(existing->name, capy_js_cstr_len(existing->name), name,
                       len)) {
      if (existing->is_const) {
        capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
        return NULL;
      }
      existing->is_const = is_const;
      existing->val = *init;
      return existing;
    }
  }
  if (vm->var_count >= vm->var_cap) {
    capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    return NULL;
  }
  slot = &vm->vars[vm->var_count++];
  capy_js_copy_cstr(slot->name, sizeof(slot->name), name, len);
  slot->scope_depth = vm->scope_depth;
  slot->is_const = is_const;
  slot->val = *init;
  return slot;
}

int capy_js_find_func_idx(struct capy_js_vm *vm, const char *name, size_t len) {
  size_t i;
  if (len == 0) return -1;
  for (i = vm->func_count; i > 0; i--) {
    struct capy_js_func *f = &vm->funcs[i - 1u];
    if (capy_js_mem_eq(f->name, capy_js_cstr_len(f->name), name, len)) {
      return (int)(i - 1u);
    }
  }
  return -1;
}

int capy_js_expect(struct capy_js_vm *vm, enum capy_js_tok_kind k) {
  if (vm->cur.kind != k) {
    capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
    return 0;
  }
  capy_js_lex_next(vm);
  return 1;
}

static void skip_parens(struct capy_js_vm *vm) {
  int depth = 1;
  if (!capy_js_expect(vm, TOK_LPAREN)) return;
  while (depth > 0 && vm->cur.kind != TOK_EOF && vm->cur.kind != TOK_ERROR) {
    if (capy_js_charge_step(vm) != CAPY_JS_OK) return;
    if (vm->cur.kind == TOK_LPAREN) depth++;
    else if (vm->cur.kind == TOK_RPAREN) depth--;
    capy_js_lex_next(vm);
  }
  if (depth != 0 || vm->cur.kind == TOK_ERROR) {
    capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
  }
}

static void skip_braces(struct capy_js_vm *vm) {
  int depth = 1;
  if (!capy_js_expect(vm, TOK_LBRACE)) return;
  while (depth > 0 && vm->cur.kind != TOK_EOF && vm->cur.kind != TOK_ERROR) {
    if (capy_js_charge_step(vm) != CAPY_JS_OK) return;
    if (vm->cur.kind == TOK_LBRACE) depth++;
    else if (vm->cur.kind == TOK_RBRACE) depth--;
    capy_js_lex_next(vm);
  }
  if (depth != 0 || vm->cur.kind == TOK_ERROR) {
    capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
  }
}

void capy_js_skip_stmt(struct capy_js_vm *vm) {
  int bdepth = 0, pdepth = 0;
  if (vm->error != CAPY_JS_OK) return;
  if (capy_js_charge_step(vm) != CAPY_JS_OK) return;
  if (vm->cur.kind == TOK_LBRACE) {
    skip_braces(vm);
    return;
  }
  if (vm->cur.kind == TOK_KW_IF) {
    capy_js_lex_next(vm);
    skip_parens(vm);
    capy_js_skip_stmt(vm);
    if (vm->error == CAPY_JS_OK && vm->cur.kind == TOK_KW_ELSE) {
      capy_js_lex_next(vm);
      capy_js_skip_stmt(vm);
    }
    return;
  }
  if (vm->cur.kind == TOK_KW_WHILE || vm->cur.kind == TOK_KW_FOR) {
    capy_js_lex_next(vm);
    skip_parens(vm);
    capy_js_skip_stmt(vm);
    return;
  }
  if (vm->cur.kind == TOK_KW_DO) {
    capy_js_lex_next(vm);
    capy_js_skip_stmt(vm);
    if (vm->error == CAPY_JS_OK && vm->cur.kind == TOK_KW_WHILE) {
      capy_js_lex_next(vm);
      skip_parens(vm);
      if (vm->cur.kind == TOK_SEMI) capy_js_lex_next(vm);
    }
    return;
  }
  if (vm->cur.kind == TOK_KW_SWITCH) {
    capy_js_lex_next(vm);
    skip_parens(vm);
    skip_braces(vm);
    return;
  }
  while (vm->cur.kind != TOK_EOF && vm->cur.kind != TOK_ERROR) {
    if (capy_js_charge_step(vm) != CAPY_JS_OK) return;
    if (bdepth == 0 && pdepth == 0 &&
        (vm->cur.kind == TOK_SEMI || vm->cur.kind == TOK_RBRACE)) {
      break;
    }
    if (vm->cur.kind == TOK_LBRACE) bdepth++;
    else if (vm->cur.kind == TOK_RBRACE && bdepth > 0) bdepth--;
    else if (vm->cur.kind == TOK_LPAREN) pdepth++;
    else if (vm->cur.kind == TOK_RPAREN && pdepth > 0) pdepth--;
    capy_js_lex_next(vm);
    if (bdepth == 0 && pdepth == 0 && vm->cur.had_newline &&
        vm->cur.kind != TOK_SEMI) {
      return;
    }
  }
  if (vm->cur.kind == TOK_ERROR) capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
  if (vm->cur.kind == TOK_SEMI) capy_js_lex_next(vm);
}

int capy_js_parse_func_literal(
    struct capy_js_vm *vm, int exec, const char *opt_name, size_t opt_len,
    char params[CAPY_JS_MAX_PARAMS][CAPY_JS_IDENT_MAX + 1u], size_t pcount,
    int is_arrow, struct capy_js_val *out) {
  size_t body_pos = vm->cur.start;
  int is_expr = 0;
  size_t idx = 0;
  if (is_arrow && vm->cur.kind != TOK_LBRACE) {
    struct capy_js_val dummy;
    is_expr = 1;
    if (capy_js_eval_expr(vm, 0, &dummy) != CAPY_JS_OK) return vm->error;
  } else {
    if (vm->cur.kind != TOK_LBRACE) return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
    capy_js_skip_stmt(vm);
    if (vm->error != CAPY_JS_OK) return vm->error;
  }
  if (!exec) {
    capy_js_val_undef(out);
    return CAPY_JS_OK;
  }
  if (vm->func_count >= vm->func_cap) {
    return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
  }
  idx = vm->func_count++;
  {
    struct capy_js_func *fn = &vm->funcs[idx];
    size_t i;
    if (opt_name && opt_len > 0) {
      capy_js_copy_cstr(fn->name, sizeof(fn->name), opt_name, opt_len);
    } else {
      fn->name[0] = '\0';
    }
    fn->param_count = pcount;
    for (i = 0; i < pcount; i++) {
      capy_js_copy_cstr(fn->params[i], sizeof(fn->params[0]), params[i],
                        capy_js_cstr_len(params[i]));
    }
    fn->src_off = vm->src_off;
    fn->src_len = vm->src_len;
    fn->body_pos = body_pos;
    fn->is_expr_body = is_expr;
  }
  out->kind = CAPY_JSV_FUNC;
  out->u.idx = idx;
  return CAPY_JS_OK;
}

int capy_js_call_func_idx(struct capy_js_vm *vm, size_t func_idx,
                          const struct capy_js_val *args, size_t argc,
                          struct capy_js_val *out) {
  uint32_t max_depth = vm->policy->budget.max_call_depth;
  const char *saved_src = vm->src;
  size_t saved_src_len = vm->src_len;
  size_t saved_src_off = vm->src_off;
  size_t resume_pos = vm->cur.start;
  size_t saved_vars = vm->var_count;
  uint32_t saved_scope = vm->scope_depth;
  struct capy_js_func fn_copy;
  size_t i;

  capy_js_val_undef(out);
  if (func_idx >= vm->func_count) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
  fn_copy = vm->funcs[func_idx];
  if (max_depth == 0) max_depth = CAPY_JS_DEFAULT_MAX_CALL_DEPTH;
  if (vm->depth >= max_depth) {
    return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_DEPTH);
  }
  vm->depth++;
  if (vm->depth > vm->report->max_depth_reached) {
    vm->report->max_depth_reached = vm->depth;
  }
  vm->scope_depth = saved_scope + 1u;
  for (i = 0; i < fn_copy.param_count; i++) {
    struct capy_js_val pv;
    if (i < argc) pv = args[i];
    else capy_js_val_undef(&pv);
    capy_js_declare_var(vm, fn_copy.params[i],
                        capy_js_cstr_len(fn_copy.params[i]), 0, &pv);
    if (vm->error != CAPY_JS_OK) break;
  }
  if (vm->error == CAPY_JS_OK) {
    if (vm->rt) {
      vm->src = vm->rt->script_buf + fn_copy.src_off;
      vm->src_len = fn_copy.src_len;
      vm->src_off = fn_copy.src_off;
    }
    capy_js_lex_seek(vm, fn_copy.body_pos);
    if (fn_copy.is_expr_body) {
      capy_js_eval_expr(vm, 1, &vm->return_val);
    } else {
      capy_js_exec_stmt(vm);
    }
  }
  *out = vm->return_val;
  capy_js_val_undef(&vm->return_val);
  vm->flow = FLOW_NONE;
  vm->var_count = saved_vars;
  vm->scope_depth = saved_scope;
  vm->depth--;
  vm->src = saved_src;
  vm->src_len = saved_src_len;
  vm->src_off = saved_src_off;
  if (vm->error == CAPY_JS_OK && saved_src) capy_js_lex_seek(vm, resume_pos);
  return vm->error;
}

static void exec_var_decl(struct capy_js_vm *vm, int is_const) {
  capy_js_lex_next(vm);
  for (;;) {
    char name[CAPY_JS_IDENT_MAX + 1u];
    size_t nlen;
    struct capy_js_val init;
    if (vm->cur.kind != TOK_IDENT) {
      capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
      return;
    }
    nlen = vm->cur.len;
    capy_js_copy_cstr(name, sizeof(name), vm->cur.text, nlen);
    if (capy_js_bridge_is_blocked_ident(vm, name, nlen)) {
      if (vm->report) vm->report->sandbox_violations++;
      capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
      return;
    }
    capy_js_lex_next(vm);
    capy_js_val_undef(&init);
    if (vm->cur.kind == TOK_ASSIGN) {
      capy_js_lex_next(vm);
      if (capy_js_eval_expr(vm, 1, &init) != CAPY_JS_OK) return;
    }
    if (!capy_js_declare_var(vm, name, nlen, is_const, &init)) return;
    if (vm->cur.kind == TOK_COMMA) {
      capy_js_lex_next(vm);
      continue;
    }
    break;
  }
}

static void exec_for(struct capy_js_vm *vm) {
  size_t saved_vars = vm->var_count;
  uint32_t saved_scope = vm->scope_depth;
  size_t cond_pos, post_pos, body_pos;
  int has_cond = 0, has_post = 0;
  struct capy_js_val cond_v;
  capy_js_lex_next(vm);
  if (!capy_js_expect(vm, TOK_LPAREN)) return;
  vm->scope_depth++;
  if (vm->cur.kind == TOK_KW_LET || vm->cur.kind == TOK_KW_CONST ||
      vm->cur.kind == TOK_KW_VAR) {
    exec_var_decl(vm, vm->cur.kind == TOK_KW_CONST);
  } else if (vm->cur.kind != TOK_SEMI) {
    capy_js_eval_expr(vm, 1, &cond_v);
  }
  if (vm->error == CAPY_JS_OK) capy_js_expect(vm, TOK_SEMI);
  if (vm->error != CAPY_JS_OK) goto out;
  cond_pos = vm->cur.start;
  if (vm->cur.kind != TOK_SEMI) {
    has_cond = 1;
    capy_js_eval_expr(vm, 1, &cond_v);
  }
  if (vm->error == CAPY_JS_OK) capy_js_expect(vm, TOK_SEMI);
  if (vm->error != CAPY_JS_OK) goto out;
  post_pos = vm->cur.start;
  if (vm->cur.kind != TOK_RPAREN) {
    int pdepth = 0;
    has_post = 1;
    while (vm->cur.kind != TOK_EOF && vm->cur.kind != TOK_ERROR) {
      if (vm->cur.kind == TOK_LPAREN) pdepth++;
      else if (vm->cur.kind == TOK_RPAREN) {
        if (pdepth == 0) break;
        pdepth--;
      }
      capy_js_lex_next(vm);
    }
  }
  if (!capy_js_expect(vm, TOK_RPAREN)) goto out;
  body_pos = vm->cur.start;
  for (;;) {
    if (capy_js_charge_step(vm) != CAPY_JS_OK) goto out;
    if (has_cond && !capy_js_to_bool(&cond_v)) {
      capy_js_lex_seek(vm, body_pos);
      capy_js_skip_stmt(vm);
      break;
    }
    capy_js_lex_seek(vm, body_pos);
    capy_js_exec_stmt(vm);
    if (vm->error != CAPY_JS_OK || vm->flow == FLOW_RETURN) goto out;
    if (vm->flow == FLOW_BREAK) {
      vm->flow = FLOW_NONE;
      capy_js_lex_seek(vm, body_pos);
      capy_js_skip_stmt(vm);
      break;
    }
    if (vm->flow == FLOW_CONTINUE) vm->flow = FLOW_NONE;
    if (has_post) {
      capy_js_lex_seek(vm, post_pos);
      capy_js_eval_expr(vm, 1, &cond_v);
      if (vm->error != CAPY_JS_OK) goto out;
    }
    if (has_cond) {
      capy_js_lex_seek(vm, cond_pos);
      capy_js_eval_expr(vm, 1, &cond_v);
      if (vm->error != CAPY_JS_OK) goto out;
    }
  }
out:
  vm->var_count = saved_vars;
  vm->scope_depth = saved_scope;
}

static void exec_switch(struct capy_js_vm *vm) {
  struct capy_js_val disc;
  int matched = 0;
  int has_default = 0;
  size_t default_pos = 0;
  size_t end_pos = 0;

  capy_js_lex_next(vm);
  if (!capy_js_expect(vm, TOK_LPAREN)) return;
  if (capy_js_eval_expr(vm, 1, &disc) != CAPY_JS_OK) return;
  if (!capy_js_expect(vm, TOK_RPAREN)) return;
  if (!capy_js_expect(vm, TOK_LBRACE)) return;

  while (vm->cur.kind != TOK_RBRACE && vm->cur.kind != TOK_EOF &&
         vm->error == CAPY_JS_OK) {
    if (capy_js_charge_step(vm) != CAPY_JS_OK) return;
    if (vm->cur.kind == TOK_KW_CASE) {
      struct capy_js_val cv;
      capy_js_lex_next(vm);
      if (capy_js_eval_expr(vm, 1, &cv) != CAPY_JS_OK) return;
      if (!capy_js_expect(vm, TOK_COLON)) return;
      if (!matched && capy_js_val_strict_eq(vm, &disc, &cv)) matched = 1;
    } else if (vm->cur.kind == TOK_KW_DEFAULT) {
      capy_js_lex_next(vm);
      if (!capy_js_expect(vm, TOK_COLON)) return;
      if (!matched) {
        has_default = 1;
        default_pos = vm->cur.start;
      }
    } else if (matched) {
      capy_js_exec_stmt(vm);
      if (vm->error != CAPY_JS_OK || vm->flow == FLOW_RETURN) return;
      if (vm->flow == FLOW_BREAK) {
        int bdepth = 1;
        vm->flow = FLOW_NONE;
        while (bdepth > 0 && vm->cur.kind != TOK_EOF) {
          if (vm->cur.kind == TOK_LBRACE) bdepth++;
          else if (vm->cur.kind == TOK_RBRACE) bdepth--;
          capy_js_lex_next(vm);
        }
        return;
      }
    } else {
      capy_js_skip_stmt(vm);
    }
  }
  end_pos = vm->cur.start;
  if (!matched && has_default && vm->error == CAPY_JS_OK) {
    capy_js_lex_seek(vm, default_pos);
    while (vm->cur.kind != TOK_RBRACE && vm->cur.kind != TOK_EOF &&
           vm->error == CAPY_JS_OK) {
      if (vm->cur.kind == TOK_KW_CASE) {
        struct capy_js_val cv;
        capy_js_lex_next(vm);
        if (capy_js_eval_expr(vm, 0, &cv) != CAPY_JS_OK) return;
        if (!capy_js_expect(vm, TOK_COLON)) return;
        continue;
      }
      capy_js_exec_stmt(vm);
      if (vm->error != CAPY_JS_OK || vm->flow == FLOW_RETURN) return;
      if (vm->flow == FLOW_BREAK) {
        vm->flow = FLOW_NONE;
        break;
      }
    }
    capy_js_lex_seek(vm, end_pos);
  }
  if (vm->error == CAPY_JS_OK) capy_js_expect(vm, TOK_RBRACE);
}

static void exec_func_decl(struct capy_js_vm *vm) {
  struct capy_js_func *fn;
  int existing;
  capy_js_lex_next(vm);
  if (vm->cur.kind != TOK_IDENT) {
    capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
    return;
  }
  if (capy_js_bridge_is_blocked_ident(vm, vm->cur.text, vm->cur.len)) {
    if (vm->report) vm->report->sandbox_violations++;
    capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
    return;
  }
  existing = capy_js_find_func_idx(vm, vm->cur.text, vm->cur.len);
  if (existing >= 0) {
    fn = &vm->funcs[existing];
  } else {
    if (vm->func_count >= vm->func_cap) {
      capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
      return;
    }
    fn = &vm->funcs[vm->func_count++];
    capy_js_copy_cstr(fn->name, sizeof(fn->name), vm->cur.text, vm->cur.len);
  }
  fn->param_count = 0;
  capy_js_lex_next(vm);
  if (!capy_js_expect(vm, TOK_LPAREN)) return;
  while (vm->cur.kind == TOK_IDENT) {
    if (fn->param_count >= CAPY_JS_MAX_PARAMS) {
      capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
      return;
    }
    capy_js_copy_cstr(fn->params[fn->param_count++], sizeof(fn->params[0]),
                      vm->cur.text, vm->cur.len);
    capy_js_lex_next(vm);
    if (vm->cur.kind == TOK_COMMA) capy_js_lex_next(vm);
    else break;
  }
  if (!capy_js_expect(vm, TOK_RPAREN) || vm->cur.kind != TOK_LBRACE) {
    capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
    return;
  }
  fn->src_off = vm->src_off;
  fn->src_len = vm->src_len;
  fn->body_pos = vm->cur.start;
  fn->is_expr_body = 0;
  capy_js_skip_stmt(vm);
}

void capy_js_exec_stmt(struct capy_js_vm *vm) {
  if (vm->error != CAPY_JS_OK || vm->flow != FLOW_NONE) return;
  if (vm->expr_depth >= 64u) {
    capy_js_fail(vm, CAPY_JS_ERR_BUDGET_DEPTH);
    return;
  }
  if (capy_js_charge_step(vm) != CAPY_JS_OK) return;
  vm->expr_depth++;
  switch (vm->cur.kind) {
    case TOK_EOF:
    case TOK_SEMI:
      if (vm->cur.kind == TOK_SEMI) capy_js_lex_next(vm);
      break;
    case TOK_ERROR:
      capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
      break;
    case TOK_LBRACE: {
      size_t saved = vm->var_count;
      vm->scope_depth++;
      capy_js_lex_next(vm);
      while (vm->cur.kind != TOK_RBRACE && vm->cur.kind != TOK_EOF &&
             vm->error == CAPY_JS_OK && vm->flow == FLOW_NONE) {
        capy_js_exec_stmt(vm);
      }
      if (vm->error == CAPY_JS_OK && vm->flow != FLOW_NONE) {
        int depth = 1;
        while (depth > 0 && vm->cur.kind != TOK_EOF) {
          if (vm->cur.kind == TOK_LBRACE) depth++;
          else if (vm->cur.kind == TOK_RBRACE) depth--;
          capy_js_lex_next(vm);
        }
      } else if (vm->error == CAPY_JS_OK) {
        capy_js_expect(vm, TOK_RBRACE);
      }
      vm->var_count = saved;
      vm->scope_depth--;
      break;
    }
    case TOK_KW_LET:
    case TOK_KW_CONST:
    case TOK_KW_VAR:
      exec_var_decl(vm, vm->cur.kind == TOK_KW_CONST);
      if (vm->cur.kind == TOK_SEMI) capy_js_lex_next(vm);
      break;
    case TOK_KW_IF: {
      struct capy_js_val cond;
      capy_js_lex_next(vm);
      if (!capy_js_expect(vm, TOK_LPAREN)) break;
      if (capy_js_eval_expr(vm, 1, &cond) != CAPY_JS_OK) break;
      if (!capy_js_expect(vm, TOK_RPAREN)) break;
      if (capy_js_to_bool(&cond)) {
        capy_js_exec_stmt(vm);
        if (vm->error == CAPY_JS_OK && vm->cur.kind == TOK_KW_ELSE) {
          capy_js_lex_next(vm);
          capy_js_skip_stmt(vm);
        }
      } else {
        capy_js_skip_stmt(vm);
        if (vm->error == CAPY_JS_OK && vm->cur.kind == TOK_KW_ELSE) {
          capy_js_lex_next(vm);
          capy_js_exec_stmt(vm);
        }
      }
      break;
    }
    case TOK_KW_WHILE: {
      size_t cond_pos, body_pos;
      struct capy_js_val cond;
      capy_js_lex_next(vm);
      if (!capy_js_expect(vm, TOK_LPAREN)) break;
      cond_pos = vm->cur.start;
      for (;;) {
        if (capy_js_charge_step(vm) != CAPY_JS_OK) break;
        capy_js_lex_seek(vm, cond_pos);
        if (capy_js_eval_expr(vm, 1, &cond) != CAPY_JS_OK) break;
        if (!capy_js_expect(vm, TOK_RPAREN)) break;
        body_pos = vm->cur.start;
        if (!capy_js_to_bool(&cond)) { capy_js_skip_stmt(vm); break; }
        capy_js_exec_stmt(vm);
        if (vm->error != CAPY_JS_OK || vm->flow == FLOW_RETURN) break;
        if (vm->flow == FLOW_BREAK) {
          vm->flow = FLOW_NONE;
          capy_js_lex_seek(vm, body_pos);
          capy_js_skip_stmt(vm);
          break;
        }
        if (vm->flow == FLOW_CONTINUE) vm->flow = FLOW_NONE;
      }
      break;
    }
    case TOK_KW_DO: {
      size_t body_pos;
      struct capy_js_val cond;
      capy_js_lex_next(vm);
      body_pos = vm->cur.start;
      for (;;) {
        if (capy_js_charge_step(vm) != CAPY_JS_OK) break;
        capy_js_lex_seek(vm, body_pos);
        capy_js_exec_stmt(vm);
        if (vm->error != CAPY_JS_OK || vm->flow == FLOW_RETURN) break;
        if (vm->flow == FLOW_BREAK) {
          vm->flow = FLOW_NONE;
          capy_js_lex_seek(vm, body_pos);
          capy_js_skip_stmt(vm);
          if (vm->error == CAPY_JS_OK && capy_js_expect(vm, TOK_KW_WHILE)) {
            skip_parens(vm);
            if (vm->cur.kind == TOK_SEMI) capy_js_lex_next(vm);
          }
          break;
        }
        if (vm->flow == FLOW_CONTINUE) {
          vm->flow = FLOW_NONE;
          capy_js_lex_seek(vm, body_pos);
          capy_js_skip_stmt(vm);
        }
        if (!capy_js_expect(vm, TOK_KW_WHILE)) break;
        if (!capy_js_expect(vm, TOK_LPAREN)) break;
        if (capy_js_eval_expr(vm, 1, &cond) != CAPY_JS_OK) break;
        if (!capy_js_expect(vm, TOK_RPAREN)) break;
        if (vm->cur.kind == TOK_SEMI) capy_js_lex_next(vm);
        if (!capy_js_to_bool(&cond)) break;
      }
      break;
    }
    case TOK_KW_FOR: exec_for(vm); break;
    case TOK_KW_SWITCH: exec_switch(vm); break;
    case TOK_KW_FUNCTION: exec_func_decl(vm); break;
    case TOK_KW_RETURN:
      capy_js_lex_next(vm);
      capy_js_val_undef(&vm->return_val);
      if (vm->cur.kind != TOK_SEMI && vm->cur.kind != TOK_RBRACE &&
          vm->cur.kind != TOK_EOF && !vm->cur.had_newline) {
        if (capy_js_eval_expr(vm, 1, &vm->return_val) != CAPY_JS_OK) break;
      }
      if (vm->cur.kind == TOK_SEMI) capy_js_lex_next(vm);
      vm->flow = FLOW_RETURN;
      break;
    case TOK_KW_BREAK:
      capy_js_lex_next(vm);
      if (vm->cur.kind == TOK_SEMI) capy_js_lex_next(vm);
      vm->flow = FLOW_BREAK;
      break;
    case TOK_KW_CONTINUE:
      capy_js_lex_next(vm);
      if (vm->cur.kind == TOK_SEMI) capy_js_lex_next(vm);
      vm->flow = FLOW_CONTINUE;
      break;
    default: {
      struct capy_js_val tmp;
      if (capy_js_eval_expr(vm, 1, &tmp) != CAPY_JS_OK) break;
      if (vm->cur.kind == TOK_SEMI) capy_js_lex_next(vm);
      else if (vm->cur.kind != TOK_RBRACE && vm->cur.kind != TOK_EOF &&
               !vm->cur.had_newline) {
        capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
      }
      break;
    }
  }
  vm->expr_depth--;
}

struct capy_js_oneshot_arena {
  char strings[CAPY_JS_STR_ARENA_CAP];
  struct capy_js_var vars[CAPY_JS_OS_MAX_VARS];
  struct capy_js_func funcs[CAPY_JS_OS_MAX_FUNCS];
  struct capy_js_array_hdr arrays[CAPY_JS_OS_MAX_ARRAYS];
  struct capy_js_val array_elems[CAPY_JS_OS_MAX_ARRAYS * CAPY_JS_OS_ARRAY_CAP];
  struct capy_js_object_hdr objects[CAPY_JS_OS_MAX_OBJECTS];
  struct capy_js_prop obj_props[CAPY_JS_OS_MAX_OBJECTS * CAPY_JS_OS_OBJ_PROPS];
};

int capy_js_eval_with_report(struct capy_dom_doc *doc, const char *script,
                             size_t script_len,
                             const struct capy_js_policy *policy,
                             struct capy_js_report *report) {
  struct capy_js_oneshot_arena arena;
  struct capy_js_vm vm;
  size_t i;
  uint8_t *raw;
  if (!doc || !script || !policy || !report) return CAPY_JS_ERR_INVALID;
  if (script_len > CAPY_JS_MAX_SCRIPT_BYTES) return CAPY_JS_ERR_BUDGET_MEMORY;
  raw = (uint8_t *)&vm;
  for (i = 0; i < sizeof(vm); i++) raw[i] = 0;
  for (i = 0; i < CAPY_JS_OS_MAX_ARRAYS; i++) arena.arrays[i].in_use = 0;
  for (i = 0; i < CAPY_JS_OS_MAX_OBJECTS; i++) arena.objects[i].in_use = 0;
  vm.doc = doc;
  vm.policy = policy;
  vm.report = report;
  vm.rt = NULL;
  vm.src = script;
  vm.src_len = script_len;
  vm.strings = arena.strings;
  vm.str_cap = CAPY_JS_STR_ARENA_CAP;
  vm.max_str_bytes = policy->budget.max_string_bytes;
  if (vm.max_str_bytes == 0 || vm.max_str_bytes > CAPY_JS_STR_ARENA_CAP) {
    vm.max_str_bytes = CAPY_JS_STR_ARENA_CAP;
  }
  vm.vars = arena.vars;
  vm.var_cap = CAPY_JS_OS_MAX_VARS;
  vm.funcs = arena.funcs;
  vm.func_cap = CAPY_JS_OS_MAX_FUNCS;
  vm.arrays = arena.arrays;
  vm.array_elems = arena.array_elems;
  vm.array_cap = CAPY_JS_OS_MAX_ARRAYS;
  vm.array_elem_cap = CAPY_JS_OS_ARRAY_CAP;
  vm.objects = arena.objects;
  vm.obj_props = arena.obj_props;
  vm.object_cap = CAPY_JS_OS_MAX_OBJECTS;
  vm.obj_prop_cap = CAPY_JS_OS_OBJ_PROPS;
  vm.prng_state = 0x13579BDFu;
  capy_js_lex_seek(&vm, 0u);
  while (vm.error == CAPY_JS_OK && vm.cur.kind != TOK_EOF &&
         vm.flow == FLOW_NONE) {
    capy_js_exec_stmt(&vm);
  }
  if (vm.error == CAPY_JS_OK && vm.flow != FLOW_NONE) {
    vm.error = CAPY_JS_ERR_SYNTAX;
  }
  return vm.error;
}

int capy_js_eval(struct capy_dom_doc *doc, const char *script,
                 size_t script_len, const struct capy_js_policy *policy,
                 struct capy_js_report *report) {
  struct capy_js_report local_report;
  struct capy_js_report *out = report ? report : &local_report;
  capy_js_report_reset(out, policy);
  if (!doc || !script || !policy) {
    out->status = CAPY_JS_ERR_INVALID;
    return out->status;
  }
  if (policy->bridge_abi_version != CAPY_JS_DOM_BRIDGE_ABI_VERSION) {
    out->status = CAPY_JS_ERR_ABI_MISMATCH;
    return out->status;
  }
  if (!policy->enabled) {
    out->status = CAPY_JS_ERR_DISABLED;
    return out->status;
  }
  out->scripts_found = 1u;
  out->scripts_executed = 1u;
  out->status = capy_js_eval_with_report(doc, script, script_len, policy, out);
  if (out->status != CAPY_JS_OK) out->scripts_failed = 1u;
  return out->status;
}
