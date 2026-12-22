/*
 * CapyJS 2.0: Function & class parser (split from capy_js2_eval.c <= 900 LOC).
 */
#include "capy_js2_eval_int.h"

#include <string.h>

struct j2_fn *capy_j2_parse_fn_def(struct j2_vm *vm, struct j2_lx *lx,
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
        tmp_ds[pc] = (lx->cur.k == TK_STR || lx->cur.k == TK_TMPL ||
                      lx->cur.k == TK_RE)
                         ? (lx->cur.p - 1)
                         : lx->cur.p;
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
    bs = lx->pos;
    j2_lx_next(lx);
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
  return capy_j2_parse_fn_def(vm, lx, is_async, 0, NULL);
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
      mf = capy_j2_parse_fn_def(vm, lx, is_async, 1, super_proto);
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
