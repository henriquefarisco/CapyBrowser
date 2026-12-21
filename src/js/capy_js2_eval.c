/*
 * CapyJS 2.0: expressions, property/setter/method dispatch, calls, classes,
 * arrows, templates, optional chaining, nullish coalescing and delete.
 */
#include "capy_js2_eval_internal.h"

#include <string.h>

int j2_charge(struct j2_vm *vm) {
  if (++vm->steps > vm->max_steps) {
    j2_throw_err(vm, "RangeError", "Execution step budget exceeded");
    return 0;
  }
  if ((vm->steps & 0x3FFFu) == 0u && vm->hooks.yield)
    vm->hooks.yield(vm->hooks.user_ctx);
  return 1;
}

static double j2_typed_get(const struct j2_typed *t, size_t idx) {
  if (t->elem_kind == 1) return (double)t->bytes[idx];
  if (t->elem_kind == 4) return (double)((int32_t *)t->bytes)[idx];
  if (t->elem_kind == 5) return (double)((float *)t->bytes)[idx];
  return ((double *)t->bytes)[idx];
}

static void j2_typed_set(struct j2_typed *t, size_t idx, double dv) {
  if (t->elem_kind == 1) t->bytes[idx] = (uint8_t)dv;
  else if (t->elem_kind == 4) ((int32_t *)t->bytes)[idx] = (int32_t)dv;
  else if (t->elem_kind == 5) ((float *)t->bytes)[idx] = (float)dv;
  else ((double *)t->bytes)[idx] = dv;
}

struct j2_val j2_get_prop(struct j2_vm *vm, struct j2_val obj, const char *k,
                          size_t klen) {
  if (obj.kind == J2_STR) {
    struct j2_str *s = (struct j2_str *)obj.u.ptr;
    double di = 0.0;
    if (j2_mem_eq_ci(k, klen, "length")) return j2_v_num((double)s->len);
    if (j2_parse_num(k, klen, &di) && di >= 0.0 && (size_t)di < s->len)
      return j2_v_str(j2_str_new(vm, &s->data[(size_t)di], 1u));
    return j2_v_undef();
  }
  if (obj.kind == J2_ARR) {
    struct j2_arr *a = (struct j2_arr *)obj.u.ptr;
    double di = 0.0;
    if (j2_mem_eq_ci(k, klen, "length")) return j2_v_num((double)a->len);
    if (j2_parse_num(k, klen, &di) && di >= 0.0 && j2_floor(di) == di)
      return j2_arr_get(a, (size_t)di);
    return j2_v_undef();
  }
  if (obj.kind == J2_TYPED) {
    struct j2_typed *t = (struct j2_typed *)obj.u.ptr;
    double di = 0.0;
    if (j2_mem_eq_ci(k, klen, "length")) return j2_v_num((double)t->len);
    if (j2_mem_eq_ci(k, klen, "bytelength"))
      return j2_v_num((double)(t->len * (t->elem_kind == 5 ? 4u : (size_t)t->elem_kind)));
    if (j2_parse_num(k, klen, &di) && di >= 0.0 && (size_t)di < t->len)
      return j2_v_num(j2_typed_get(t, (size_t)di));
    return j2_v_undef();
  }
  if (obj.kind == J2_MAP || obj.kind == J2_SET)
    return j2_mem_eq_ci(k, klen, "size")
               ? j2_v_num((double)((struct j2_map *)obj.u.ptr)->count)
               : j2_v_undef();
  if (obj.kind == J2_FN) {
    struct j2_fn *f = (struct j2_fn *)obj.u.ptr;
    if (j2_mem_eq_ci(k, klen, "prototype") && f->prototype) return j2_v_obj(f->prototype);
    if (j2_mem_eq_ci(k, klen, "name") && f->name) return j2_v_str(f->name);
    if (j2_mem_eq_ci(k, klen, "length")) return j2_v_num((double)f->param_count);
    if (f->static_obj) return j2_obj_get(vm, f->static_obj, k, klen);
    return j2_v_undef();
  }
  if (obj.kind == J2_NATFN) {
    struct j2_obj *ns = NULL;
    if (obj.u.nat.id == J2N_PROMISE_CTOR) ns = vm->promise_ns;
    else if (obj.u.nat.id == J2N_DATE_CTOR) ns = vm->date_ns;
    if (ns) return j2_obj_get(vm, ns, k, klen);
    if (obj.u.nat.id == J2N_URL_CTOR) {
      if (j2_mem_eq_ci(k, klen, "createobjecturl"))
        return j2_v_nat(J2N_URL_CREATE_OBJ, 0u, 0u);
      if (j2_mem_eq_ci(k, klen, "revokeobjecturl"))
        return j2_v_nat(J2N_URL_REVOKE_OBJ, 0u, 0u);
    }
    if (obj.u.nat.id == J2N_MEDIA_SOURCE_CTOR && j2_mem_eq_ci(k, klen, "istypesupported"))
      return j2_v_nat(J2N_MS_IS_SUPPORTED, 0u, 0u);
    if (obj.u.nat.id == J2N_SYMBOL_CTOR) {
      struct j2_val s; memset(&s, 0, sizeof(s)); s.kind = J2_SYMBOL;
      if (j2_mem_eq_ci(k, klen, "iterator")) { s.u.dom_node = 1u; return s; }
      if (j2_mem_eq_ci(k, klen, "tostringtag")) { s.u.dom_node = 2u; return s; }
    }
    return j2_v_undef();
  }
  if (obj.kind == J2_OBJ) {
    struct j2_obj *o = (struct j2_obj *)obj.u.ptr;
    struct j2_val wv = j2_webapi_get_prop(vm, o, k, klen);
    if (wv.kind != J2_UNDEF) return wv;
    wv = j2_dom_get_prop(vm, o, k, klen);
    if (wv.kind != J2_UNDEF) return wv;
    return j2_obj_get(vm, o, k, klen);
  }
  return j2_v_undef();
}

void j2_set_prop(struct j2_vm *vm, struct j2_val obj, const char *k,
                 size_t klen, struct j2_val val) {
  if (obj.kind == J2_ARR) {
    double di = 0.0;
    if (j2_parse_num(k, klen, &di) && di >= 0.0 && j2_floor(di) == di)
      j2_arr_set(vm, (struct j2_arr *)obj.u.ptr, (size_t)di, val);
    else if (j2_mem_eq_ci(k, klen, "length")) {
      size_t nl = (size_t)j2_to_num(val);
      if (nl < ((struct j2_arr *)obj.u.ptr)->len) ((struct j2_arr *)obj.u.ptr)->len = nl;
    }
    return;
  }
  if (obj.kind == J2_TYPED) {
    struct j2_typed *t = (struct j2_typed *)obj.u.ptr;
    double di = 0.0;
    if (j2_parse_num(k, klen, &di) && di >= 0.0 && (size_t)di < t->len)
      j2_typed_set(t, (size_t)di, j2_to_num(val));
    return;
  }
  if (obj.kind == J2_FN) {
    struct j2_fn *f = (struct j2_fn *)obj.u.ptr;
    if (!f->static_obj) f->static_obj = j2_obj_new(vm, NULL);
    j2_obj_set(vm, f->static_obj, k, klen, val);
    return;
  }
  if (obj.kind == J2_OBJ) {
    struct j2_obj *o = (struct j2_obj *)obj.u.ptr;
    struct j2_prop *pr = NULL;
    if (j2_obj_get_raw(o, k, klen, NULL, &pr) && pr) {
      if (pr->has_set) { (void)j2_call(vm, pr->setter, obj, &val, 1u); return; }
      if (pr->is_const) return;
    }
    if (j2_webapi_set_prop(vm, o, k, klen, val)) return;
    j2_dom_set_prop(vm, o, k, klen, val);
  }
}

struct j2_val j2_call_method(struct j2_vm *vm, struct j2_val obj,
                             const char *k, size_t klen,
                             const struct j2_val *args, size_t argc) {
  if (obj.kind == J2_ARR) {
    struct j2_val r = j2_stdlib_call_arr(vm, (struct j2_arr *)obj.u.ptr, k, klen, args, argc);
    if (r.kind != J2_UNDEF || j2_mem_eq_ci(k, klen, "pop") || j2_mem_eq_ci(k, klen, "shift") ||
        j2_mem_eq_ci(k, klen, "foreach") || j2_mem_eq_ci(k, klen, "find"))
      return r;
  }
  if (obj.kind == J2_STR) return j2_stdlib_call_str(vm, (struct j2_str *)obj.u.ptr, k, klen, args, argc);
  if (obj.kind == J2_REGEX) return j2_stdlib_call_re(vm, (struct j2_regex *)obj.u.ptr, k, klen, args, argc);
  if (obj.kind == J2_MAP || obj.kind == J2_SET)
    return j2_stdlib_call_map(vm, (struct j2_map *)obj.u.ptr, k, klen, args, argc);
  if (obj.kind == J2_PROMISE)
    return j2_stdlib_call_promise(vm, (struct j2_promise *)obj.u.ptr, k, klen, args, argc);
  if (obj.kind == J2_TYPED)
    return j2_stdlib_call_typed(vm, (struct j2_typed *)obj.u.ptr, k, klen, args, argc);
  if (obj.kind == J2_FN) {
    if (j2_mem_eq_ci(k, klen, "call"))
      return j2_call(vm, obj, argc ? args[0] : j2_v_undef(), argc > 1u ? args + 1u : NULL,
                     argc > 1u ? argc - 1u : 0u);
    if (j2_mem_eq_ci(k, klen, "apply") && argc >= 2u && args[1].kind == J2_ARR) {
      struct j2_arr *a = (struct j2_arr *)args[1].u.ptr;
      return j2_call(vm, obj, args[0], a->items, a->len);
    }
    if (j2_mem_eq_ci(k, klen, "bind")) {
      struct j2_fn *src = (struct j2_fn *)obj.u.ptr;
      struct j2_fn *bf = j2_fn_new(vm);
      *bf = *src;
      bf->hdr.kind = J2_FN;
      bf->has_bound_this = 1;
      bf->bound_this = argc ? args[0] : j2_v_undef();
      if (argc > 1u) {
        size_t i;
        bf->bound_argc = argc - 1u;
        bf->bound_args = (struct j2_val *)j2_raw_alloc(vm, bf->bound_argc * sizeof(*bf->bound_args));
        for (i = 0u; i < bf->bound_argc; ++i) bf->bound_args[i] = args[i + 1u];
      }
      return j2_v_fn(bf);
    }
  }
  if (obj.kind == J2_NATFN) {
    struct j2_obj *ns = NULL;
    struct j2_val own;
    if (obj.u.nat.id == J2N_PROMISE_CTOR) ns = vm->promise_ns;
    else if (obj.u.nat.id == J2N_DATE_CTOR) ns = vm->date_ns;
    if (ns && j2_obj_get_raw(ns, k, klen, &own, NULL) &&
        (own.kind == J2_FN || own.kind == J2_NATFN))
      return j2_call(vm, own, obj, args, argc);
    if (obj.u.nat.id == J2N_URL_CTOR && j2_mem_eq_ci(k, klen, "createobjecturl"))
      return j2_webapi_call_nat(vm, J2N_URL_CREATE_OBJ, 0u, 0u, args, argc);
    if (obj.u.nat.id == J2N_URL_CTOR && j2_mem_eq_ci(k, klen, "revokeobjecturl"))
      return j2_webapi_call_nat(vm, J2N_URL_REVOKE_OBJ, 0u, 0u, args, argc);
    if (obj.u.nat.id == J2N_MEDIA_SOURCE_CTOR && j2_mem_eq_ci(k, klen, "istypesupported"))
      return j2_webapi_call_nat(vm, J2N_MS_IS_SUPPORTED, 0u, 0u, args, argc);
    return j2_v_undef();
  }
  if (obj.kind == J2_OBJ) {
    struct j2_obj *o = (struct j2_obj *)obj.u.ptr;
    struct j2_val own;
    if (j2_obj_get_raw(o, k, klen, &own, NULL) &&
        (own.kind == J2_FN || own.kind == J2_NATFN))
      return j2_call(vm, own, obj, args, argc);
    own = j2_webapi_call_method(vm, o, k, klen, args, argc);
    if (own.kind != J2_UNDEF) return own;
    own = j2_dom_call_method(vm, o, k, klen, args, argc);
    if (own.kind != J2_UNDEF) return own;
    return j2_stdlib_call_obj(vm, o, k, klen, args, argc);
  }
  return j2_v_undef();
}

struct j2_val j2_call(struct j2_vm *vm, struct j2_val fn, struct j2_val this_v,
                      const struct j2_val *args, size_t argc) {
  if (vm->depth >= J2_MAX_CALL_DEPTH) {
    j2_throw_err(vm, "RangeError", "Maximum call stack size exceeded");
    return j2_v_undef();
  }
  if (fn.kind == J2_NATFN) {
    if (fn.u.nat.id >= J2N_FETCH || fn.u.nat.id == J2N_CONSOLE_LOG ||
        fn.u.nat.id == J2N_PROMISE_RESOLVE_CB || fn.u.nat.id == J2N_PROMISE_REJECT_CB)
      return j2_dom_call_nat(vm, fn.u.nat.id, fn.u.nat.aux, fn.u.nat.node, args, argc);
    return j2_stdlib_call_nat(vm, fn.u.nat.id, fn.u.nat.aux, this_v, args, argc);
  }
  if (fn.kind == J2_FN) {
    struct j2_fn *f = (struct j2_fn *)fn.u.ptr;
    struct j2_env *saved_env = vm->cur_env;
    struct j2_val saved_this = vm->cur_this;
    struct j2_obj *saved_sp = vm->cur_super_proto;
    struct j2_fn *saved_sc = vm->cur_super_ctor;
    int saved_flow = vm->flow;
    struct j2_val comb_args[32];
    const struct j2_val *eff_args = args;
    size_t eff_argc = argc, i;
    struct j2_env *call_env = j2_env_new(vm, f->closure ? f->closure : vm->global_env);
    struct j2_val res = j2_v_undef();
    if (f->bound_argc > 0u) {
      eff_argc = 0u;
      for (i = 0u; i < f->bound_argc && eff_argc < 32u; ++i) comb_args[eff_argc++] = f->bound_args[i];
      for (i = 0u; i < argc && eff_argc < 32u; ++i) comb_args[eff_argc++] = args[i];
      eff_args = comb_args;
    }
    vm->depth++;
    vm->cur_env = call_env;
    if (!f->is_arrow) vm->cur_this = f->has_bound_this ? f->bound_this : this_v;
    if (f->super_ctor) vm->cur_super_proto = f->super_ctor;
    for (i = 0u; i < f->param_count; ++i) {
      struct j2_val av = j2_v_undef();
      if ((int)i == f->rest_idx) {
        struct j2_arr *ra = j2_arr_new(vm, eff_argc > i ? eff_argc - i : 4u);
        size_t k;
        for (k = i; k < eff_argc; ++k) j2_arr_push(vm, ra, eff_args[k]);
        av = j2_v_arr(ra);
      } else if (i < eff_argc) {
        av = eff_args[i];
      } else if (f->def_src && f->def_src[i] && f->def_len[i] > 0u) {
        struct j2_lx dlx;
        memset(&dlx, 0, sizeof(dlx));
        dlx.s = f->def_src[i]; dlx.len = f->def_len[i]; dlx.allow_re = 1;
        j2_lx_next(&dlx);
        av = j2_ev_expr(vm, &dlx, 0);
      }
      j2_env_def(vm, call_env, f->params[i]->data, f->params[i]->len, av, 0);
    }
    vm->flow = 0;
    {
      struct j2_lx blx;
      memset(&blx, 0, sizeof(blx));
      blx.s = f->body_src; blx.len = f->body_len; blx.allow_re = 1;
      j2_lx_next(&blx);
      if (f->is_expr_body) {
        res = j2_ev_expr(vm, &blx, 0);
      } else {
        while (blx.cur.k != TK_EOF && vm->flow == 0) j2_ev_stmt(vm, &blx);
        if (vm->flow == 1) res = vm->flow_val;
      }
    }
    if (vm->flow == 4) {
      struct j2_val err = vm->thrown_val;
      vm->cur_env = saved_env; vm->cur_this = saved_this;
      vm->cur_super_proto = saved_sp; vm->cur_super_ctor = saved_sc;
      vm->depth--;
      if (f->is_async) {
        struct j2_promise *p = j2_promise_new(vm);
        struct j2_val pv;
        vm->flow = saved_flow;
        j2_promise_reject(vm, p, err);
        pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr; return pv;
      }
      return j2_v_undef();
    }
    vm->flow = saved_flow;
    vm->cur_env = saved_env; vm->cur_this = saved_this;
    vm->cur_super_proto = saved_sp; vm->cur_super_ctor = saved_sc;
    vm->depth--;
    if (f->is_async) {
      struct j2_promise *p = j2_promise_new(vm);
      struct j2_val pv;
      j2_promise_resolve(vm, p, res);
      pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr; return pv;
    }
    return res;
  }
  return j2_v_undef();
}

struct j2_val j2_construct(struct j2_vm *vm, struct j2_val ctor,
                           const struct j2_val *args, size_t argc) {
  if (ctor.kind == J2_NATFN) return j2_call(vm, ctor, j2_v_undef(), args, argc);
  if (ctor.kind == J2_FN) {
    struct j2_fn *f = (struct j2_fn *)ctor.u.ptr;
    struct j2_obj *inst = j2_obj_new(vm, f->prototype);
    struct j2_val r;
    if (f->body_len == 0u && f->super_ctor_fn)
      (void)j2_call(vm, j2_v_fn(f->super_ctor_fn), j2_v_obj(inst), args, argc);
    r = j2_call(vm, ctor, j2_v_obj(inst), args, argc);
    if (r.kind == J2_OBJ) return r;
    return j2_v_obj(inst);
  }
  return j2_v_undef();
}

static struct j2_fn *parse_fn_def(struct j2_vm *vm, struct j2_lx *lx,
                                  int is_async, int is_method,
                                  struct j2_obj *super_proto) {
  struct j2_fn *f = j2_fn_new(vm);
  struct j2_str *tmp_p[16];
  const char *tmp_ds[16];
  size_t tmp_dl[16], pc = 0u, bs, be;
  f->is_async = is_async;
  f->closure = vm->cur_env;
  f->prototype = j2_obj_new(vm, super_proto);
  if (super_proto) f->super_ctor = super_proto;
  if (!is_method && lx->cur.k == TK_ID) {
    f->name = j2_str_new(vm, lx->cur.p, lx->cur.len);
    j2_lx_next(lx);
  }
  if (lx->cur.k == TK_LP) {
    j2_lx_next(lx);
    while (lx->cur.k != TK_RP && lx->cur.k != TK_EOF && pc < 16u) {
      if (lx->cur.k == TK_ELLIP) { f->rest_idx = (int)pc; j2_lx_next(lx); }
      if (lx->cur.k != TK_ID) break;
      tmp_p[pc] = j2_str_new(vm, lx->cur.p, lx->cur.len);
      tmp_ds[pc] = NULL; tmp_dl[pc] = 0u;
      j2_lx_next(lx);
      if (lx->cur.k == TK_EQ) {
        int pd = 0, bd = 0;
        j2_lx_next(lx);
        tmp_ds[pc] = lx->cur.p;
        while (lx->cur.k != TK_EOF) {
          if (lx->cur.k == TK_LP) pd++;
          else if (lx->cur.k == TK_RP) { if (pd == 0) break; pd--; }
          else if (lx->cur.k == TK_LB) bd++;
          else if (lx->cur.k == TK_RB && bd > 0) bd--;
          else if (lx->cur.k == TK_COMMA && pd == 0 && bd == 0) break;
          j2_lx_next(lx);
        }
        tmp_dl[pc] = (size_t)(lx->cur.p - tmp_ds[pc]);
      }
      pc++;
      if (lx->cur.k == TK_COMMA) j2_lx_next(lx);
    }
    if (lx->cur.k == TK_RP) j2_lx_next(lx);
  }
  f->param_count = pc;
  if (pc > 0u) {
    f->params = (struct j2_str **)j2_raw_alloc(vm, pc * sizeof(*f->params));
    f->def_src = (const char **)j2_raw_alloc(vm, pc * sizeof(*f->def_src));
    f->def_len = (size_t *)j2_raw_alloc(vm, pc * sizeof(*f->def_len));
    memcpy(f->params, tmp_p, pc * sizeof(*f->params));
    memcpy(f->def_src, tmp_ds, pc * sizeof(*f->def_src));
    memcpy(f->def_len, tmp_dl, pc * sizeof(*f->def_len));
  }
  if (lx->cur.k == TK_LB) {
    int d = 1;
    j2_lx_next(lx);
    bs = (size_t)(lx->cur.p - lx->s);
    while (lx->cur.k != TK_EOF && d > 0) {
      if (lx->cur.k == TK_LB) d++;
      else if (lx->cur.k == TK_RB) d--;
      if (d > 0) j2_lx_next(lx);
    }
    be = (size_t)(lx->cur.p - lx->s);
    if (lx->cur.k == TK_RB) j2_lx_next(lx);
    f->body_src = lx->s + bs;
    f->body_len = (be >= bs) ? (be - bs) : 0u;
    f->is_expr_body = 0;
  }
  return f;
}

struct j2_fn *j2_parse_fn_pub(struct j2_vm *vm, struct j2_lx *lx, int is_async) {
  return parse_fn_def(vm, lx, is_async, 0, NULL);
}

struct j2_fn *j2_parse_class_pub(struct j2_vm *vm, struct j2_lx *lx, int bind_env) {
  struct j2_str *cname = NULL;
  struct j2_obj *super_proto = NULL;
  struct j2_fn *super_fn = NULL, *ctor_fn = NULL;
  if (lx->cur.k == TK_ID) { cname = j2_str_new(vm, lx->cur.p, lx->cur.len); j2_lx_next(lx); }
  if (j2_tk_kw(&lx->cur, "extends")) {
    struct j2_val sv;
    j2_lx_next(lx);
    sv = j2_ev_expr(vm, lx, 15);
    if (sv.kind == J2_FN) {
      super_fn = (struct j2_fn *)sv.u.ptr;
      super_proto = super_fn->prototype;
    }
  }
  ctor_fn = j2_fn_new(vm);
  ctor_fn->name = cname;
  ctor_fn->closure = vm->cur_env;
  ctor_fn->prototype = j2_obj_new(vm, super_proto);
  ctor_fn->super_ctor = super_proto;
  ctor_fn->super_ctor_fn = super_fn;
  ctor_fn->body_src = "";
  if (lx->cur.k == TK_LB) {
    j2_lx_next(lx);
    while (lx->cur.k != TK_RB && lx->cur.k != TK_EOF) {
      int is_static = 0, is_async = 0;
      struct j2_str *mname;
      struct j2_fn *mf;
      if (j2_tk_kw(&lx->cur, "static")) { is_static = 1; j2_lx_next(lx); }
      if (j2_tk_kw(&lx->cur, "async")) { is_async = 1; j2_lx_next(lx); }
      if (lx->cur.k != TK_ID) { j2_lx_next(lx); continue; }
      mname = j2_str_new(vm, lx->cur.p, lx->cur.len);
      j2_lx_next(lx);
      mf = parse_fn_def(vm, lx, is_async, 1, super_proto);
      mf->name = mname;
      if (j2_str_eq_c(mname, "constructor")) {
        mf->prototype = ctor_fn->prototype;
        mf->super_ctor = super_proto;
        mf->super_ctor_fn = super_fn;
        mf->static_obj = ctor_fn->static_obj;
        ctor_fn = mf;
        ctor_fn->name = cname;
      } else if (is_static) {
        if (!ctor_fn->static_obj) ctor_fn->static_obj = j2_obj_new(vm, NULL);
        j2_obj_set(vm, ctor_fn->static_obj, mname->data, mname->len, j2_v_fn(mf));
      } else {
        j2_obj_set(vm, ctor_fn->prototype, mname->data, mname->len, j2_v_fn(mf));
      }
    }
    if (lx->cur.k == TK_RB) j2_lx_next(lx);
  }
  if (bind_env && cname)
    j2_env_def(vm, vm->cur_env, cname->data, cname->len, j2_v_fn(ctor_fn), 0);
  return ctor_fn;
}

static struct j2_val eval_template(struct j2_vm *vm, const char *s, size_t len) {
  struct j2_str *out = j2_str_c(vm, "");
  size_t i = 0u, st = 0u;
  while (i < len) {
    if (s[i] == '\\' && i + 1u < len) {
      char ch;
      if (i > st) out = j2_str_cat(vm, out, j2_str_new(vm, s + st, i - st));
      i++;
      ch = s[i] == 'n' ? '\n' : s[i] == 't' ? '\t' : s[i];
      out = j2_str_cat(vm, out, j2_str_new(vm, &ch, 1u));
      st = ++i;
    } else if (s[i] == '$' && i + 1u < len && s[i + 1u] == '{') {
      size_t es, ee;
      int d = 1;
      struct j2_lx elx;
      if (i > st) out = j2_str_cat(vm, out, j2_str_new(vm, s + st, i - st));
      i += 2u; es = i;
      while (i < len && d > 0) {
        if (s[i] == '{') d++;
        else if (s[i] == '}') d--;
        if (d > 0) i++;
      }
      ee = i;
      if (i < len) i++;
      memset(&elx, 0, sizeof(elx));
      elx.s = s + es; elx.len = ee - es; elx.allow_re = 1;
      j2_lx_next(&elx);
      out = j2_str_cat(vm, out, j2_to_str(vm, j2_ev_expr(vm, &elx, 0)));
      st = i;
    } else i++;
  }
  if (i > st) out = j2_str_cat(vm, out, j2_str_new(vm, s + st, i - st));
  return j2_v_str(out);
}

static struct j2_val ev_args_call(struct j2_vm *vm, struct j2_lx *lx,
                                  struct j2_val callee, struct j2_val this_v,
                                  int is_new, int is_method,
                                  const char *mname, size_t mlen) {
  struct j2_val args[24];
  size_t argc = 0u;
  if (lx->cur.k == TK_LP) {
    j2_lx_next(lx);
    while (lx->cur.k != TK_RP && lx->cur.k != TK_EOF && argc < 24u) {
      if (lx->cur.k == TK_ELLIP) {
        struct j2_val sv;
        j2_lx_next(lx);
        sv = j2_ev_expr(vm, lx, 2);
        if (sv.kind == J2_ARR) {
          struct j2_arr *a = (struct j2_arr *)sv.u.ptr;
          size_t i;
          for (i = 0u; i < a->len && argc < 24u; ++i) args[argc++] = a->items[i];
        }
      } else args[argc++] = j2_ev_expr(vm, lx, 2);
      if (lx->cur.k == TK_COMMA) j2_lx_next(lx);
      else break;
    }
    if (lx->cur.k == TK_RP) j2_lx_next(lx);
  }
  if (is_new) return j2_construct(vm, callee, args, argc);
  if (is_method) return j2_call_method(vm, this_v, mname, mlen, args, argc);
  return j2_call(vm, callee, this_v, args, argc);
}

static int try_parse_arrow(struct j2_vm *vm, struct j2_lx *lx, struct j2_val *out) {
  struct j2_lx save = *lx;
  struct j2_str *tmp_p[16];
  size_t pc = 0u;
  if (lx->cur.k == TK_ID) {
    tmp_p[pc++] = j2_str_new(vm, lx->cur.p, lx->cur.len);
    j2_lx_next(lx);
    if (lx->cur.k != TK_ARROW) { *lx = save; return 0; }
  } else if (lx->cur.k == TK_LP) {
    j2_lx_next(lx);
    while (lx->cur.k != TK_RP && lx->cur.k != TK_EOF && pc < 16u) {
      if (lx->cur.k == TK_ELLIP) j2_lx_next(lx);
      if (lx->cur.k != TK_ID) { *lx = save; return 0; }
      tmp_p[pc++] = j2_str_new(vm, lx->cur.p, lx->cur.len);
      j2_lx_next(lx);
      if (lx->cur.k == TK_COMMA) j2_lx_next(lx);
      else if (lx->cur.k != TK_RP) { *lx = save; return 0; }
    }
    if (lx->cur.k != TK_RP) { *lx = save; return 0; }
    j2_lx_next(lx);
    if (lx->cur.k != TK_ARROW) { *lx = save; return 0; }
  } else return 0;
  j2_lx_next(lx);
  {
    struct j2_fn *f = j2_fn_new(vm);
    size_t bs, be;
    f->closure = vm->cur_env;
    f->is_arrow = 1;
    f->param_count = pc;
    if (pc > 0u) {
      f->params = (struct j2_str **)j2_raw_alloc(vm, pc * sizeof(*f->params));
      memcpy(f->params, tmp_p, pc * sizeof(*f->params));
    }
    if (lx->cur.k == TK_LB) {
      int d = 1;
      j2_lx_next(lx);
      bs = (size_t)(lx->cur.p - lx->s);
      while (lx->cur.k != TK_EOF && d > 0) {
        if (lx->cur.k == TK_LB) d++;
        else if (lx->cur.k == TK_RB) d--;
        if (d > 0) j2_lx_next(lx);
      }
      be = (size_t)(lx->cur.p - lx->s);
      if (lx->cur.k == TK_RB) j2_lx_next(lx);
      f->body_src = lx->s + bs; f->body_len = be >= bs ? be - bs : 0u;
      f->is_expr_body = 0;
    } else {
      int pd = 0, bd = 0, kd = 0;
      bs = (size_t)(lx->cur.p - lx->s);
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
      be = (size_t)(lx->cur.p - lx->s);
      f->body_src = lx->s + bs; f->body_len = be >= bs ? be - bs : 0u;
      f->is_expr_body = 1;
    }
    *out = j2_v_fn(f);
    return 1;
  }
}

static struct j2_val ev_primary(struct j2_vm *vm, struct j2_lx *lx) {
  struct j2_val av;
  if (!j2_charge(vm)) return j2_v_undef();
  if ((lx->cur.k == TK_ID || lx->cur.k == TK_LP) &&
      !j2_tk_kw(&lx->cur, "function") && !j2_tk_kw(&lx->cur, "async") &&
      !j2_tk_kw(&lx->cur, "await") && !j2_tk_kw(&lx->cur, "typeof") &&
      !j2_tk_kw(&lx->cur, "new") && !j2_tk_kw(&lx->cur, "true") &&
      !j2_tk_kw(&lx->cur, "false") && !j2_tk_kw(&lx->cur, "null") &&
      !j2_tk_kw(&lx->cur, "delete")) {
    if (try_parse_arrow(vm, lx, &av)) return av;
  }
  if (lx->cur.k == TK_NUM) { double n = lx->cur.num; j2_lx_next(lx); return j2_v_num(n); }
  if (lx->cur.k == TK_STR) {
    struct j2_str *s = j2_unescape_str(vm, lx->cur.p, lx->cur.len);
    j2_lx_next(lx); return j2_v_str(s);
  }
  if (lx->cur.k == TK_TMPL) {
    const char *tp = lx->cur.p; size_t tl = lx->cur.len;
    j2_lx_next(lx); return eval_template(vm, tp, tl);
  }
  if (lx->cur.k == TK_RE) {
    struct j2_regex *r = j2_regex_new(vm, lx->cur.p, lx->cur.len, lx->cur.flags, lx->cur.flen);
    struct j2_val v; memset(&v, 0, sizeof(v)); v.kind = J2_REGEX; v.u.ptr = &r->hdr;
    j2_lx_next(lx); return v;
  }
  if (j2_tk_kw(&lx->cur, "true")) { j2_lx_next(lx); return j2_v_bool(1); }
  if (j2_tk_kw(&lx->cur, "false")) { j2_lx_next(lx); return j2_v_bool(0); }
  if (j2_tk_kw(&lx->cur, "null")) { j2_lx_next(lx); return j2_v_null(); }
  if (j2_tk_kw(&lx->cur, "undefined")) { j2_lx_next(lx); return j2_v_undef(); }
  if (j2_tk_kw(&lx->cur, "this")) { j2_lx_next(lx); return vm->cur_this; }
  if (j2_tk_kw(&lx->cur, "super")) {
    j2_lx_next(lx);
    if (lx->cur.k == TK_DOT) {
      struct j2_str *m;
      j2_lx_next(lx);
      m = j2_str_new(vm, lx->cur.p, lx->cur.len);
      j2_lx_next(lx);
      if (lx->cur.k == TK_LP && vm->cur_super_proto)
        return ev_args_call(vm, lx, j2_obj_get(vm, vm->cur_super_proto, m->data, m->len),
                            vm->cur_this, 0, 0, NULL, 0u);
    }
    return j2_v_undef();
  }
  if (j2_tk_kw(&lx->cur, "async")) {
    j2_lx_next(lx);
    if (j2_tk_kw(&lx->cur, "function")) {
      j2_lx_next(lx); return j2_v_fn(parse_fn_def(vm, lx, 1, 0, NULL));
    }
    if (try_parse_arrow(vm, lx, &av) && av.kind == J2_FN) {
      ((struct j2_fn *)av.u.ptr)->is_async = 1; return av;
    }
    return j2_v_undef();
  }
  if (j2_tk_kw(&lx->cur, "await")) {
    struct j2_val v;
    j2_lx_next(lx);
    v = j2_ev_expr(vm, lx, 14);
    j2_drain_microtasks(vm);
    if (v.kind == J2_PROMISE) {
      struct j2_promise *p = (struct j2_promise *)v.u.ptr;
      if (p->state == 2) { j2_throw(vm, p->value); return j2_v_undef(); }
      return p->value;
    }
    return v;
  }
  if (j2_tk_kw(&lx->cur, "function")) {
    j2_lx_next(lx); return j2_v_fn(parse_fn_def(vm, lx, 0, 0, NULL));
  }
  if (j2_tk_kw(&lx->cur, "class")) {
    j2_lx_next(lx); return j2_v_fn(j2_parse_class_pub(vm, lx, 0));
  }
  if (j2_tk_kw(&lx->cur, "new")) {
    struct j2_val ctor;
    j2_lx_next(lx);
    ctor = ev_primary(vm, lx);
    while (lx->cur.k == TK_DOT) {
      j2_lx_next(lx);
      ctor = j2_get_prop(vm, ctor, lx->cur.p, lx->cur.len);
      j2_lx_next(lx);
    }
    return ev_args_call(vm, lx, ctor, j2_v_undef(), 1, 0, NULL, 0u);
  }
  if (lx->cur.k == TK_LP) {
    struct j2_val v;
    j2_lx_next(lx); v = j2_ev_expr(vm, lx, 0);
    if (lx->cur.k == TK_RP) j2_lx_next(lx);
    return v;
  }
  if (lx->cur.k == TK_LK) {
    struct j2_arr *a = j2_arr_new(vm, 8u);
    j2_lx_next(lx);
    while (lx->cur.k != TK_RK && lx->cur.k != TK_EOF) {
      if (lx->cur.k == TK_ELLIP) {
        struct j2_val sv;
        j2_lx_next(lx); sv = j2_ev_expr(vm, lx, 2);
        if (sv.kind == J2_ARR) {
          struct j2_arr *sa = (struct j2_arr *)sv.u.ptr;
          size_t i;
          for (i = 0u; i < sa->len; ++i) j2_arr_push(vm, a, sa->items[i]);
        }
      } else j2_arr_push(vm, a, j2_ev_expr(vm, lx, 2));
      if (lx->cur.k == TK_COMMA) j2_lx_next(lx);
      else break;
    }
    if (lx->cur.k == TK_RK) j2_lx_next(lx);
    return j2_v_arr(a);
  }
  if (lx->cur.k == TK_LB) {
    struct j2_obj *o = j2_obj_new(vm, NULL);
    j2_lx_next(lx);
    while (lx->cur.k != TK_RB && lx->cur.k != TK_EOF) {
      struct j2_str *k;
      struct j2_val v;
      if (lx->cur.k == TK_ELLIP) {
        j2_lx_next(lx); v = j2_ev_expr(vm, lx, 2);
        if (v.kind == J2_OBJ) {
          struct j2_obj *so = (struct j2_obj *)v.u.ptr;
          size_t i;
          for (i = 0u; i < so->cap; ++i)
            if (so->props[i].used && so->props[i].key)
              j2_obj_set(vm, o, so->props[i].key->data, so->props[i].key->len, so->props[i].val);
        }
      } else {
        if (lx->cur.k == TK_LK) {
          j2_lx_next(lx); k = j2_to_str(vm, j2_ev_expr(vm, lx, 0));
          if (lx->cur.k == TK_RK) j2_lx_next(lx);
        } else if (lx->cur.k == TK_STR) {
          k = j2_unescape_str(vm, lx->cur.p, lx->cur.len); j2_lx_next(lx);
        } else {
          k = j2_str_new(vm, lx->cur.p, lx->cur.len); j2_lx_next(lx);
        }
        if (lx->cur.k == TK_LP) {
          struct j2_fn *mf = parse_fn_def(vm, lx, 0, 1, NULL);
          mf->name = k; v = j2_v_fn(mf);
        } else if (lx->cur.k == TK_COLON) {
          j2_lx_next(lx); v = j2_ev_expr(vm, lx, 2);
        } else {
          v = j2_v_undef(); (void)j2_env_get(vm->cur_env, k->data, k->len, &v);
        }
        j2_obj_set(vm, o, k->data, k->len, v);
      }
      if (lx->cur.k == TK_COMMA) j2_lx_next(lx);
      else break;
    }
    if (lx->cur.k == TK_RB) j2_lx_next(lx);
    return j2_v_obj(o);
  }
  if (lx->cur.k == TK_ID) {
    struct j2_val v = j2_v_undef();
    const char *p = lx->cur.p; size_t l = lx->cur.len;
    j2_lx_next(lx);
    (void)j2_env_get(vm->cur_env, p, l, &v);
    return v;
  }
  return j2_v_undef();
}

static struct j2_val ev_assign_prop(struct j2_vm *vm, struct j2_lx *lx,
                                    struct j2_val obj, const char *k, size_t kl) {
  enum j2_tk op = lx->cur.k;
  struct j2_val nv;
  j2_lx_next(lx);
  if (op == TK_PP || op == TK_MM) {
    struct j2_val ov = j2_get_prop(vm, obj, k, kl);
    nv = j2_v_num(j2_to_num(ov) + (op == TK_PP ? 1.0 : -1.0));
    j2_set_prop(vm, obj, k, kl, nv);
    return ov;
  }
  nv = j2_ev_expr(vm, lx, 2);
  if (op == TK_PEQ) {
    struct j2_val ov = j2_get_prop(vm, obj, k, kl);
    nv = (ov.kind == J2_STR || nv.kind == J2_STR)
             ? j2_v_str(j2_str_cat(vm, j2_to_str(vm, ov), j2_to_str(vm, nv)))
             : j2_v_num(j2_to_num(ov) + j2_to_num(nv));
  } else if (op == TK_MEQ) {
    nv = j2_v_num(j2_to_num(j2_get_prop(vm, obj, k, kl)) - j2_to_num(nv));
  } else if (op == TK_SEQ) {
    nv = j2_v_num(j2_to_num(j2_get_prop(vm, obj, k, kl)) * j2_to_num(nv));
  }
  j2_set_prop(vm, obj, k, kl, nv);
  return nv;
}

static struct j2_val ev_postfix(struct j2_vm *vm, struct j2_lx *lx) {
  struct j2_val v = ev_primary(vm, lx);
  while (vm->flow == 0) {
    if (lx->cur.k == TK_DOT || lx->cur.k == TK_OPTCH) {
      int opt = (lx->cur.k == TK_OPTCH);
      j2_lx_next(lx);
      if (opt && (v.kind == J2_NULL || v.kind == J2_UNDEF)) {
        if (lx->cur.k == TK_LK) j2_lx_skip_balanced(lx, TK_LK, TK_RK);
        else if (lx->cur.k == TK_LP) j2_lx_skip_balanced(lx, TK_LP, TK_RP);
        else if (lx->cur.k == TK_ID) j2_lx_next(lx);
        while (lx->cur.k == TK_LP || lx->cur.k == TK_DOT ||
               lx->cur.k == TK_LK || lx->cur.k == TK_OPTCH) {
          if (lx->cur.k == TK_LP) j2_lx_skip_balanced(lx, TK_LP, TK_RP);
          else if (lx->cur.k == TK_LK) j2_lx_skip_balanced(lx, TK_LK, TK_RK);
          else { j2_lx_next(lx); if (lx->cur.k == TK_ID) j2_lx_next(lx); }
        }
        v = j2_v_undef(); continue;
      }
      if (lx->cur.k == TK_LK) {
        struct j2_str *ks;
        j2_lx_next(lx); ks = j2_to_str(vm, j2_ev_expr(vm, lx, 0));
        if (lx->cur.k == TK_RK) j2_lx_next(lx);
        if (lx->cur.k == TK_EQ || lx->cur.k == TK_PEQ || lx->cur.k == TK_MEQ ||
            lx->cur.k == TK_SEQ || lx->cur.k == TK_PP || lx->cur.k == TK_MM)
          return ev_assign_prop(vm, lx, v, ks->data, ks->len);
        v = j2_get_prop(vm, v, ks->data, ks->len);
      } else if (lx->cur.k == TK_LP) {
        v = ev_args_call(vm, lx, v, j2_v_undef(), 0, 0, NULL, 0u);
      } else if (lx->cur.k == TK_ID) {
        const char *mp = lx->cur.p; size_t ml = lx->cur.len;
        j2_lx_next(lx);
        if (lx->cur.k == TK_LP)
          v = ev_args_call(vm, lx, j2_v_undef(), v, 0, 1, mp, ml);
        else if (lx->cur.k == TK_EQ || lx->cur.k == TK_PEQ || lx->cur.k == TK_MEQ ||
                 lx->cur.k == TK_SEQ || lx->cur.k == TK_PP || lx->cur.k == TK_MM)
          return ev_assign_prop(vm, lx, v, mp, ml);
        else
          v = j2_get_prop(vm, v, mp, ml);
      }
    } else if (lx->cur.k == TK_LK) {
      struct j2_str *ks;
      j2_lx_next(lx); ks = j2_to_str(vm, j2_ev_expr(vm, lx, 0));
      if (lx->cur.k == TK_RK) j2_lx_next(lx);
      if (lx->cur.k == TK_EQ || lx->cur.k == TK_PEQ || lx->cur.k == TK_MEQ ||
          lx->cur.k == TK_SEQ || lx->cur.k == TK_PP || lx->cur.k == TK_MM)
        return ev_assign_prop(vm, lx, v, ks->data, ks->len);
      v = j2_get_prop(vm, v, ks->data, ks->len);
    } else if (lx->cur.k == TK_LP) {
      v = ev_args_call(vm, lx, v, j2_v_undef(), 0, 0, NULL, 0u);
    } else break;
  }
  return v;
}

static struct j2_val ev_unary(struct j2_vm *vm, struct j2_lx *lx) {
  if (lx->cur.k == TK_BANG) { j2_lx_next(lx); return j2_v_bool(!j2_to_bool(ev_unary(vm, lx))); }
  if (lx->cur.k == TK_MINUS) { j2_lx_next(lx); return j2_v_num(-j2_to_num(ev_unary(vm, lx))); }
  if (lx->cur.k == TK_PLUS) { j2_lx_next(lx); return j2_v_num(j2_to_num(ev_unary(vm, lx))); }
  if (lx->cur.k == TK_TILDE) { j2_lx_next(lx); return j2_v_num((double)(~(int32_t)j2_to_num(ev_unary(vm, lx)))); }
  if (j2_tk_kw(&lx->cur, "delete")) {
    struct j2_val base;
    j2_lx_next(lx);
    base = ev_primary(vm, lx);
    if (lx->cur.k == TK_DOT) {
      j2_lx_next(lx);
      if (base.kind == J2_OBJ && lx->cur.k == TK_ID)
        j2_obj_del((struct j2_obj *)base.u.ptr, lx->cur.p, lx->cur.len);
      j2_lx_next(lx);
    } else if (lx->cur.k == TK_LK) {
      struct j2_str *ks;
      j2_lx_next(lx); ks = j2_to_str(vm, j2_ev_expr(vm, lx, 0));
      if (lx->cur.k == TK_RK) j2_lx_next(lx);
      if (base.kind == J2_OBJ) j2_obj_del((struct j2_obj *)base.u.ptr, ks->data, ks->len);
    }
    return j2_v_bool(1);
  }
  if (j2_tk_kw(&lx->cur, "typeof")) {
    struct j2_val v;
    j2_lx_next(lx); v = ev_unary(vm, lx);
    switch (v.kind) {
    case J2_UNDEF: return j2_v_str(j2_str_c(vm, "undefined"));
    case J2_BOOL: return j2_v_str(j2_str_c(vm, "boolean"));
    case J2_NUM: return j2_v_str(j2_str_c(vm, "number"));
    case J2_STR: return j2_v_str(j2_str_c(vm, "string"));
    case J2_SYMBOL: return j2_v_str(j2_str_c(vm, "symbol"));
    case J2_FN:
    case J2_NATFN: return j2_v_str(j2_str_c(vm, "function"));
    default: return j2_v_str(j2_str_c(vm, "object"));
    }
  }
  if (j2_tk_kw(&lx->cur, "void")) { j2_lx_next(lx); (void)ev_unary(vm, lx); return j2_v_undef(); }
  return ev_postfix(vm, lx);
}

static int op_prec(const struct j2_tok *t) {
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
  case TK_ID:
    if (j2_tk_kw(t, "instanceof") || j2_tk_kw(t, "in")) return 9;
    return -1;
  default: return -1;
  }
}

struct j2_val j2_ev_expr(struct j2_vm *vm, struct j2_lx *lx, int min_prec) {
  struct j2_val lhs;
  if (min_prec == 0 && lx->cur.k == TK_ID) {
    struct j2_lx save = *lx;
    const char *np = lx->cur.p; size_t nl = lx->cur.len;
    j2_lx_next(lx);
    if (lx->cur.k == TK_EQ || lx->cur.k == TK_PEQ || lx->cur.k == TK_MEQ ||
        lx->cur.k == TK_SEQ || lx->cur.k == TK_DEQ || lx->cur.k == TK_CEQ ||
        lx->cur.k == TK_PP || lx->cur.k == TK_MM ||
        lx->cur.k == TK_AND_EQ || lx->cur.k == TK_OR_EQ || lx->cur.k == TK_NULL_EQ) {
      enum j2_tk op = lx->cur.k;
      struct j2_val cur = j2_v_undef(), nv;
      j2_lx_next(lx);
      (void)j2_env_get(vm->cur_env, np, nl, &cur);
      if (op == TK_PP) nv = j2_v_num(j2_to_num(cur) + 1.0);
      else if (op == TK_MM) nv = j2_v_num(j2_to_num(cur) - 1.0);
      else if (op == TK_EQ) nv = j2_ev_expr(vm, lx, 2);
      else if (op == TK_AND_EQ) nv = j2_to_bool(cur) ? j2_ev_expr(vm, lx, 2) : cur;
      else if (op == TK_OR_EQ) nv = j2_to_bool(cur) ? cur : j2_ev_expr(vm, lx, 2);
      else if (op == TK_NULL_EQ)
        nv = (cur.kind == J2_NULL || cur.kind == J2_UNDEF) ? j2_ev_expr(vm, lx, 2) : cur;
      else {
        struct j2_val rhs = j2_ev_expr(vm, lx, 2);
        if (op == TK_PEQ && (cur.kind == J2_STR || rhs.kind == J2_STR))
          nv = j2_v_str(j2_str_cat(vm, j2_to_str(vm, cur), j2_to_str(vm, rhs)));
        else if (op == TK_PEQ) nv = j2_v_num(j2_to_num(cur) + j2_to_num(rhs));
        else if (op == TK_MEQ) nv = j2_v_num(j2_to_num(cur) - j2_to_num(rhs));
        else if (op == TK_SEQ) nv = j2_v_num(j2_to_num(cur) * j2_to_num(rhs));
        else if (op == TK_DEQ) nv = j2_v_num(j2_to_num(cur) / j2_to_num(rhs));
        else nv = j2_v_num(j2_fmod(j2_to_num(cur), j2_to_num(rhs)));
      }
      if (!j2_env_assign(vm, vm->cur_env, np, nl, nv))
        j2_env_def(vm, vm->global_env, np, nl, nv, 0);
      return (op == TK_PP || op == TK_MM) ? cur : nv;
    }
    *lx = save;
  }

  lhs = ev_unary(vm, lx);
  while (vm->flow == 0) {
    int prec = op_prec(&lx->cur);
    enum j2_tk op;
    struct j2_val rhs;
    if (prec < min_prec) break;
    op = lx->cur.k;
    if (op == TK_AND) {
      j2_lx_next(lx); rhs = j2_ev_expr(vm, lx, prec + 1);
      lhs = j2_to_bool(lhs) ? rhs : lhs; continue;
    }
    if (op == TK_OR) {
      j2_lx_next(lx); rhs = j2_ev_expr(vm, lx, prec + 1);
      lhs = j2_to_bool(lhs) ? lhs : rhs; continue;
    }
    if (op == TK_NULLISH) {
      j2_lx_next(lx); rhs = j2_ev_expr(vm, lx, prec + 1);
      lhs = (lhs.kind == J2_NULL || lhs.kind == J2_UNDEF) ? rhs : lhs; continue;
    }
    if (j2_tk_kw(&lx->cur, "instanceof")) {
      struct j2_obj *curp = lhs.kind == J2_OBJ ? ((struct j2_obj *)lhs.u.ptr)->proto : NULL;
      int matched = 0;
      j2_lx_next(lx); rhs = j2_ev_expr(vm, lx, prec + 1);
      if (rhs.kind == J2_FN) {
        struct j2_obj *want = ((struct j2_fn *)rhs.u.ptr)->prototype;
        int d = 0;
        while (curp && d++ < 16) {
          if (curp == want) { matched = 1; break; }
          curp = curp->proto;
        }
      }
      lhs = j2_v_bool(matched); continue;
    }
    if (j2_tk_kw(&lx->cur, "in")) {
      struct j2_str *ks = j2_to_str(vm, lhs);
      j2_lx_next(lx); rhs = j2_ev_expr(vm, lx, prec + 1);
      lhs = j2_v_bool(rhs.kind == J2_OBJ &&
                      j2_obj_get_raw((struct j2_obj *)rhs.u.ptr, ks->data, ks->len, NULL, NULL));
      continue;
    }
    j2_lx_next(lx);
    rhs = j2_ev_expr(vm, lx, op == TK_POW ? prec : prec + 1);
    switch (op) {
    case TK_PLUS:
      lhs = (lhs.kind == J2_STR || rhs.kind == J2_STR)
                ? j2_v_str(j2_str_cat(vm, j2_to_str(vm, lhs), j2_to_str(vm, rhs)))
                : j2_v_num(j2_to_num(lhs) + j2_to_num(rhs));
      break;
    case TK_MINUS: lhs = j2_v_num(j2_to_num(lhs) - j2_to_num(rhs)); break;
    case TK_STAR: lhs = j2_v_num(j2_to_num(lhs) * j2_to_num(rhs)); break;
    case TK_SLASH: lhs = j2_v_num(j2_to_num(lhs) / j2_to_num(rhs)); break;
    case TK_MOD: lhs = j2_v_num(j2_fmod(j2_to_num(lhs), j2_to_num(rhs))); break;
    case TK_POW: lhs = j2_v_num(j2_pow(j2_to_num(lhs), j2_to_num(rhs))); break;
    case TK_LT: lhs = j2_v_bool(j2_to_num(lhs) < j2_to_num(rhs)); break;
    case TK_LE: lhs = j2_v_bool(j2_to_num(lhs) <= j2_to_num(rhs)); break;
    case TK_GT: lhs = j2_v_bool(j2_to_num(lhs) > j2_to_num(rhs)); break;
    case TK_GE: lhs = j2_v_bool(j2_to_num(lhs) >= j2_to_num(rhs)); break;
    case TK_EE: lhs = j2_v_bool(j2_loose_eq(lhs, rhs)); break;
    case TK_NE: lhs = j2_v_bool(!j2_loose_eq(lhs, rhs)); break;
    case TK_EEE: lhs = j2_v_bool(j2_strict_eq(lhs, rhs)); break;
    case TK_NEE: lhs = j2_v_bool(!j2_strict_eq(lhs, rhs)); break;
    case TK_AMP: lhs = j2_v_num((double)((int32_t)j2_to_num(lhs) & (int32_t)j2_to_num(rhs))); break;
    case TK_PIPE: lhs = j2_v_num((double)((int32_t)j2_to_num(lhs) | (int32_t)j2_to_num(rhs))); break;
    case TK_CARET: lhs = j2_v_num((double)((int32_t)j2_to_num(lhs) ^ (int32_t)j2_to_num(rhs))); break;
    case TK_SHL: lhs = j2_v_num((double)((int32_t)j2_to_num(lhs) << ((int32_t)j2_to_num(rhs) & 31))); break;
    case TK_SHR: lhs = j2_v_num((double)((int32_t)j2_to_num(lhs) >> ((int32_t)j2_to_num(rhs) & 31))); break;
    case TK_USHR: lhs = j2_v_num((double)((uint32_t)j2_to_num(lhs) >> ((int32_t)j2_to_num(rhs) & 31))); break;
    default: break;
    }
  }
  if (min_prec <= 2 && lx->cur.k == TK_Q) {
    struct j2_val tv, fv;
    j2_lx_next(lx); tv = j2_ev_expr(vm, lx, 2);
    if (lx->cur.k == TK_COLON) j2_lx_next(lx);
    fv = j2_ev_expr(vm, lx, 2);
    lhs = j2_to_bool(lhs) ? tv : fv;
  }
  return lhs;
}
