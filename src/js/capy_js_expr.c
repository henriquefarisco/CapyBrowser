#include "capy_js_internal.h"

enum capy_js_lval_kind {
  LVAL_NONE = 0,
  LVAL_VAR,
  LVAL_PROP,
  LVAL_INDEX
};

struct capy_js_lval {
  enum capy_js_lval_kind kind;
  char name[CAPY_JS_IDENT_MAX + 1u];
  size_t name_len;
  struct capy_js_val obj;
  struct capy_js_val index_val;
};

static int is_compound_assign(enum capy_js_tok_kind k) {
  return k == TOK_PLUS_ASSIGN || k == TOK_MINUS_ASSIGN ||
         k == TOK_STAR_ASSIGN || k == TOK_SLASH_ASSIGN ||
         k == TOK_PERCENT_ASSIGN || k == TOK_AMP_ASSIGN ||
         k == TOK_PIPE_ASSIGN || k == TOK_CARET_ASSIGN ||
         k == TOK_LSHIFT_ASSIGN || k == TOK_RSHIFT_ASSIGN;
}

static int is_assign_op(enum capy_js_tok_kind k) {
  return k == TOK_ASSIGN || is_compound_assign(k);
}

static int tok_is_name(enum capy_js_tok_kind k) {
  return k == TOK_IDENT || (k >= TOK_KW_LET && k <= TOK_KW_TYPEOF);
}

static int lval_write(struct capy_js_vm *vm, const struct capy_js_lval *lv,
                      const struct capy_js_val *val) {
  if (lv->kind == LVAL_VAR) {
    struct capy_js_var *v = capy_js_find_var(vm, lv->name, lv->name_len);
    if (v && v->is_const) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    if (!v) {
      struct capy_js_val u;
      capy_js_val_undef(&u);
      v = capy_js_declare_var(vm, lv->name, lv->name_len, 0, &u);
      if (!v) return vm->error;
    }
    v->val = *val;
    return CAPY_JS_OK;
  }
  if (lv->kind == LVAL_PROP) {
    return capy_js_bridge_set_prop(vm, &lv->obj, lv->name, lv->name_len, val);
  }
  if (lv->kind == LVAL_INDEX) {
    if (lv->obj.kind == CAPY_JSV_ARRAY) {
      int64_t idx = capy_js_to_i64(vm, &lv->index_val);
      return capy_js_array_set(vm, lv->obj.u.idx, idx, val);
    }
    {
      struct capy_js_val ks;
      const char *kb;
      size_t klen = 0;
      if (capy_js_to_string(vm, &lv->index_val, &ks) != CAPY_JS_OK) {
        return vm->error;
      }
      kb = capy_js_val_bytes(vm, &ks, &klen);
      return capy_js_bridge_set_prop(vm, &lv->obj, kb, klen, val);
    }
  }
  return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
}

static int try_arrow_paren(struct capy_js_vm *vm, int exec,
                           struct capy_js_val *out, int *matched) {
  size_t saved = vm->cur.start;
  char params[CAPY_JS_MAX_PARAMS][CAPY_JS_IDENT_MAX + 1u];
  size_t pcount = 0;
  *matched = 0;
  capy_js_lex_next(vm); /* consume '(' */
  if (vm->cur.kind != TOK_RPAREN) {
    for (;;) {
      if (vm->cur.kind != TOK_IDENT || pcount >= CAPY_JS_MAX_PARAMS) {
        capy_js_lex_seek(vm, saved);
        return CAPY_JS_OK;
      }
      capy_js_copy_cstr(params[pcount++], sizeof(params[0]), vm->cur.text,
                        vm->cur.len);
      capy_js_lex_next(vm);
      if (vm->cur.kind == TOK_COMMA) {
        capy_js_lex_next(vm);
        continue;
      }
      break;
    }
  }
  if (vm->cur.kind != TOK_RPAREN) {
    capy_js_lex_seek(vm, saved);
    return CAPY_JS_OK;
  }
  capy_js_lex_next(vm); /* consume ')' */
  if (vm->cur.kind != TOK_ARROW) {
    capy_js_lex_seek(vm, saved);
    return CAPY_JS_OK;
  }
  capy_js_lex_next(vm); /* consume '=>' */
  *matched = 1;
  return capy_js_parse_func_literal(vm, exec, NULL, 0u, params, pcount, 1, out);
}

static int eval_array_lit(struct capy_js_vm *vm, int exec,
                          struct capy_js_val *out) {
  struct capy_js_val arr;
  capy_js_val_undef(&arr);
  capy_js_lex_next(vm); /* consume '[' */
  if (exec && capy_js_array_new(vm, &arr) != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind != TOK_RBRACKET && vm->cur.kind != TOK_EOF &&
         vm->error == CAPY_JS_OK) {
    struct capy_js_val elem;
    capy_js_val_undef(&elem);
    if (capy_js_eval_expr(vm, exec, &elem) != CAPY_JS_OK) return vm->error;
    if (exec && capy_js_array_push(vm, arr.u.idx, &elem) != CAPY_JS_OK) {
      return vm->error;
    }
    if (vm->cur.kind == TOK_COMMA) capy_js_lex_next(vm);
    else break;
  }
  if (!capy_js_expect(vm, TOK_RBRACKET)) return vm->error;
  *out = arr;
  return vm->error;
}

static int eval_object_lit(struct capy_js_vm *vm, int exec,
                           struct capy_js_val *out) {
  struct capy_js_val obj;
  capy_js_val_undef(&obj);
  capy_js_lex_next(vm); /* consume '{' */
  if (exec && capy_js_obj_new(vm, &obj) != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind != TOK_RBRACE && vm->cur.kind != TOK_EOF &&
         vm->error == CAPY_JS_OK) {
    char key[CAPY_JS_IDENT_MAX + 1u];
    size_t klen;
    int was_ident = 0;
    struct capy_js_val val;
    if (tok_is_name(vm->cur.kind) || vm->cur.kind == TOK_STRING) {
      was_ident = (vm->cur.kind == TOK_IDENT);
      klen = vm->cur.len < CAPY_JS_IDENT_MAX ? vm->cur.len : CAPY_JS_IDENT_MAX;
      capy_js_copy_cstr(key, sizeof(key), vm->cur.text, klen);
      capy_js_lex_next(vm);
    } else if (vm->cur.kind == TOK_INT) {
      struct capy_js_val iv, sv;
      const char *sb;
      iv.kind = CAPY_JSV_INT;
      iv.u.i = vm->cur.int_val;
      if (capy_js_to_string(vm, &iv, &sv) != CAPY_JS_OK) return vm->error;
      sb = capy_js_val_bytes(vm, &sv, &klen);
      if (klen > CAPY_JS_IDENT_MAX) klen = CAPY_JS_IDENT_MAX;
      capy_js_copy_cstr(key, sizeof(key), sb, klen);
      capy_js_lex_next(vm);
    } else {
      return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
    }
    if (capy_js_bridge_is_blocked_prop(key, klen)) {
      if (vm->report) vm->report->sandbox_violations++;
      return capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
    }
    capy_js_val_undef(&val);
    if (vm->cur.kind == TOK_COLON) {
      capy_js_lex_next(vm);
      if (capy_js_eval_expr(vm, exec, &val) != CAPY_JS_OK) return vm->error;
    } else if (was_ident &&
               (vm->cur.kind == TOK_COMMA || vm->cur.kind == TOK_RBRACE)) {
      /* ES6 shorthand property {x, y} */
      if (exec) {
        struct capy_js_var *v = capy_js_find_var(vm, key, klen);
        if (v) val = v->val;
      }
    } else {
      return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
    }
    if (exec && capy_js_obj_set(vm, obj.u.idx, key, klen, &val) != CAPY_JS_OK) {
      return vm->error;
    }
    if (vm->cur.kind == TOK_COMMA) capy_js_lex_next(vm);
    else break;
  }
  if (!capy_js_expect(vm, TOK_RBRACE)) return vm->error;
  *out = obj;
  return vm->error;
}

static int eval_primary(struct capy_js_vm *vm, int exec,
                        struct capy_js_val *out, struct capy_js_lval *lval) {
  capy_js_val_undef(out);
  if (lval) lval->kind = LVAL_NONE;
  if (capy_js_charge_step(vm) != CAPY_JS_OK) return vm->error;
  switch (vm->cur.kind) {
    case TOK_INT:
      out->kind = CAPY_JSV_INT;
      out->u.i = vm->cur.int_val;
      capy_js_lex_next(vm);
      return vm->error;
    case TOK_FLOAT:
      capy_js_val_num(out, vm->cur.float_val);
      capy_js_lex_next(vm);
      return vm->error;
    case TOK_STRING:
      if (exec) capy_js_alloc_string(vm, vm->cur.text, vm->cur.len, out);
      capy_js_lex_next(vm);
      return vm->error;
    case TOK_KW_TRUE:
      out->kind = CAPY_JSV_BOOL; out->u.i = 1;
      capy_js_lex_next(vm);
      return vm->error;
    case TOK_KW_FALSE:
      out->kind = CAPY_JSV_BOOL; out->u.i = 0;
      capy_js_lex_next(vm);
      return vm->error;
    case TOK_KW_NULL:
      out->kind = CAPY_JSV_NULL;
      capy_js_lex_next(vm);
      return vm->error;
    case TOK_KW_UNDEFINED:
      capy_js_val_undef(out);
      capy_js_lex_next(vm);
      return vm->error;
    case TOK_LBRACKET:
      return eval_array_lit(vm, exec, out);
    case TOK_LBRACE:
      return eval_object_lit(vm, exec, out);
    case TOK_KW_FUNCTION: {
      char fname[CAPY_JS_IDENT_MAX + 1u];
      size_t fnlen = 0;
      char params[CAPY_JS_MAX_PARAMS][CAPY_JS_IDENT_MAX + 1u];
      size_t pcount = 0;
      capy_js_lex_next(vm);
      if (vm->cur.kind == TOK_IDENT) {
        fnlen = vm->cur.len;
        capy_js_copy_cstr(fname, sizeof(fname), vm->cur.text, fnlen);
        capy_js_lex_next(vm);
      }
      if (!capy_js_expect(vm, TOK_LPAREN)) return vm->error;
      while (vm->cur.kind == TOK_IDENT) {
        if (pcount >= CAPY_JS_MAX_PARAMS) {
          return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
        }
        capy_js_copy_cstr(params[pcount++], sizeof(params[0]), vm->cur.text,
                          vm->cur.len);
        capy_js_lex_next(vm);
        if (vm->cur.kind == TOK_COMMA) capy_js_lex_next(vm);
        else break;
      }
      if (!capy_js_expect(vm, TOK_RPAREN)) return vm->error;
      return capy_js_parse_func_literal(vm, exec, fnlen ? fname : NULL, fnlen,
                                        params, pcount, 0, out);
    }
    case TOK_LPAREN: {
      int matched = 0;
      if (try_arrow_paren(vm, exec, out, &matched) != CAPY_JS_OK) {
        return vm->error;
      }
      if (matched) return vm->error;
      capy_js_lex_next(vm); /* consume '(' */
      capy_js_eval_expr(vm, exec, out);
      if (vm->error == CAPY_JS_OK) capy_js_expect(vm, TOK_RPAREN);
      return vm->error;
    }
    case TOK_IDENT: {
      char name[CAPY_JS_IDENT_MAX + 1u];
      size_t nlen = vm->cur.len;
      capy_js_copy_cstr(name, sizeof(name), vm->cur.text, nlen);
      if (capy_js_bridge_is_blocked_ident(vm, name, nlen)) {
        if (vm->report) vm->report->sandbox_violations++;
        return capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
      }
      capy_js_lex_next(vm);
      if (vm->cur.kind == TOK_ARROW) {
        char params[CAPY_JS_MAX_PARAMS][CAPY_JS_IDENT_MAX + 1u];
        capy_js_copy_cstr(params[0], sizeof(params[0]), name, nlen);
        capy_js_lex_next(vm); /* consume '=>' */
        return capy_js_parse_func_literal(vm, exec, NULL, 0u, params, 1u, 1,
                                          out);
      }
      if (exec) {
        int handled = 0;
        struct capy_js_var *v;
        int fidx;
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
        v = capy_js_find_var(vm, name, nlen);
        if (v) {
          *out = v->val;
          return CAPY_JS_OK;
        }
        fidx = capy_js_find_func_idx(vm, name, nlen);
        if (fidx >= 0) {
          out->kind = CAPY_JSV_FUNC;
          out->u.idx = (size_t)fidx;
          return CAPY_JS_OK;
        }
        capy_js_val_undef(out);
      }
      return vm->error;
    }
    default:
      return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
  }
}

static int parse_call_args(struct capy_js_vm *vm, int exec,
                           struct capy_js_val *args, size_t *argc_out) {
  size_t argc = 0;
  capy_js_lex_next(vm); /* consume '(' */
  while (vm->cur.kind != TOK_RPAREN && vm->cur.kind != TOK_EOF &&
         vm->error == CAPY_JS_OK) {
    struct capy_js_val arg;
    capy_js_val_undef(&arg);
    capy_js_eval_expr(vm, exec, &arg);
    if (vm->error != CAPY_JS_OK) return vm->error;
    if (argc < CAPY_JS_MAX_ARGS) args[argc++] = arg;
    else return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
    if (vm->cur.kind == TOK_COMMA) capy_js_lex_next(vm);
    else break;
  }
  if (!capy_js_expect(vm, TOK_RPAREN)) return vm->error;
  *argc_out = argc;
  return CAPY_JS_OK;
}

static int eval_postfix(struct capy_js_vm *vm, int exec,
                        struct capy_js_val *out, struct capy_js_lval *lval) {
  if (eval_primary(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  while (vm->error == CAPY_JS_OK &&
         (vm->cur.kind == TOK_DOT || vm->cur.kind == TOK_LBRACKET ||
          vm->cur.kind == TOK_LPAREN)) {
    if (vm->cur.kind == TOK_LPAREN) {
      struct capy_js_val args[CAPY_JS_MAX_ARGS];
      size_t argc = 0;
      if (lval) lval->kind = LVAL_NONE;
      if (parse_call_args(vm, exec, args, &argc) != CAPY_JS_OK) return vm->error;
      if (exec) {
        struct capy_js_val res;
        capy_js_val_undef(&res);
        if (out->kind == CAPY_JSV_FUNC) {
          if (capy_js_call_func_idx(vm, out->u.idx, args, argc, &res) !=
              CAPY_JS_OK) {
            return vm->error;
          }
          *out = res;
        } else if (out->kind == CAPY_JSV_NATIVE_FN) {
          if (capy_js_bridge_call_native(vm, (enum capy_js_native_id)out->u.idx,
                                         args, argc, &res) != CAPY_JS_OK) {
            return vm->error;
          }
          *out = res;
        } else {
          if (vm->report) vm->report->sandbox_violations++;
          return capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
        }
      }
      continue;
    }
    if (vm->cur.kind == TOK_LBRACKET) {
      struct capy_js_val idx_v, res;
      if (lval) lval->kind = LVAL_NONE;
      capy_js_lex_next(vm); /* consume '[' */
      capy_js_val_undef(&idx_v);
      if (capy_js_eval_expr(vm, exec, &idx_v) != CAPY_JS_OK) return vm->error;
      if (!capy_js_expect(vm, TOK_RBRACKET)) return vm->error;
      if (!exec) continue;
      if (lval && vm->cur.kind == TOK_ASSIGN) {
        lval->kind = LVAL_INDEX;
        lval->obj = *out;
        lval->index_val = idx_v;
        capy_js_val_undef(out);
        return CAPY_JS_OK;
      }
      if (lval && (is_compound_assign(vm->cur.kind) ||
                   vm->cur.kind == TOK_PLUS_PLUS ||
                   vm->cur.kind == TOK_MINUS_MINUS)) {
        lval->kind = LVAL_INDEX;
        lval->obj = *out;
        lval->index_val = idx_v;
      }
      capy_js_val_undef(&res);
      if (out->kind == CAPY_JSV_ARRAY) {
        if (capy_js_array_get(vm, out->u.idx, capy_js_to_i64(vm, &idx_v),
                              &res) != CAPY_JS_OK) {
          return vm->error;
        }
      } else if (out->kind == CAPY_JSV_STRING) {
        size_t slen = 0;
        const char *sb = capy_js_val_bytes(vm, out, &slen);
        int64_t ii = capy_js_to_i64(vm, &idx_v);
        if (ii >= 0 && (size_t)ii < slen) {
          if (capy_js_alloc_string(vm, sb + (size_t)ii, 1u, &res) != CAPY_JS_OK) {
            return vm->error;
          }
        }
      } else {
        struct capy_js_val ks;
        const char *kb;
        size_t klen = 0;
        if (capy_js_to_string(vm, &idx_v, &ks) != CAPY_JS_OK) return vm->error;
        kb = capy_js_val_bytes(vm, &ks, &klen);
        if (capy_js_bridge_get_prop(vm, out, kb, klen, &res) != CAPY_JS_OK) {
          return vm->error;
        }
      }
      *out = res;
      continue;
    }
    /* TOK_DOT */
    {
      char prop[CAPY_JS_IDENT_MAX + 1u];
      size_t plen;
      if (lval) lval->kind = LVAL_NONE;
      capy_js_lex_next(vm);
      if (!tok_is_name(vm->cur.kind)) return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
      plen = vm->cur.len < CAPY_JS_IDENT_MAX ? vm->cur.len : CAPY_JS_IDENT_MAX;
      capy_js_copy_cstr(prop, sizeof(prop), vm->cur.text, plen);
      if (capy_js_bridge_is_blocked_prop(prop, plen)) {
        if (vm->report) vm->report->sandbox_violations++;
        return capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
      }
      capy_js_lex_next(vm);
      if (vm->cur.kind == TOK_LPAREN) {
        struct capy_js_val args[CAPY_JS_MAX_ARGS];
        size_t argc = 0;
        if (parse_call_args(vm, exec, args, &argc) != CAPY_JS_OK) return vm->error;
        if (exec) {
          struct capy_js_val res;
          capy_js_val_undef(&res);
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
          capy_js_val_undef(out);
          return CAPY_JS_OK;
        }
        if (lval && (is_compound_assign(vm->cur.kind) ||
                     vm->cur.kind == TOK_PLUS_PLUS ||
                     vm->cur.kind == TOK_MINUS_MINUS)) {
          lval->kind = LVAL_PROP;
          lval->obj = *out;
          capy_js_copy_cstr(lval->name, sizeof(lval->name), prop, plen);
          lval->name_len = plen;
        }
        {
          struct capy_js_val res;
          capy_js_val_undef(&res);
          if (capy_js_bridge_get_prop(vm, out, prop, plen, &res) != CAPY_JS_OK) {
            return vm->error;
          }
          *out = res;
        }
      }
    }
  }
  return vm->error;
}

static int eval_unary(struct capy_js_vm *vm, int exec, struct capy_js_val *out,
                      struct capy_js_lval *lval) {
  if (vm->cur.kind == TOK_PLUS_PLUS || vm->cur.kind == TOK_MINUS_MINUS) {
    enum capy_js_tok_kind op = vm->cur.kind;
    struct capy_js_lval lv;
    lv.kind = LVAL_NONE;
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_postfix(vm, exec, out, &lv) != CAPY_JS_OK) return vm->error;
    if (!exec) return CAPY_JS_OK;
    if (lv.kind == LVAL_NONE) return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
    {
      struct capy_js_val one, next_v;
      one.kind = CAPY_JSV_INT; one.u.i = 1;
      if (capy_js_apply_num_op(vm, op == TOK_PLUS_PLUS ? TOK_PLUS : TOK_MINUS,
                               out, &one, &next_v) != CAPY_JS_OK) {
        return vm->error;
      }
      if (lval_write(vm, &lv, &next_v) != CAPY_JS_OK) return vm->error;
      *out = next_v;
    }
    return CAPY_JS_OK;
  }
  if (vm->cur.kind == TOK_BANG || vm->cur.kind == TOK_MINUS ||
      vm->cur.kind == TOK_PLUS || vm->cur.kind == TOK_TILDE ||
      vm->cur.kind == TOK_KW_TYPEOF) {
    enum capy_js_tok_kind op = vm->cur.kind;
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_unary(vm, exec, out, NULL) != CAPY_JS_OK) return vm->error;
    if (!exec) return vm->error;
    if (op == TOK_BANG) {
      int b = !capy_js_to_bool(out);
      out->kind = CAPY_JSV_BOOL;
      out->u.i = b ? 1 : 0;
    } else if (op == TOK_TILDE) {
      int32_t v = (int32_t)capy_js_to_i64(vm, out);
      out->kind = CAPY_JSV_INT;
      out->u.i = (int64_t)(~v);
    } else if (op == TOK_MINUS) {
      if (out->kind == CAPY_JSV_INT) {
        out->u.i = (int64_t)(0ULL - (uint64_t)out->u.i);
      } else {
        capy_js_val_num(out, -capy_js_to_double(vm, out));
      }
    } else if (op == TOK_PLUS) {
      if (out->kind != CAPY_JSV_INT) {
        capy_js_val_num(out, capy_js_to_double(vm, out));
      }
    } else {
      const char *t = "undefined";
      if (out->kind == CAPY_JSV_INT || out->kind == CAPY_JSV_FLOAT) t = "number";
      else if (out->kind == CAPY_JSV_BOOL) t = "boolean";
      else if (out->kind == CAPY_JSV_STRING) t = "string";
      else if (out->kind == CAPY_JSV_FUNC || out->kind == CAPY_JSV_NATIVE_FN) t = "function";
      else if (out->kind != CAPY_JSV_UNDEFINED) t = "object";
      return capy_js_alloc_string(vm, t, capy_js_cstr_len(t), out);
    }
    return vm->error;
  }
  if (eval_postfix(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  if (vm->cur.kind == TOK_PLUS_PLUS || vm->cur.kind == TOK_MINUS_MINUS) {
    enum capy_js_tok_kind op = vm->cur.kind;
    capy_js_lex_next(vm);
    if (exec) {
      struct capy_js_val one, next_v, old_v = *out;
      if (!lval || lval->kind == LVAL_NONE) {
        return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
      }
      one.kind = CAPY_JSV_INT; one.u.i = 1;
      if (capy_js_apply_num_op(vm, op == TOK_PLUS_PLUS ? TOK_PLUS : TOK_MINUS,
                               &old_v, &one, &next_v) != CAPY_JS_OK) {
        return vm->error;
      }
      if (lval_write(vm, lval, &next_v) != CAPY_JS_OK) return vm->error;
      *out = old_v;
      lval->kind = LVAL_NONE;
    }
  }
  return vm->error;
}

static int eval_mul(struct capy_js_vm *vm, int exec, struct capy_js_val *out,
                    struct capy_js_lval *lval) {
  if (eval_unary(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind == TOK_STAR || vm->cur.kind == TOK_SLASH ||
         vm->cur.kind == TOK_PERCENT) {
    enum capy_js_tok_kind op = vm->cur.kind;
    struct capy_js_val rhs, res;
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_unary(vm, exec, &rhs, NULL) != CAPY_JS_OK) return vm->error;
    if (!exec) continue;
    if (capy_js_apply_num_op(vm, op, out, &rhs, &res) != CAPY_JS_OK) {
      return vm->error;
    }
    *out = res;
  }
  return vm->error;
}

static int eval_add(struct capy_js_vm *vm, int exec, struct capy_js_val *out,
                    struct capy_js_lval *lval) {
  if (eval_mul(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind == TOK_PLUS || vm->cur.kind == TOK_MINUS) {
    enum capy_js_tok_kind op = vm->cur.kind;
    struct capy_js_val rhs, res;
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_mul(vm, exec, &rhs, NULL) != CAPY_JS_OK) return vm->error;
    if (!exec) continue;
    if (op == TOK_PLUS &&
        (out->kind == CAPY_JSV_STRING || rhs.kind == CAPY_JSV_STRING)) {
      if (capy_js_concat_strings(vm, out, &rhs, &res) != CAPY_JS_OK) {
        return vm->error;
      }
      *out = res;
    } else {
      if (capy_js_apply_num_op(vm, op, out, &rhs, &res) != CAPY_JS_OK) {
      return vm->error;
    }
      *out = res;
    }
  }
  return vm->error;
}

static int eval_shift(struct capy_js_vm *vm, int exec, struct capy_js_val *out,
                      struct capy_js_lval *lval) {
  if (eval_add(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind == TOK_LSHIFT || vm->cur.kind == TOK_RSHIFT ||
         vm->cur.kind == TOK_URSHIFT) {
    enum capy_js_tok_kind op = vm->cur.kind;
    struct capy_js_val rhs;
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_add(vm, exec, &rhs, NULL) != CAPY_JS_OK) return vm->error;
    if (!exec) continue;
    {
      uint32_t sh = (uint32_t)capy_js_to_i64(vm, &rhs) & 31u;
      uint32_t ua = (uint32_t)capy_js_to_i64(vm, out);
      out->kind = CAPY_JSV_INT;
      if (op == TOK_LSHIFT) out->u.i = (int64_t)(int32_t)(ua << sh);
      else if (op == TOK_RSHIFT) out->u.i = (int64_t)((int32_t)ua >> sh);
      else out->u.i = (int64_t)(ua >> sh);
    }
  }
  return vm->error;
}

static int eval_rel(struct capy_js_vm *vm, int exec, struct capy_js_val *out,
                    struct capy_js_lval *lval) {
  if (eval_shift(vm, exec, out, lval) != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind == TOK_LT || vm->cur.kind == TOK_LE ||
         vm->cur.kind == TOK_GT || vm->cur.kind == TOK_GE) {
    enum capy_js_tok_kind op = vm->cur.kind;
    struct capy_js_val rhs;
    int res = 0;
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_shift(vm, exec, &rhs, NULL) != CAPY_JS_OK) return vm->error;
    if (!exec) continue;
    if (out->kind == CAPY_JSV_STRING && rhs.kind == CAPY_JSV_STRING) {
      size_t al = 0, bl = 0, i, m;
      const char *a = capy_js_val_bytes(vm, out, &al);
      const char *b = capy_js_val_bytes(vm, &rhs, &bl);
      int cmp = 0;
      m = al < bl ? al : bl;
      for (i = 0; i < m; i++) {
        if ((unsigned char)a[i] != (unsigned char)b[i]) {
          cmp = (unsigned char)a[i] < (unsigned char)b[i] ? -1 : 1;
          break;
        }
      }
      if (cmp == 0) cmp = al < bl ? -1 : (al > bl ? 1 : 0);
      if (op == TOK_LT) res = cmp < 0;
      else if (op == TOK_LE) res = cmp <= 0;
      else if (op == TOK_GT) res = cmp > 0;
      else res = cmp >= 0;
    } else {
      double da = capy_js_to_double(vm, out);
      double db = capy_js_to_double(vm, &rhs);
      if (!capy_js_isnan(da) && !capy_js_isnan(db)) {
        if (op == TOK_LT) res = da < db;
        else if (op == TOK_LE) res = da <= db;
        else if (op == TOK_GT) res = da > db;
        else res = da >= db;
      }
    }
    out->kind = CAPY_JSV_BOOL;
    out->u.i = res ? 1 : 0;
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
    eq = capy_js_val_strict_eq(vm, out, &rhs);
    if ((op == TOK_EQ || op == TOK_NE) && !eq) {
      if ((out->kind == CAPY_JSV_NULL && rhs.kind == CAPY_JSV_UNDEFINED) ||
          (out->kind == CAPY_JSV_UNDEFINED && rhs.kind == CAPY_JSV_NULL)) {
        eq = 1;
      } else if ((capy_js_val_is_num(out) || out->kind == CAPY_JSV_BOOL) &&
                 (capy_js_val_is_num(&rhs) || rhs.kind == CAPY_JSV_BOOL ||
                  rhs.kind == CAPY_JSV_STRING)) {
        double da = capy_js_to_double(vm, out);
        double db = capy_js_to_double(vm, &rhs);
        eq = (!capy_js_isnan(da) && !capy_js_isnan(db) && da == db);
      } else if (out->kind == CAPY_JSV_STRING &&
                 (capy_js_val_is_num(&rhs) || rhs.kind == CAPY_JSV_BOOL)) {
        double da = capy_js_to_double(vm, out);
        double db = capy_js_to_double(vm, &rhs);
        eq = (!capy_js_isnan(da) && !capy_js_isnan(db) && da == db);
      }
    }
    out->kind = CAPY_JSV_BOOL;
    out->u.i = (op == TOK_NE || op == TOK_STRICT_NE) ? (!eq) : eq;
  }
  return vm->error;
}

static int eval_bitwise(struct capy_js_vm *vm, int exec,
                        struct capy_js_val *out, struct capy_js_lval *lval,
                        enum capy_js_tok_kind target) {
  int rc = (target == TOK_AMP)
               ? eval_eq(vm, exec, out, lval)
               : eval_bitwise(vm, exec, out, lval,
                              target == TOK_CARET ? TOK_AMP : TOK_CARET);
  if (rc != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind == target) {
    struct capy_js_val rhs;
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    rc = (target == TOK_AMP)
             ? eval_eq(vm, exec, &rhs, NULL)
             : eval_bitwise(vm, exec, &rhs, NULL,
                            target == TOK_CARET ? TOK_AMP : TOK_CARET);
    if (rc != CAPY_JS_OK) return vm->error;
    if (!exec) continue;
    {
      int32_t a = (int32_t)capy_js_to_i64(vm, out);
      int32_t b = (int32_t)capy_js_to_i64(vm, &rhs);
      out->kind = CAPY_JSV_INT;
      out->u.i = (int64_t)(target == TOK_AMP ? (a & b)
                                             : (target == TOK_CARET ? (a ^ b)
                                                                    : (a | b)));
    }
  }
  return vm->error;
}

static int eval_and(struct capy_js_vm *vm, int exec, struct capy_js_val *out,
                    struct capy_js_lval *lval) {
  if (eval_bitwise(vm, exec, out, lval, TOK_PIPE) != CAPY_JS_OK) return vm->error;
  while (vm->cur.kind == TOK_AND_AND) {
    struct capy_js_val rhs;
    int truthy = exec && capy_js_to_bool(out);
    if (lval) lval->kind = LVAL_NONE;
    capy_js_lex_next(vm);
    if (eval_bitwise(vm, truthy, &rhs, NULL, TOK_PIPE) != CAPY_JS_OK) {
      return vm->error;
    }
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
    if (capy_js_eval_expr(vm, take_then, &a) != CAPY_JS_OK) return vm->error;
    if (!capy_js_expect(vm, TOK_COLON)) return vm->error;
    if (capy_js_eval_expr(vm, exec && !take_then, &b) != CAPY_JS_OK) {
      return vm->error;
    }
    if (exec) *out = take_then ? a : b;
  }
  return vm->error;
}

int capy_js_eval_expr(struct capy_js_vm *vm, int exec, struct capy_js_val *out) {
  struct capy_js_lval lval;
  int rc;
  if (vm->expr_depth >= 64u) return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_DEPTH);
  vm->expr_depth++;
  lval.kind = LVAL_NONE;
  rc = eval_ternary(vm, exec, out, &lval);
  if (rc == CAPY_JS_OK && is_assign_op(vm->cur.kind)) {
    enum capy_js_tok_kind op = vm->cur.kind;
    struct capy_js_val rhs, next_val;
    if (exec && lval.kind == LVAL_NONE) {
      vm->expr_depth--;
      return capy_js_fail(vm, CAPY_JS_ERR_SYNTAX);
    }
    capy_js_lex_next(vm);
    capy_js_val_undef(&rhs);
    if (capy_js_eval_expr(vm, exec, &rhs) != CAPY_JS_OK) {
      vm->expr_depth--;
      return vm->error;
    }
    if (exec) {
      if (op == TOK_ASSIGN) {
        next_val = rhs;
      } else if (op == TOK_PLUS_ASSIGN &&
                 (out->kind == CAPY_JSV_STRING || rhs.kind == CAPY_JSV_STRING)) {
        if (capy_js_concat_strings(vm, out, &rhs, &next_val) != CAPY_JS_OK) {
          vm->expr_depth--;
          return vm->error;
        }
      } else {
        if (capy_js_apply_num_op(vm, op, out, &rhs, &next_val) != CAPY_JS_OK) {
          vm->expr_depth--;
          return vm->error;
        }
      }
      if (lval_write(vm, &lval, &next_val) != CAPY_JS_OK) {
        vm->expr_depth--;
        return vm->error;
      }
      *out = next_val;
    }
  }
  vm->expr_depth--;
  return vm->error;
}
