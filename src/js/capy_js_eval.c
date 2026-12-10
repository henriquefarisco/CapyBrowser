#include "capy_js_internal.h"

enum capy_js_lval_kind {
  LVAL_NONE = 0,
  LVAL_VAR,
  LVAL_PROP
};

struct capy_js_lval {
  enum capy_js_lval_kind kind;
  char name[CAPY_JS_IDENT_MAX + 1u];
  size_t name_len;
  struct capy_js_val obj;
};

static int eval_expr(struct capy_js_vm *vm, int exec, struct capy_js_val *out);
static void exec_stmt(struct capy_js_vm *vm);

static void val_undef(struct capy_js_val *v) {
  v->kind = VAL_UNDEFINED;
  v->num = 0;
  v->off = 0;
  v->len = 0;
  v->node_idx = CAPY_DOM_NONE;
}

static struct capy_js_var *vm_find_var(struct capy_js_vm *vm, const char *name,
                                       size_t len) {
  size_t i = vm->var_count;
  while (i > 0) {
    struct capy_js_var *v = &vm->vars[--i];
    if (capy_js_mem_eq(v->name, capy_js_cstr_len(v->name), name, len)) return v;
  }
  return NULL;
}

static struct capy_js_var *vm_declare_var(struct capy_js_vm *vm,
                                          const char *name, size_t len,
                                          int is_const,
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
  if (vm->var_count >= CAPY_JS_MAX_VARS) {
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

static struct capy_js_func *vm_find_func(struct capy_js_vm *vm,
                                         const char *name, size_t len) {
  size_t i;
  for (i = 0; i < vm->func_count; i++) {
    struct capy_js_func *f = &vm->funcs[i];
    if (capy_js_mem_eq(f->name, capy_js_cstr_len(f->name), name, len)) return f;
  }
  return NULL;
}

static int expect(struct capy_js_vm *vm, enum capy_js_tok_kind k) {
  if (vm->cur.kind != k) {
    capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
    return 0;
  }
  capy_js_lex_next(vm);
  return 1;
}

static void skip_parens(struct capy_js_vm *vm) {
  int depth = 1;
  if (!expect(vm, TOK_LPAREN)) return;
  while (depth > 0 && vm->cur.kind != TOK_EOF && vm->cur.kind != TOK_ERROR) {
    if (capy_js_charge_step(vm) != CAPY_JS_OK) return;
    if (vm->cur.kind == TOK_LPAREN) depth++;
    else if (vm->cur.kind == TOK_RPAREN) depth--;
    capy_js_lex_next(vm);
  }
  if (depth != 0 || vm->cur.kind == TOK_ERROR) capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
}

static void skip_stmt(struct capy_js_vm *vm) {
  if (vm->error != CAPY_JS_OK) return;
  if (capy_js_charge_step(vm) != CAPY_JS_OK) return;
  if (vm->cur.kind == TOK_LBRACE) {
    int depth = 1;
    capy_js_lex_next(vm);
    while (depth > 0 && vm->cur.kind != TOK_EOF && vm->cur.kind != TOK_ERROR) {
      if (capy_js_charge_step(vm) != CAPY_JS_OK) return;
      if (vm->cur.kind == TOK_LBRACE) depth++;
      else if (vm->cur.kind == TOK_RBRACE) depth--;
      capy_js_lex_next(vm);
    }
    if (depth != 0) capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
    return;
  }
  if (vm->cur.kind == TOK_KW_IF) {
    capy_js_lex_next(vm);
    skip_parens(vm);
    skip_stmt(vm);
    if (vm->error == CAPY_JS_OK && vm->cur.kind == TOK_KW_ELSE) {
      capy_js_lex_next(vm);
      skip_stmt(vm);
    }
    return;
  }
  if (vm->cur.kind == TOK_KW_WHILE || vm->cur.kind == TOK_KW_FOR) {
    capy_js_lex_next(vm);
    skip_parens(vm);
    skip_stmt(vm);
    return;
  }
  while (vm->cur.kind != TOK_SEMI && vm->cur.kind != TOK_RBRACE &&
         vm->cur.kind != TOK_EOF && vm->cur.kind != TOK_ERROR) {
    if (capy_js_charge_step(vm) != CAPY_JS_OK) return;
    capy_js_lex_next(vm);
  }
  if (vm->cur.kind == TOK_ERROR) capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
  if (vm->cur.kind == TOK_SEMI) capy_js_lex_next(vm);
}

static int val_strict_eq(const struct capy_js_vm *vm,
                         const struct capy_js_val *a,
                         const struct capy_js_val *b) {
  if (a->kind != b->kind) return 0;
  switch (a->kind) {
    case VAL_UNDEFINED:
    case VAL_NULL: return 1;
    case VAL_BOOL:
    case VAL_INT: return a->num == b->num;
    case VAL_STRING: {
      size_t al = 0, bl = 0;
      const char *ab = capy_js_val_bytes(vm, a, &al);
      const char *bb = capy_js_val_bytes(vm, b, &bl);
      return capy_js_mem_eq(ab, al, bb, bl);
    }
    case VAL_DOCUMENT:
    case VAL_CONSOLE: return 1;
    case VAL_ELEMENT: return a->node_idx == b->node_idx;
  }
  return 0;
}

static int eval_call_user(struct capy_js_vm *vm, struct capy_js_func *fn,
                          const struct capy_js_val *args, size_t argc,
                          struct capy_js_val *out) {
  uint32_t max_depth = vm->policy->budget.max_call_depth;
  size_t resume_pos = vm->cur.start;
  size_t saved_vars = vm->var_count;
  uint32_t saved_scope = vm->scope_depth;
  size_t i;
  if (max_depth == 0) max_depth = CAPY_JS_DEFAULT_MAX_CALL_DEPTH;
  if (vm->depth >= max_depth) return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_DEPTH);
  vm->depth++;
  if (vm->depth > vm->report->max_depth_reached) {
    vm->report->max_depth_reached = vm->depth;
  }
  vm->scope_depth = saved_scope + 1u;
  for (i = 0; i < fn->param_count; i++) {
    struct capy_js_val pv;
    if (i < argc) pv = args[i];
    else val_undef(&pv);
    vm_declare_var(vm, fn->params[i], capy_js_cstr_len(fn->params[i]), 0, &pv);
    if (vm->error != CAPY_JS_OK) break;
  }
  if (vm->error == CAPY_JS_OK) {
    capy_js_lex_seek(vm, fn->body_pos);
    exec_stmt(vm);
  }
  *out = vm->return_val;
  val_undef(&vm->return_val);
  vm->flow = FLOW_NONE;
  vm->var_count = saved_vars;
  vm->scope_depth = saved_scope;
  vm->depth--;
  if (vm->error == CAPY_JS_OK) capy_js_lex_seek(vm, resume_pos);
  return vm->error;
}

static int eval_primary(struct capy_js_vm *vm, int exec,
                        struct capy_js_val *out, struct capy_js_lval *lval) {
  val_undef(out);
  if (lval) lval->kind = LVAL_NONE;
  if (capy_js_charge_step(vm) != CAPY_JS_OK) return vm->error;
  switch (vm->cur.kind) {
    case TOK_INT:
      out->kind = VAL_INT;
      out->num = vm->cur.int_val;
      capy_js_lex_next(vm);
      return vm->error;
    case TOK_STRING:
      if (exec) capy_js_alloc_string(vm, vm->cur.text, vm->cur.len, out);
      capy_js_lex_next(vm);
      return vm->error;
    case TOK_KW_TRUE:
      out->kind = VAL_BOOL;
      out->num = 1;
      capy_js_lex_next(vm);
      return vm->error;
    case TOK_KW_FALSE:
      out->kind = VAL_BOOL;
      out->num = 0;
      capy_js_lex_next(vm);
      return vm->error;
    case TOK_KW_NULL:
      out->kind = VAL_NULL;
      capy_js_lex_next(vm);
      return vm->error;
    case TOK_KW_UNDEFINED:
      val_undef(out);
      capy_js_lex_next(vm);
      return vm->error;
    case TOK_LPAREN:
      capy_js_lex_next(vm);
      eval_expr(vm, exec, out);
      if (vm->error == CAPY_JS_OK) expect(vm, TOK_RPAREN);
      return vm->error;
    case TOK_IDENT: {
      char name[CAPY_JS_IDENT_MAX + 1u];
      size_t nlen = vm->cur.len;
      capy_js_copy_cstr(name, sizeof(name), vm->cur.text, nlen);
      if (capy_js_bridge_is_blocked_ident(name, nlen)) {
        if (vm->report) vm->report->sandbox_violations++;
        return capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
      }
      capy_js_lex_next(vm);
      if (vm->cur.kind == TOK_LPAREN) {
        struct capy_js_val args[CAPY_JS_MAX_ARGS];
        size_t argc = 0;
        struct capy_js_func *fn;
        capy_js_lex_next(vm);
        while (vm->cur.kind != TOK_RPAREN && vm->cur.kind != TOK_EOF &&
               vm->error == CAPY_JS_OK) {
          struct capy_js_val arg;
          val_undef(&arg);
          eval_expr(vm, exec, &arg);
          if (vm->error != CAPY_JS_OK) return vm->error;
          if (argc < CAPY_JS_MAX_ARGS) args[argc++] = arg;
          else return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
          if (vm->cur.kind == TOK_COMMA) capy_js_lex_next(vm);
          else break;
        }
        if (!expect(vm, TOK_RPAREN)) return vm->error;
        if (!exec) return vm->error;
        fn = vm_find_func(vm, name, nlen);
        if (!fn) {
          if (vm->report) vm->report->sandbox_violations++;
          return capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
        }
        return eval_call_user(vm, fn, args, argc, out);
      }
      if (exec) {
        int handled = 0;
        struct capy_js_var *v;
        if (lval) {
          lval->kind = LVAL_VAR;
          capy_js_copy_cstr(lval->name, sizeof(lval->name), name, nlen);
          lval->name_len = nlen;
        }
        if (capy_js_bridge_resolve_ident(vm, name, nlen, out, &handled) !=
            CAPY_JS_OK) {
          return vm->error;
        }
        if (handled) return CAPY_JS_OK;
        v = vm_find_var(vm, name, nlen);
        if (v) *out = v->val;
        else val_undef(out);
      }
      return vm->error;
    }
    default:
      return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
  }
}

static int eval_postfix(struct capy_js_vm *vm, int exec,
                        struct capy_js_val *out, struct capy_js_lval *lval) {
  if (eval_primary(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind == TOK_DOT && vm->error == CAPY_JS_OK) {
    char prop[CAPY_JS_IDENT_MAX + 1u];
    size_t plen;
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (vm->cur.kind != TOK_IDENT) return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
    plen = vm->cur.len;
    capy_js_copy_cstr(prop, sizeof(prop), vm->cur.text, plen);
    if (capy_js_bridge_is_blocked_prop(prop, plen)) {
      if (vm->report) vm->report->sandbox_violations++;
      return capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
    }
    capy_js_lex_next(vm);
    if (vm->cur.kind == TOK_LPAREN) {
      struct capy_js_val args[CAPY_JS_MAX_ARGS];
      size_t argc = 0;
      capy_js_lex_next(vm);
      while (vm->cur.kind != TOK_RPAREN && vm->cur.kind != TOK_EOF &&
             vm->error == CAPY_JS_OK) {
        struct capy_js_val arg;
        val_undef(&arg);
        eval_expr(vm, exec, &arg);
        if (vm->error != CAPY_JS_OK) return vm->error;
        if (argc < CAPY_JS_MAX_ARGS) args[argc++] = arg;
        else return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
        if (vm->cur.kind == TOK_COMMA) capy_js_lex_next(vm);
        else break;
      }
      if (!expect(vm, TOK_RPAREN)) return vm->error;
      if (exec) {
        struct capy_js_val res;
        val_undef(&res);
        if (capy_js_bridge_call_method(vm, out, prop, plen, args, argc,
                                       &res) != CAPY_JS_OK) {
          return vm->error;
        }
        *out = res;
      }
    } else if (exec) {
      if (lval && vm->cur.kind == TOK_ASSIGN) {
        lval->kind = LVAL_PROP;
        lval->obj = *out;
        capy_js_copy_cstr(lval->name, sizeof(lval->name), prop, plen);
        lval->name_len = plen;
        val_undef(out);
        return CAPY_JS_OK;
      }
      if (lval && (vm->cur.kind == TOK_PLUS_ASSIGN ||
                   vm->cur.kind == TOK_MINUS_ASSIGN)) {
        lval->kind = LVAL_PROP;
        lval->obj = *out;
        capy_js_copy_cstr(lval->name, sizeof(lval->name), prop, plen);
        lval->name_len = plen;
      }
      {
        struct capy_js_val res;
        val_undef(&res);
        if (capy_js_bridge_get_prop(vm, out, prop, plen, &res) != CAPY_JS_OK) {
          return vm->error;
        }
        *out = res;
      }
    }
  }
  return vm->error;
}

static int eval_unary(struct capy_js_vm *vm, int exec, struct capy_js_val *out,
                      struct capy_js_lval *lval) {
  if (vm->cur.kind == TOK_BANG || vm->cur.kind == TOK_MINUS ||
      vm->cur.kind == TOK_PLUS || vm->cur.kind == TOK_KW_TYPEOF) {
    enum capy_js_tok_kind op = vm->cur.kind;
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_unary(vm, exec, out, NULL) != CAPY_JS_OK) return vm->error;
    if (!exec) return vm->error;
    if (op == TOK_BANG) {
      int b = !capy_js_to_bool(out);
      out->kind = VAL_BOOL;
      out->num = b ? 1 : 0;
    } else if (op == TOK_MINUS) {
      int64_t n = (out->kind == VAL_INT || out->kind == VAL_BOOL) ? out->num : 0;
      out->kind = VAL_INT;
      out->num = (int64_t)(0ULL - (uint64_t)n);
    } else if (op == TOK_PLUS) {
      int64_t n = (out->kind == VAL_INT || out->kind == VAL_BOOL) ? out->num : 0;
      out->kind = VAL_INT;
      out->num = n;
    } else {
      const char *t = "undefined";
      if (out->kind == VAL_INT) t = "number";
      else if (out->kind == VAL_BOOL) t = "boolean";
      else if (out->kind == VAL_STRING) t = "string";
      else if (out->kind != VAL_UNDEFINED) t = "object";
      return capy_js_alloc_string(vm, t, capy_js_cstr_len(t), out);
    }
    return vm->error;
  }
  if (eval_postfix(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  if (exec && lval && lval->kind == LVAL_VAR &&
      (vm->cur.kind == TOK_PLUS_PLUS || vm->cur.kind == TOK_MINUS_MINUS)) {
    enum capy_js_tok_kind op = vm->cur.kind;
    struct capy_js_var *v = vm_find_var(vm, lval->name, lval->name_len);
    int64_t delta = (op == TOK_PLUS_PLUS) ? 1 : -1;
    capy_js_lex_next(vm);
    if (!v || v->is_const) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    *out = v->val;
    v->val.kind = VAL_INT;
    v->val.num = (int64_t)((uint64_t)v->val.num + (uint64_t)delta);
    lval->kind = LVAL_NONE;
  }
  return vm->error;
}

static int eval_mul(struct capy_js_vm *vm, int exec, struct capy_js_val *out,
                    struct capy_js_lval *lval) {
  if (eval_unary(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind == TOK_STAR || vm->cur.kind == TOK_SLASH ||
         vm->cur.kind == TOK_PERCENT) {
    enum capy_js_tok_kind op = vm->cur.kind;
    struct capy_js_val rhs;
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_unary(vm, exec, &rhs, NULL) != CAPY_JS_OK) return vm->error;
    if (!exec) continue;
    if (op == TOK_STAR) {
      out->kind = VAL_INT;
      out->num = (int64_t)((uint64_t)out->num * (uint64_t)rhs.num);
    } else {
      if (rhs.num == 0 || (out->num == INT64_MIN && rhs.num == -1)) {
        return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
      }
      out->kind = VAL_INT;
      out->num = (op == TOK_SLASH) ? (out->num / rhs.num) : (out->num % rhs.num);
    }
  }
  return vm->error;
}

static int concat_strings(struct capy_js_vm *vm, const struct capy_js_val *a,
                          const struct capy_js_val *b,
                          struct capy_js_val *out) {
  struct capy_js_val sa, sb;
  size_t la = 0, lb = 0, i;
  const char *pa, *pb;
  if (capy_js_to_string(vm, a, &sa) != CAPY_JS_OK ||
      capy_js_to_string(vm, b, &sb) != CAPY_JS_OK) {
    return vm->error;
  }
  pa = capy_js_val_bytes(vm, &sa, &la);
  pb = capy_js_val_bytes(vm, &sb, &lb);
  if (la > vm->max_str_bytes || lb > vm->max_str_bytes - la ||
      vm->str_used > vm->max_str_bytes - (la + lb) ||
      vm->str_used + la + lb > CAPY_JS_STR_ARENA_CAP) {
    return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
  }
  out->kind = VAL_STRING;
  out->off = vm->str_used;
  out->len = la + lb;
  out->num = 0;
  out->node_idx = CAPY_DOM_NONE;
  for (i = 0; i < la; i++) vm->strings[vm->str_used++] = pa[i];
  for (i = 0; i < lb; i++) vm->strings[vm->str_used++] = pb[i];
  vm->report->string_bytes_used = vm->str_used;
  return CAPY_JS_OK;
}

static int eval_add(struct capy_js_vm *vm, int exec, struct capy_js_val *out,
                    struct capy_js_lval *lval) {
  if (eval_mul(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind == TOK_PLUS || vm->cur.kind == TOK_MINUS) {
    enum capy_js_tok_kind op = vm->cur.kind;
    struct capy_js_val rhs;
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_mul(vm, exec, &rhs, NULL) != CAPY_JS_OK) return vm->error;
    if (!exec) continue;
    if (op == TOK_PLUS && (out->kind == VAL_STRING || rhs.kind == VAL_STRING)) {
      struct capy_js_val cat;
      if (concat_strings(vm, out, &rhs, &cat) != CAPY_JS_OK) return vm->error;
      *out = cat;
    } else if (op == TOK_PLUS) {
      out->kind = VAL_INT;
      out->num = (int64_t)((uint64_t)out->num + (uint64_t)rhs.num);
    } else {
      out->kind = VAL_INT;
      out->num = (int64_t)((uint64_t)out->num - (uint64_t)rhs.num);
    }
  }
  return vm->error;
}

static int eval_rel(struct capy_js_vm *vm, int exec, struct capy_js_val *out,
                    struct capy_js_lval *lval) {
  if (eval_add(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind == TOK_LT || vm->cur.kind == TOK_LE ||
         vm->cur.kind == TOK_GT || vm->cur.kind == TOK_GE) {
    enum capy_js_tok_kind op = vm->cur.kind;
    struct capy_js_val rhs;
    int res = 0;
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_add(vm, exec, &rhs, NULL) != CAPY_JS_OK) return vm->error;
    if (!exec) continue;
    if (op == TOK_LT) res = out->num < rhs.num;
    else if (op == TOK_LE) res = out->num <= rhs.num;
    else if (op == TOK_GT) res = out->num > rhs.num;
    else res = out->num >= rhs.num;
    out->kind = VAL_BOOL;
    out->num = res ? 1 : 0;
  }
  return vm->error;
}

static int eval_eq(struct capy_js_vm *vm, int exec, struct capy_js_val *out,
                   struct capy_js_lval *lval) {
  if (eval_rel(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind == TOK_EQ || vm->cur.kind == TOK_STRICT_EQ ||
         vm->cur.kind == TOK_NE || vm->cur.kind == TOK_STRICT_NE) {
    enum capy_js_tok_kind op = vm->cur.kind;
    struct capy_js_val rhs;
    int eq;
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_rel(vm, exec, &rhs, NULL) != CAPY_JS_OK) return vm->error;
    if (!exec) continue;
    eq = val_strict_eq(vm, out, &rhs);
    if ((op == TOK_EQ || op == TOK_NE) && !eq &&
        ((out->kind == VAL_NULL && rhs.kind == VAL_UNDEFINED) ||
         (out->kind == VAL_UNDEFINED && rhs.kind == VAL_NULL))) {
      eq = 1;
    }
    out->kind = VAL_BOOL;
    out->num = (op == TOK_NE || op == TOK_STRICT_NE) ? (!eq) : eq;
  }
  return vm->error;
}

static int eval_and(struct capy_js_vm *vm, int exec, struct capy_js_val *out,
                    struct capy_js_lval *lval) {
  if (eval_eq(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind == TOK_AND_AND) {
    struct capy_js_val rhs;
    int truthy = exec && capy_js_to_bool(out);
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_eq(vm, truthy, &rhs, NULL) != CAPY_JS_OK) return vm->error;
    if (truthy) *out = rhs;
  }
  return vm->error;
}

static int eval_or(struct capy_js_vm *vm, int exec, struct capy_js_val *out,
                   struct capy_js_lval *lval) {
  if (eval_and(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind == TOK_OR_OR) {
    struct capy_js_val rhs;
    int need_rhs = exec && !capy_js_to_bool(out);
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_and(vm, need_rhs, &rhs, NULL) != CAPY_JS_OK) return vm->error;
    if (need_rhs) *out = rhs;
  }
  return vm->error;
}

static int eval_ternary(struct capy_js_vm *vm, int exec,
                        struct capy_js_val *out, struct capy_js_lval *lval) {
  if (eval_or(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  if (vm->cur.kind == TOK_QUESTION) {
    int take_then = exec && capy_js_to_bool(out);
    struct capy_js_val a, b;
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_expr(vm, take_then, &a) != CAPY_JS_OK) return vm->error;
    if (!expect(vm, TOK_COLON)) return vm->error;
    if (eval_expr(vm, exec && !take_then, &b) != CAPY_JS_OK) return vm->error;
    if (exec) *out = take_then ? a : b;
  }
  return vm->error;
}

static int eval_expr(struct capy_js_vm *vm, int exec, struct capy_js_val *out) {
  struct capy_js_lval lval;
  int rc;
  if (vm->expr_depth >= 64u) return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_DEPTH);
  vm->expr_depth++;
  lval.kind = LVAL_NONE;
  rc = eval_ternary(vm, exec, out, &lval);
  if (rc == CAPY_JS_OK && exec &&
      (vm->cur.kind == TOK_ASSIGN || vm->cur.kind == TOK_PLUS_ASSIGN ||
       vm->cur.kind == TOK_MINUS_ASSIGN)) {
    enum capy_js_tok_kind op = vm->cur.kind;
    struct capy_js_val rhs;
    if (lval.kind == LVAL_NONE) {
      vm->expr_depth--;
      return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
    }
    capy_js_lex_next(vm);
    if (eval_expr(vm, 1, &rhs) != CAPY_JS_OK) {
      vm->expr_depth--;
      return vm->error;
    }
    if (lval.kind == LVAL_VAR) {
      struct capy_js_var *v = vm_find_var(vm, lval.name, lval.name_len);
      if (v && v->is_const) {
        vm->expr_depth--;
        return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
      }
      if (!v) {
        struct capy_js_val u;
        val_undef(&u);
        v = vm_declare_var(vm, lval.name, lval.name_len, 0, &u);
        if (!v) { vm->expr_depth--; return vm->error; }
      }
      if (op == TOK_ASSIGN) v->val = rhs;
      else if (op == TOK_PLUS_ASSIGN &&
               (v->val.kind == VAL_STRING || rhs.kind == VAL_STRING)) {
        if (concat_strings(vm, &v->val, &rhs, &v->val) != CAPY_JS_OK) {
          vm->expr_depth--;
          return vm->error;
        }
      } else {
        uint64_t d = (op == TOK_PLUS_ASSIGN) ? (uint64_t)rhs.num
                                             : (0ULL - (uint64_t)rhs.num);
        v->val.kind = VAL_INT;
        v->val.num = (int64_t)((uint64_t)v->val.num + d);
      }
      *out = v->val;
    } else if (lval.kind == LVAL_PROP) {
      struct capy_js_val next_val = rhs;
      if (op != TOK_ASSIGN) {
        if (op == TOK_PLUS_ASSIGN &&
            (out->kind == VAL_STRING || rhs.kind == VAL_STRING)) {
          if (concat_strings(vm, out, &rhs, &next_val) != CAPY_JS_OK) {
            vm->expr_depth--;
            return vm->error;
          }
        } else {
          uint64_t d = (op == TOK_PLUS_ASSIGN) ? (uint64_t)rhs.num
                                               : (0ULL - (uint64_t)rhs.num);
          next_val.kind = VAL_INT;
          next_val.num = (int64_t)((uint64_t)out->num + d);
        }
      }
      if (capy_js_bridge_set_prop(vm, &lval.obj, lval.name, lval.name_len,
                                  &next_val) != CAPY_JS_OK) {
        vm->expr_depth--;
        return vm->error;
      }
      *out = next_val;
    }
  }
  vm->expr_depth--;
  return vm->error;
}

static void exec_var_decl(struct capy_js_vm *vm, int is_const) {
  char name[CAPY_JS_IDENT_MAX + 1u];
  size_t nlen;
  struct capy_js_val init;
  capy_js_lex_next(vm);
  if (vm->cur.kind != TOK_IDENT) { capy_js_fail(vm, CAPY_JS_ERR_SYNTAX); return; }
  nlen = vm->cur.len;
  capy_js_copy_cstr(name, sizeof(name), vm->cur.text, nlen);
  if (capy_js_bridge_is_blocked_ident(name, nlen)) {
    if (vm->report) vm->report->sandbox_violations++;
    capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
    return;
  }
  capy_js_lex_next(vm);
  val_undef(&init);
  if (vm->cur.kind == TOK_ASSIGN) {
    capy_js_lex_next(vm);
    if (eval_expr(vm, 1, &init) != CAPY_JS_OK) return;
  }
  vm_declare_var(vm, name, nlen, is_const, &init);
}

static void exec_for(struct capy_js_vm *vm) {
  size_t saved_vars = vm->var_count;
  uint32_t saved_scope = vm->scope_depth;
  size_t cond_pos, post_pos, body_pos;
  int has_cond = 0, has_post = 0;
  struct capy_js_val cond_v;
  capy_js_lex_next(vm);
  if (!expect(vm, TOK_LPAREN)) return;
  vm->scope_depth++;
  if (vm->cur.kind == TOK_KW_LET || vm->cur.kind == TOK_KW_CONST ||
      vm->cur.kind == TOK_KW_VAR) {
    exec_var_decl(vm, vm->cur.kind == TOK_KW_CONST);
  } else if (vm->cur.kind != TOK_SEMI) {
    eval_expr(vm, 1, &cond_v);
  }
  if (vm->error == CAPY_JS_OK) expect(vm, TOK_SEMI);
  if (vm->error != CAPY_JS_OK) goto out;
  cond_pos = vm->cur.start;
  if (vm->cur.kind != TOK_SEMI) { has_cond = 1; eval_expr(vm, 1, &cond_v); }
  if (vm->error == CAPY_JS_OK) expect(vm, TOK_SEMI);
  if (vm->error != CAPY_JS_OK) goto out;
  post_pos = vm->cur.start;
  if (vm->cur.kind != TOK_RPAREN) {
    int pdepth = 0;
    has_post = 1;
    while (vm->cur.kind != TOK_EOF && vm->cur.kind != TOK_ERROR) {
      if (vm->cur.kind == TOK_LPAREN) pdepth++;
      else if (vm->cur.kind == TOK_RPAREN) { if (pdepth == 0) break; pdepth--; }
      capy_js_lex_next(vm);
    }
  }
  if (!expect(vm, TOK_RPAREN)) goto out;
  body_pos = vm->cur.start;
  for (;;) {
    if (capy_js_charge_step(vm) != CAPY_JS_OK) goto out;
    if (has_cond && !capy_js_to_bool(&cond_v)) {
      capy_js_lex_seek(vm, body_pos);
      skip_stmt(vm);
      break;
    }
    capy_js_lex_seek(vm, body_pos);
    exec_stmt(vm);
    if (vm->error != CAPY_JS_OK || vm->flow == FLOW_RETURN) goto out;
    if (vm->flow == FLOW_BREAK) {
      vm->flow = FLOW_NONE;
      capy_js_lex_seek(vm, body_pos);
      skip_stmt(vm);
      break;
    }
    if (vm->flow == FLOW_CONTINUE) vm->flow = FLOW_NONE;
    if (has_post) {
      capy_js_lex_seek(vm, post_pos);
      eval_expr(vm, 1, &cond_v);
      if (vm->error != CAPY_JS_OK) goto out;
    }
    if (has_cond) {
      capy_js_lex_seek(vm, cond_pos);
      eval_expr(vm, 1, &cond_v);
      if (vm->error != CAPY_JS_OK) goto out;
    }
  }
out:
  vm->var_count = saved_vars;
  vm->scope_depth = saved_scope;
}

static void exec_func_decl(struct capy_js_vm *vm) {
  struct capy_js_func *fn;
  capy_js_lex_next(vm);
  if (vm->cur.kind != TOK_IDENT || vm->func_count >= CAPY_JS_MAX_FUNCS) {
    capy_js_fail(vm, vm->cur.kind != TOK_IDENT ? CAPY_JS_ERR_SYNTAX
                                               : CAPY_JS_ERR_BUDGET_MEMORY);
    return;
  }
  if (capy_js_bridge_is_blocked_ident(vm->cur.text, vm->cur.len)) {
    if (vm->report) vm->report->sandbox_violations++;
    capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
    return;
  }
  fn = &vm->funcs[vm->func_count++];
  capy_js_copy_cstr(fn->name, sizeof(fn->name), vm->cur.text, vm->cur.len);
  fn->param_count = 0;
  capy_js_lex_next(vm);
  if (!expect(vm, TOK_LPAREN)) return;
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
  if (!expect(vm, TOK_RPAREN) || vm->cur.kind != TOK_LBRACE) {
    capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
    return;
  }
  fn->body_pos = vm->cur.start;
  skip_stmt(vm);
}

static void exec_stmt(struct capy_js_vm *vm) {
  if (vm->error != CAPY_JS_OK || vm->flow != FLOW_NONE) return;
  if (vm->expr_depth >= 64u) { capy_js_fail(vm, CAPY_JS_ERR_BUDGET_DEPTH); return; }
  if (capy_js_charge_step(vm) != CAPY_JS_OK) return;
  vm->expr_depth++;
  switch (vm->cur.kind) {
    case TOK_EOF:
    case TOK_SEMI:
      if (vm->cur.kind == TOK_SEMI) capy_js_lex_next(vm);
      break;
    case TOK_ERROR: capy_js_fail(vm, CAPY_JS_ERR_SYNTAX); break;
    case TOK_LBRACE: {
      size_t saved = vm->var_count;
      vm->scope_depth++;
      capy_js_lex_next(vm);
      while (vm->cur.kind != TOK_RBRACE && vm->cur.kind != TOK_EOF &&
             vm->error == CAPY_JS_OK && vm->flow == FLOW_NONE) {
        exec_stmt(vm);
      }
      if (vm->error == CAPY_JS_OK && vm->flow != FLOW_NONE) {
        int depth = 1;
        while (depth > 0 && vm->cur.kind != TOK_EOF) {
          if (vm->cur.kind == TOK_LBRACE) depth++;
          else if (vm->cur.kind == TOK_RBRACE) depth--;
          capy_js_lex_next(vm);
        }
      } else if (vm->error == CAPY_JS_OK) {
        expect(vm, TOK_RBRACE);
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
      if (!expect(vm, TOK_LPAREN)) break;
      if (eval_expr(vm, 1, &cond) != CAPY_JS_OK) break;
      if (!expect(vm, TOK_RPAREN)) break;
      if (capy_js_to_bool(&cond)) {
        exec_stmt(vm);
        if (vm->error == CAPY_JS_OK && vm->cur.kind == TOK_KW_ELSE) {
          capy_js_lex_next(vm);
          skip_stmt(vm);
        }
      } else {
        skip_stmt(vm);
        if (vm->error == CAPY_JS_OK && vm->cur.kind == TOK_KW_ELSE) {
          capy_js_lex_next(vm);
          exec_stmt(vm);
        }
      }
      break;
    }
    case TOK_KW_WHILE: {
      size_t cond_pos;
      size_t body_pos;
      struct capy_js_val cond;
      capy_js_lex_next(vm);
      if (!expect(vm, TOK_LPAREN)) break;
      cond_pos = vm->cur.start;
      for (;;) {
        if (capy_js_charge_step(vm) != CAPY_JS_OK) break;
        capy_js_lex_seek(vm, cond_pos);
        if (eval_expr(vm, 1, &cond) != CAPY_JS_OK) break;
        if (!expect(vm, TOK_RPAREN)) break;
        body_pos = vm->cur.start;
        if (!capy_js_to_bool(&cond)) { skip_stmt(vm); break; }
        exec_stmt(vm);
        if (vm->error != CAPY_JS_OK || vm->flow == FLOW_RETURN) break;
        if (vm->flow == FLOW_BREAK) {
          vm->flow = FLOW_NONE;
          capy_js_lex_seek(vm, body_pos);
          skip_stmt(vm);
          break;
        }
        if (vm->flow == FLOW_CONTINUE) vm->flow = FLOW_NONE;
      }
      break;
    }
    case TOK_KW_FOR: exec_for(vm); break;
    case TOK_KW_FUNCTION: exec_func_decl(vm); break;
    case TOK_KW_RETURN:
      capy_js_lex_next(vm);
      val_undef(&vm->return_val);
      if (vm->cur.kind != TOK_SEMI && vm->cur.kind != TOK_RBRACE &&
          vm->cur.kind != TOK_EOF) {
        if (eval_expr(vm, 1, &vm->return_val) != CAPY_JS_OK) break;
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
      if (eval_expr(vm, 1, &tmp) != CAPY_JS_OK) break;
      if (vm->cur.kind == TOK_SEMI) capy_js_lex_next(vm);
      else if (vm->cur.kind != TOK_RBRACE && vm->cur.kind != TOK_EOF) {
        capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
      }
      break;
    }
  }
  vm->expr_depth--;
}

int capy_js_eval_with_report(struct capy_dom_doc *doc, const char *script,
                             size_t script_len,
                             const struct capy_js_policy *policy,
                             struct capy_js_report *report) {
  struct capy_js_vm vm;
  size_t i;
  uint8_t *raw = (uint8_t *)&vm;
  if (!doc || !script || !policy || !report) return CAPY_JS_ERR_INVALID;
  if (script_len > CAPY_JS_MAX_SCRIPT_BYTES) return CAPY_JS_ERR_BUDGET_MEMORY;
  for (i = 0; i < sizeof(vm); i++) raw[i] = 0;
  vm.doc = doc;
  vm.policy = policy;
  vm.report = report;
  vm.src = script;
  vm.src_len = script_len;
  vm.max_str_bytes = policy->budget.max_string_bytes;
  if (vm.max_str_bytes == 0 || vm.max_str_bytes > CAPY_JS_STR_ARENA_CAP) {
    vm.max_str_bytes = CAPY_JS_STR_ARENA_CAP;
  }
  capy_js_lex_seek(&vm, 0u);
  while (vm.error == CAPY_JS_OK && vm.cur.kind != TOK_EOF &&
         vm.flow == FLOW_NONE) {
    exec_stmt(&vm);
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
  size_t i;
  uint8_t *raw = (uint8_t *)out;
  for (i = 0; i < sizeof(*out); i++) raw[i] = 0;
  out->bridge_abi_version = policy ? policy->bridge_abi_version : 0u;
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
