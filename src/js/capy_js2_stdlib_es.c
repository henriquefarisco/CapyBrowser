/*
 * CapyJS 2.0 (Wave 14): Modern ECMA-262 & DOM Living Standard helpers.
 * Implements: Object.defineProperties / getOwnPropertyDescriptor / setPrototypeOf,
 * Promise.any, Array.prototype.flat(depth) / flatMap / at,
 * Element.prototype.append / prepend / before / after / replaceWith /
 * full 4-position insertAdjacentHTML.
 * Pure C11 freestanding (zero libc malloc/stdio/libm).
 */
#include "capy_js2.h"
#include "capy_js2_dom_int.h"

#include <string.h>

static const char *const k_es_proto_m[] = {
  "toString", "toFixed", "valueOf", "hasOwnProperty", "propertyIsEnumerable",
  "slice", "splice", "push", "pop", "shift", "unshift", "join", "indexOf",
  "lastIndexOf", "includes", "forEach", "map", "filter", "reduce", "find",
  "findIndex", "some", "every", "sort", "flat", "flatMap", "at", "fill",
  "concat", "reverse", "substring", "substr", "startsWith", "endsWith",
  "split", "replace", "replaceAll", "match", "search", "trim", "trimStart",
  "trimEnd", "toUpperCase", "toLowerCase", "charAt", "charCodeAt",
  "codePointAt", "repeat", "padStart", "padEnd", "localeCompare", "test", "exec"
};

static uint16_t es_pm_idx(const char *m) {
  size_t i;
  for (i = 0u; i < sizeof(k_es_proto_m) / sizeof(k_es_proto_m[0]); ++i)
    if (strcmp(k_es_proto_m[i], m) == 0) return (uint16_t)i;
  return 0u;
}

static const char *const k_es_obj_p[] = {
  "toString", "valueOf", "hasOwnProperty", "propertyIsEnumerable"
};
static const char *const k_es_num_p[] = { "toString", "toFixed", "valueOf" };
static const char *const k_es_bool_p[] = { "toString", "valueOf" };
static const char *const k_es_re_p[] = { "test", "exec", "toString" };
static const char *const k_es_arr_p[] = {
  "slice", "splice", "push", "pop", "shift", "unshift", "join", "indexOf",
  "lastIndexOf", "includes", "forEach", "map", "filter", "reduce", "find",
  "findIndex", "some", "every", "sort", "flat", "flatMap", "at", "fill",
  "concat", "reverse", "toString"
};
static const char *const k_es_str_p[] = {
  "slice", "substring", "substr", "indexOf", "lastIndexOf", "includes",
  "startsWith", "endsWith", "split", "replace", "replaceAll", "match",
  "search", "trim", "trimStart", "trimEnd", "toUpperCase", "toLowerCase",
  "charAt", "charCodeAt", "codePointAt", "repeat", "padStart", "padEnd",
  "localeCompare", "toString", "valueOf"
};

static int es_key_eq(const char *k, size_t klen, const char *lit) {
  size_t l = strlen(lit);
  return klen == l && (l == 0u || memcmp(k, lit, l) == 0);
}

static struct j2_val es_static_lookup(const char *const *tbl, size_t n,
                                      const char *k, size_t klen) {
  size_t i;
  for (i = 0u; i < n; ++i) {
    if (es_key_eq(k, klen, tbl[i]))
      return j2_v_nat(J2N_PROTO_METHOD, es_pm_idx(tbl[i]), 0u);
  }
  return j2_v_undef();
}

static struct j2_val es_static_fn_lookup(const char *k, size_t klen) {
  if (es_key_eq(k, klen, "call")) return j2_v_nat(J2N_FN_PROTO_CALL, 0u, 0u);
  if (es_key_eq(k, klen, "apply")) return j2_v_nat(J2N_FN_PROTO_APPLY, 0u, 0u);
  if (es_key_eq(k, klen, "bind")) return j2_v_nat(J2N_FN_PROTO_BIND, 0u, 0u);
  if (es_key_eq(k, klen, "toString")) return j2_v_nat(J2N_PROTO_METHOD, 0u, 0u);
  return j2_v_undef();
}

static void es_init_protos(struct j2_vm *vm, struct j2_obj *obj_ns) {
  struct j2_val av;
  if (!vm->obj_proto) vm->obj_proto = j2_obj_new(vm, NULL);
  vm->arr_proto = j2_obj_new(vm, vm->obj_proto);
  vm->str_proto = j2_obj_new(vm, vm->obj_proto);
  vm->num_proto = j2_obj_new(vm, vm->obj_proto);
  vm->bool_proto = j2_obj_new(vm, vm->obj_proto);
  vm->fn_proto = j2_obj_new(vm, vm->obj_proto);
  vm->regex_proto = j2_obj_new(vm, vm->obj_proto);
  vm->obj_ns = obj_ns;
  if (obj_ns && vm->obj_proto)
    j2_obj_set_c(vm, obj_ns, "prototype", j2_v_obj(vm->obj_proto));
  if (j2_env_get(vm->global_env, "Array", 5u, &av) && av.kind == J2_OBJ && av.u.ptr) {
    vm->arr_ns = (struct j2_obj *)av.u.ptr;
    if (vm->arr_proto) j2_obj_set_c(vm, vm->arr_ns, "prototype", j2_v_obj(vm->arr_proto));
  }
  if (vm->str_ns && vm->str_proto)
    j2_obj_set_c(vm, vm->str_ns, "prototype", j2_v_obj(vm->str_proto));
  if (vm->promise_ns)
    j2_obj_set_c(vm, vm->promise_ns, "prototype", j2_v_obj(j2_obj_new(vm, vm->obj_proto)));
  if (vm->date_ns)
    j2_obj_set_c(vm, vm->date_ns, "prototype", j2_v_obj(j2_obj_new(vm, vm->obj_proto)));
  j2_env_def(vm, vm->global_env, "Function", 8u, j2_v_nat(J2N_FUNC_CTOR, 0u, 0u), 0);
}

void j2_stdlib_register_es(struct j2_vm *vm, struct j2_obj *obj_ns,
                           struct j2_obj *prom_ns) {
  j2_obj_set_c(vm, obj_ns, "defineProperties", j2_v_nat(J2N_OBJ_DEF_PROPS, 0u, 0u));
  j2_obj_set_c(vm, obj_ns, "getOwnPropertyDescriptor",
               j2_v_nat(J2N_OBJ_GET_OWN_DESC, 0u, 0u));
  j2_obj_set_c(vm, obj_ns, "setPrototypeOf", j2_v_nat(J2N_OBJ_SET_PROTO, 0u, 0u));
  j2_obj_set_c(vm, prom_ns, "any", j2_v_nat(J2N_PROMISE_ANY, 0u, 0u));
  es_init_protos(vm, obj_ns);
}

static void es_apply_desc(struct j2_vm *vm, struct j2_obj *tgt,
                          const char *k, size_t klen, struct j2_obj *desc) {
  struct j2_val v = j2_v_undef(), g = j2_v_undef(), s = j2_v_undef(), wr;
  struct j2_prop *pr = NULL;
  int has_v, has_g, has_s;
  if (!vm || !tgt || !desc || !k) return;
  has_v = j2_obj_get_raw(desc, "value", 5u, &v, NULL);
  has_g = j2_obj_get_raw(desc, "get", 3u, &g, NULL);
  has_s = j2_obj_get_raw(desc, "set", 3u, &s, NULL);
  if (has_v || !j2_obj_get_raw(tgt, k, klen, NULL, &pr))
    j2_obj_set(vm, tgt, k, klen, v);
  if (j2_obj_get_raw(tgt, k, klen, NULL, &pr) && pr) {
    if (has_g && (g.kind == J2_FN || g.kind == J2_NATFN)) {
      pr->has_get = 1u; pr->getter = g;
    }
    if (has_s && (s.kind == J2_FN || s.kind == J2_NATFN)) {
      pr->has_set = 1u; pr->setter = s;
    }
    if (j2_obj_get_raw(desc, "writable", 8u, &wr, NULL))
      pr->is_const = (uint8_t)(j2_to_bool(wr) ? 0u : 1u);
  }
}

struct j2_val j2_stdlib_call_es_nat(struct j2_vm *vm, uint16_t id,
                                    uint16_t aux, const struct j2_val *args,
                                    size_t argc) {
  (void)aux;
  switch (id) {
  case J2N_OBJ_DEF_PROPS:
    if (argc >= 2u && args[0].kind == J2_OBJ && args[0].u.ptr &&
        args[1].kind == J2_OBJ && args[1].u.ptr) {
      struct j2_obj *tgt = (struct j2_obj *)args[0].u.ptr;
      struct j2_obj *props = (struct j2_obj *)args[1].u.ptr;
      size_t i;
      if (props->props) {
        for (i = 0u; i < props->cap; ++i) {
          if (props->props[i].used && props->props[i].key &&
              props->props[i].val.kind == J2_OBJ &&
              props->props[i].val.u.ptr) {
            es_apply_desc(vm, tgt, props->props[i].key->data,
                          props->props[i].key->len,
                          (struct j2_obj *)props->props[i].val.u.ptr);
          }
        }
      }
      return args[0];
    }
    return argc ? args[0] : j2_v_undef();
  case J2N_OBJ_GET_OWN_DESC:
    if (argc >= 2u && args[0].kind == J2_OBJ && args[0].u.ptr) {
      struct j2_obj *o = (struct j2_obj *)args[0].u.ptr;
      struct j2_str *k = j2_to_str(vm, args[1]);
      struct j2_prop *pr = NULL;
      if (k && j2_obj_get_raw(o, k->data, k->len, NULL, &pr) && pr) {
        struct j2_obj *d = j2_obj_new(vm, NULL);
        if (!d) return j2_v_undef();
        if (pr->has_get || pr->has_set) {
          j2_obj_set_c(vm, d, "get", pr->has_get ? pr->getter : j2_v_undef());
          j2_obj_set_c(vm, d, "set", pr->has_set ? pr->setter : j2_v_undef());
        } else {
          j2_obj_set_c(vm, d, "value", pr->val);
          j2_obj_set_c(vm, d, "writable", j2_v_bool(!pr->is_const));
        }
        j2_obj_set_c(vm, d, "enumerable", j2_v_bool(1));
        j2_obj_set_c(vm, d, "configurable", j2_v_bool(!pr->is_const));
        return j2_v_obj(d);
      }
    }
    return j2_v_undef();
  case J2N_OBJ_SET_PROTO:
    if (argc >= 2u && args[0].kind == J2_OBJ && args[0].u.ptr) {
      struct j2_obj *o = (struct j2_obj *)args[0].u.ptr;
      struct j2_obj *np = NULL, *cur;
      if (args[1].kind == J2_OBJ && args[1].u.ptr) {
        np = (struct j2_obj *)args[1].u.ptr;
        /* Cycle guard: refuse setting prototype to self or descendant. */
        for (cur = np; cur; cur = cur->proto) {
          if (cur == o) {
            j2_throw_err(vm, "TypeError", "Cyclic __proto__ value");
            return j2_v_undef();
          }
        }
      } else if (args[1].kind != J2_NULL) {
        return args[0];
      }
      o->proto = np;
      return args[0];
    }
    return argc ? args[0] : j2_v_undef();
  case J2N_PROMISE_ANY: {
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_arr *errs = j2_arr_new(vm, 4u);
    struct j2_val v;
    int resolved = 0;
    if (!p) return j2_v_undef();
    if (argc && args[0].kind == J2_ARR && args[0].u.ptr) {
      struct j2_arr *src = (struct j2_arr *)args[0].u.ptr;
      size_t i;
      for (i = 0u; i < src->len && !resolved; ++i) {
        struct j2_val el = src->items[i];
        if (el.kind == J2_PROMISE && el.u.ptr) {
          struct j2_promise *sp = (struct j2_promise *)el.u.ptr;
          if (sp->state == 1) {
            j2_promise_resolve(vm, p, sp->value);
            resolved = 1;
          } else if (sp->state == 2 && errs) {
            j2_arr_push(vm, errs, sp->value);
          }
        } else {
          j2_promise_resolve(vm, p, el);
          resolved = 1;
        }
      }
    }
    if (!resolved) {
      struct j2_obj *ae = j2_obj_new(vm, NULL);
      if (ae) {
        ae->is_error = 1u;
        j2_obj_set_c(vm, ae, "name", j2_v_str(j2_str_c(vm, "AggregateError")));
        j2_obj_set_c(vm, ae, "message",
                     j2_v_str(j2_str_c(vm, "All promises were rejected")));
        if (errs) j2_obj_set_c(vm, ae, "errors", j2_v_arr(errs));
        j2_promise_reject(vm, p, j2_v_obj(ae));
      } else {
        j2_promise_reject(vm, p, j2_v_str(j2_str_c(vm, "All promises were rejected")));
      }
    }
    memset(&v, 0, sizeof(v));
    v.kind = J2_PROMISE;
    v.u.ptr = &p->hdr;
    return v;
  }
  default:
    return j2_v_undef();
  }
}

static void es_arr_flat_push(struct j2_vm *vm, struct j2_arr *dst,
                             const struct j2_arr *src, int depth) {
  size_t i;
  if (!dst || !src) return;
  for (i = 0u; i < src->len; ++i) {
    if (depth > 0 && src->items[i].kind == J2_ARR && src->items[i].u.ptr) {
      es_arr_flat_push(vm, dst, (const struct j2_arr *)src->items[i].u.ptr,
                       depth - 1);
    } else {
      j2_arr_push(vm, dst, src->items[i]);
    }
  }
}

struct j2_val j2_stdlib_call_arr_es(struct j2_vm *vm, struct j2_arr *a,
                                    const char *m, size_t mlen,
                                    const struct j2_val *args, size_t argc,
                                    int *handled) {
  if (j2_mem_eq_ci(m, mlen, "flat")) {
    int depth = 1;
    struct j2_arr *r = j2_arr_new(vm, a->len + 4u);
    *handled = 1;
    if (argc) {
      double d = j2_to_num(args[0]);
      if (j2_isnan(d) || d <= 0.0) depth = 0;
      else if (d >= 32.0) depth = 32;
      else depth = (int)d;
    }
    es_arr_flat_push(vm, r, a, depth);
    return j2_v_arr(r);
  }
  if (j2_mem_eq_ci(m, mlen, "flatmap") && argc) {
    struct j2_arr *r = j2_arr_new(vm, a->len + 4u);
    size_t i;
    *handled = 1;
    for (i = 0u; i < a->len; ++i) {
      struct j2_val ca[2] = {a->items[i], j2_v_num((double)i)};
      struct j2_val mv = j2_call(vm, args[0], j2_v_undef(), ca, 2u);
      if (vm->flow == 4) break;
      if (mv.kind == J2_ARR && mv.u.ptr)
        es_arr_flat_push(vm, r, (const struct j2_arr *)mv.u.ptr, 0);
      else
        j2_arr_push(vm, r, mv);
    }
    return j2_v_arr(r);
  }
  if (j2_mem_eq_ci(m, mlen, "at")) {
    int64_t idx = argc ? (int64_t)j2_to_num(args[0]) : 0;
    *handled = 1;
    if (idx < 0) idx += (int64_t)a->len;
    if (idx < 0 || idx >= (int64_t)a->len) return j2_v_undef();
    return a->items[(size_t)idx];
  }
  *handled = 0;
  return j2_v_undef();
}

static struct j2_val es_proto_lookup(struct j2_obj *pr, const char *k, size_t klen) {
  struct j2_val v;
  if (pr && j2_obj_get_raw(pr, k, klen, &v, NULL)) return v;
  return j2_v_undef();
}

static struct j2_val es_proto_obj_get(struct j2_vm *vm, struct j2_obj *pr,
                                      const char *const *tbl, size_t n,
                                      const char *k, size_t klen) {
  struct j2_val v = es_proto_lookup(pr, k, klen);
  if (v.kind != J2_UNDEF) return v;
  v = es_static_lookup(tbl, n, k, klen);
  if (v.kind != J2_UNDEF) return v;
  v = es_proto_lookup(vm->obj_proto, k, klen);
  if (v.kind != J2_UNDEF) return v;
  return es_static_lookup(k_es_obj_p, sizeof(k_es_obj_p) / sizeof(k_es_obj_p[0]), k, klen);
}

static struct j2_val es_proto_fn_get(struct j2_vm *vm, const char *k, size_t klen) {
  struct j2_val v = es_proto_lookup(vm->fn_proto, k, klen);
  if (v.kind != J2_UNDEF) return v;
  v = es_static_fn_lookup(k, klen);
  if (v.kind != J2_UNDEF) return v;
  v = es_proto_lookup(vm->obj_proto, k, klen);
  if (v.kind != J2_UNDEF) return v;
  return es_static_lookup(k_es_obj_p, sizeof(k_es_obj_p) / sizeof(k_es_obj_p[0]), k, klen);
}

struct j2_val j2_stdlib_es_get_prop(struct j2_vm *vm, struct j2_val obj,
                                    const char *k, size_t klen) {
  switch (obj.kind) {
  case J2_NUM:
    return es_proto_obj_get(vm, vm->num_proto, k_es_num_p,
                            sizeof(k_es_num_p) / sizeof(k_es_num_p[0]), k, klen);
  case J2_BOOL:
    return es_proto_obj_get(vm, vm->bool_proto, k_es_bool_p,
                            sizeof(k_es_bool_p) / sizeof(k_es_bool_p[0]), k, klen);
  case J2_STR:
    return es_proto_obj_get(vm, vm->str_proto, k_es_str_p,
                            sizeof(k_es_str_p) / sizeof(k_es_str_p[0]), k, klen);
  case J2_ARR:
    return es_proto_obj_get(vm, vm->arr_proto, k_es_arr_p,
                            sizeof(k_es_arr_p) / sizeof(k_es_arr_p[0]), k, klen);
  case J2_REGEX:
    return es_proto_obj_get(vm, vm->regex_proto, k_es_re_p,
                            sizeof(k_es_re_p) / sizeof(k_es_re_p[0]), k, klen);
  case J2_FN:
    return es_proto_fn_get(vm, k, klen);
  case J2_NATFN:
    if (j2_mem_eq_ci(k, klen, "prototype")) {
      if (obj.u.nat.id == J2N_STRING && vm->str_proto) return j2_v_obj(vm->str_proto);
      if (obj.u.nat.id == J2N_NUMBER && vm->num_proto) return j2_v_obj(vm->num_proto);
      if (obj.u.nat.id == J2N_BOOLEAN && vm->bool_proto) return j2_v_obj(vm->bool_proto);
      if (obj.u.nat.id == J2N_REGEXP_CTOR && vm->regex_proto) return j2_v_obj(vm->regex_proto);
      if (obj.u.nat.id == J2N_FUNC_CTOR && vm->fn_proto) return j2_v_obj(vm->fn_proto);
    }
    return es_proto_fn_get(vm, k, klen);
  case J2_OBJ: {
    struct j2_obj *o = (struct j2_obj *)obj.u.ptr;
    struct j2_val v;
    if (o == vm->arr_proto)
      return es_proto_obj_get(vm, vm->arr_proto, k_es_arr_p,
                              sizeof(k_es_arr_p) / sizeof(k_es_arr_p[0]), k, klen);
    if (o == vm->str_proto)
      return es_proto_obj_get(vm, vm->str_proto, k_es_str_p,
                              sizeof(k_es_str_p) / sizeof(k_es_str_p[0]), k, klen);
    if (o == vm->num_proto)
      return es_proto_obj_get(vm, vm->num_proto, k_es_num_p,
                              sizeof(k_es_num_p) / sizeof(k_es_num_p[0]), k, klen);
    if (o == vm->bool_proto)
      return es_proto_obj_get(vm, vm->bool_proto, k_es_bool_p,
                              sizeof(k_es_bool_p) / sizeof(k_es_bool_p[0]), k, klen);
    if (o == vm->regex_proto)
      return es_proto_obj_get(vm, vm->regex_proto, k_es_re_p,
                              sizeof(k_es_re_p) / sizeof(k_es_re_p[0]), k, klen);
    if (o == vm->fn_proto) return es_proto_fn_get(vm, k, klen);
    v = es_proto_lookup(vm->obj_proto, k, klen);
    if (v.kind != J2_UNDEF) return v;
    return es_static_lookup(k_es_obj_p, sizeof(k_es_obj_p) / sizeof(k_es_obj_p[0]), k, klen);
  }
  default:
    return j2_v_undef();
  }
}

static struct j2_val es_make_bound_fn(struct j2_vm *vm, struct j2_val target,
                                      struct j2_val bound_this,
                                      const struct j2_val *extra, size_t nextra) {
  struct j2_fn *bf = j2_fn_new(vm);
  size_t i;
  if (!bf) return j2_v_undef();
  if (target.kind == J2_FN && target.u.ptr) {
    struct j2_fn *src = (struct j2_fn *)target.u.ptr;
    *bf = *src;
    bf->hdr.kind = J2_FN;
    bf->has_bound_this = 1;
    bf->bound_this = bound_this;
    if (src->bound_argc + nextra > 0u) {
      size_t tot = src->bound_argc + nextra;
      bf->bound_args = (struct j2_val *)j2_raw_alloc(vm, tot * sizeof(*bf->bound_args));
      if (bf->bound_args) {
        for (i = 0u; i < src->bound_argc; ++i) bf->bound_args[i] = src->bound_args[i];
        for (i = 0u; i < nextra; ++i) bf->bound_args[src->bound_argc + i] = extra[i];
        bf->bound_argc = tot;
      } else bf->bound_argc = 0u;
    }
  } else if (target.kind == J2_NATFN) {
    bf->is_bound_nat = 1u;
    bf->bound_nat_id = target.u.nat.id;
    bf->bound_nat_aux = target.u.nat.aux;
    bf->bound_nat_node = target.u.nat.node;
    bf->has_bound_this = 1;
    bf->bound_this = bound_this;
    if (nextra > 0u) {
      bf->bound_args = (struct j2_val *)j2_raw_alloc(vm, nextra * sizeof(*bf->bound_args));
      if (bf->bound_args) {
        for (i = 0u; i < nextra; ++i) bf->bound_args[i] = extra[i];
        bf->bound_argc = nextra;
      }
    }
  }
  return j2_v_fn(bf);
}

struct j2_val j2_stdlib_es_call_bound_fn(struct j2_vm *vm, struct j2_fn *f,
                                         struct j2_val this_v,
                                         const struct j2_val *args,
                                         size_t argc) {
  struct j2_val comb[32], tgt;
  size_t i, nc = 0u;
  struct j2_val eff_this = f->has_bound_this ? f->bound_this : this_v;
  for (i = 0u; i < f->bound_argc && nc < 32u; ++i) comb[nc++] = f->bound_args[i];
  for (i = 0u; i < argc && nc < 32u; ++i) comb[nc++] = args[i];
  tgt = j2_v_nat(f->bound_nat_id, f->bound_nat_aux, f->bound_nat_node);
  return j2_call(vm, tgt, eff_this, comb, nc);
}

static struct j2_val es_dispatch_pm(struct j2_vm *vm, uint16_t aux,
                                    struct j2_val this_v,
                                    const struct j2_val *args, size_t argc) {
  const char *m = (aux < sizeof(k_es_proto_m) / sizeof(k_es_proto_m[0]))
                      ? k_es_proto_m[aux] : "toString";
  size_t ml = strlen(m);
  if (j2_mem_eq_ci(m, ml, "valueof")) return this_v;
  if (j2_mem_eq_ci(m, ml, "propertyisenumerable") && argc) {
    struct j2_str *k = j2_to_str(vm, args[0]);
    if (this_v.kind == J2_OBJ && this_v.u.ptr && k)
      return j2_v_bool(j2_obj_get_raw((struct j2_obj *)this_v.u.ptr, k->data, k->len, NULL, NULL));
    if (this_v.kind == J2_STR && this_v.u.ptr && k) {
      double di = 0.0;
      return j2_v_bool(j2_parse_num(k->data, k->len, &di) && di >= 0.0 &&
                       (size_t)di < ((struct j2_str *)this_v.u.ptr)->len);
    }
    return j2_v_bool(0);
  }
  if (this_v.kind == J2_ARR && this_v.u.ptr)
    return j2_stdlib_call_arr(vm, (struct j2_arr *)this_v.u.ptr, m, ml, args, argc);
  if (this_v.kind == J2_STR && this_v.u.ptr)
    return j2_stdlib_call_str(vm, (struct j2_str *)this_v.u.ptr, m, ml, args, argc);
  if (this_v.kind == J2_NUM)
    return j2_stdlib_call_num(vm, this_v.u.n, m, ml, args, argc);
  if (this_v.kind == J2_BOOL && j2_mem_eq_ci(m, ml, "tostring"))
    return j2_v_str(j2_str_c(vm, this_v.u.b ? "true" : "false"));
  if (this_v.kind == J2_REGEX && this_v.u.ptr)
    return j2_stdlib_call_re(vm, (struct j2_regex *)this_v.u.ptr, m, ml, args, argc);
  if (this_v.kind == J2_OBJ && this_v.u.ptr)
    return j2_stdlib_call_obj(vm, (struct j2_obj *)this_v.u.ptr, m, ml, args, argc);
  if ((this_v.kind == J2_FN || this_v.kind == J2_NATFN) && j2_mem_eq_ci(m, ml, "tostring"))
    return j2_v_str(j2_str_c(vm, "function () { [native code] }"));
  if (j2_mem_eq_ci(m, ml, "tostring")) {
    if (this_v.kind == J2_NULL) return j2_v_str(j2_str_c(vm, "[object Null]"));
    if (this_v.kind == J2_UNDEF) return j2_v_str(j2_str_c(vm, "[object Undefined]"));
    return j2_v_str(j2_to_str(vm, this_v));
  }
  return j2_v_undef();
}

struct j2_val j2_stdlib_es_call_nat(struct j2_vm *vm, uint16_t id,
                                    uint16_t aux, size_t node,
                                    struct j2_val this_v,
                                    const struct j2_val *args, size_t argc,
                                    int *handled) {
  (void)node;
  if (id == J2N_PROTO_METHOD) {
    *handled = 1;
    return es_dispatch_pm(vm, aux, this_v, args, argc);
  }
  if (id == J2N_FN_PROTO_CALL) {
    *handled = 1;
    return j2_call(vm, this_v, argc ? args[0] : j2_v_undef(),
                   argc > 1u ? args + 1u : NULL, argc > 1u ? argc - 1u : 0u);
  }
  if (id == J2N_FN_PROTO_APPLY) {
    *handled = 1;
    if (argc >= 2u && args[1].kind == J2_ARR && args[1].u.ptr) {
      struct j2_arr *a = (struct j2_arr *)args[1].u.ptr;
      return j2_call(vm, this_v, args[0], a->items, a->len);
    }
    return j2_call(vm, this_v, argc ? args[0] : j2_v_undef(), NULL, 0u);
  }
  if (id == J2N_FN_PROTO_BIND) {
    *handled = 1;
    return es_make_bound_fn(vm, this_v, argc ? args[0] : j2_v_undef(),
                            argc > 1u ? args + 1u : NULL,
                            argc > 1u ? argc - 1u : 0u);
  }
  if (id == J2N_FUNC_CTOR) {
    *handled = 1;
    return j2_v_fn(j2_fn_new(vm));
  }
  *handled = 0;
  return j2_v_undef();
}

struct j2_val j2_stdlib_es_call_method(struct j2_vm *vm, struct j2_val obj,
                                       const char *k, size_t klen,
                                       const struct j2_val *args, size_t argc,
                                       int *handled) {
  if (obj.kind == J2_NATFN || obj.kind == J2_FN) {
    if (j2_mem_eq_ci(k, klen, "call")) {
      *handled = 1;
      return j2_call(vm, obj, argc ? args[0] : j2_v_undef(),
                     argc > 1u ? args + 1u : NULL, argc > 1u ? argc - 1u : 0u);
    }
    if (j2_mem_eq_ci(k, klen, "apply")) {
      *handled = 1;
      if (argc >= 2u && args[1].kind == J2_ARR && args[1].u.ptr) {
        struct j2_arr *a = (struct j2_arr *)args[1].u.ptr;
        return j2_call(vm, obj, args[0], a->items, a->len);
      }
      return j2_call(vm, obj, argc ? args[0] : j2_v_undef(), NULL, 0u);
    }
    if (j2_mem_eq_ci(k, klen, "bind")) {
      *handled = 1;
      return es_make_bound_fn(vm, obj, argc ? args[0] : j2_v_undef(),
                              argc > 1u ? args + 1u : NULL,
                              argc > 1u ? argc - 1u : 0u);
    }
  }
  if (obj.kind == J2_BOOL) {
    if (j2_mem_eq_ci(k, klen, "tostring")) {
      *handled = 1;
      return j2_v_str(j2_str_c(vm, obj.u.b ? "true" : "false"));
    }
    if (j2_mem_eq_ci(k, klen, "valueof")) { *handled = 1; return obj; }
  }
  if (obj.kind == J2_OBJ && obj.u.ptr) {
    struct j2_val pv = j2_stdlib_es_get_prop(vm, obj, k, klen);
    if (pv.kind == J2_FN || pv.kind == J2_NATFN) {
      *handled = 1;
      return j2_call(vm, pv, obj, args, argc);
    }
  }
  *handled = 0;
  return j2_v_undef();
}

static void es_dom_unlink(struct capy_dom_doc *doc, size_t node) {
  size_t par_idx, c, prev = CAPY_DOM_NONE;
  if (!doc || node == CAPY_DOM_NONE || node >= doc->node_count) return;
  par_idx = doc->nodes[node].parent;
  if (par_idx == CAPY_DOM_NONE || par_idx >= doc->node_count) return;
  c = doc->nodes[par_idx].first_child;
  while (c != CAPY_DOM_NONE && c < doc->node_count) {
    if (c == node) {
      size_t nx = doc->nodes[c].next_sibling;
      if (prev == CAPY_DOM_NONE) doc->nodes[par_idx].first_child = nx;
      else doc->nodes[prev].next_sibling = nx;
      if (doc->nodes[par_idx].last_child == c) doc->nodes[par_idx].last_child = prev;
      doc->nodes[c].parent = CAPY_DOM_NONE;
      doc->nodes[c].next_sibling = CAPY_DOM_NONE;
      return;
    }
    prev = c;
    c = doc->nodes[c].next_sibling;
  }
}

static int es_dom_is_ancestor(const struct capy_dom_doc *doc, size_t anc,
                              size_t node) {
  size_t cur = node;
  while (cur != CAPY_DOM_NONE && cur < doc->node_count) {
    if (cur == anc) return 1;
    cur = doc->nodes[cur].parent;
  }
  return 0;
}

static void es_dom_insert_before(struct capy_dom_doc *doc, size_t par_idx,
                                 size_t ch, size_t ref) {
  size_t c, prev = CAPY_DOM_NONE;
  if (!doc || par_idx == CAPY_DOM_NONE || par_idx >= doc->node_count ||
      ch == CAPY_DOM_NONE || ch >= doc->node_count)
    return;
  if (es_dom_is_ancestor(doc, ch, par_idx)) return;
  if (ch == ref) return;
  es_dom_unlink(doc, ch);
  if (ref == CAPY_DOM_NONE) {
    (void)capy_dom_attach_child(doc, par_idx, ch);
    return;
  }
  c = doc->nodes[par_idx].first_child;
  while (c != CAPY_DOM_NONE && c < doc->node_count) {
    if (c == ref) {
      doc->nodes[ch].parent = par_idx;
      doc->nodes[ch].next_sibling = ref;
      if (prev == CAPY_DOM_NONE) doc->nodes[par_idx].first_child = ch;
      else doc->nodes[prev].next_sibling = ch;
      return;
    }
    prev = c;
    c = doc->nodes[c].next_sibling;
  }
  (void)capy_dom_attach_child(doc, par_idx, ch);
}

static size_t es_val_to_node(struct j2_vm *vm, struct j2_val v) {
  if (v.kind == J2_OBJ && v.u.ptr) {
    struct j2_obj *no = (struct j2_obj *)v.u.ptr;
    if (no->dom_node != CAPY_DOM_NONE && no->dom_node < vm->doc->node_count)
      return no->dom_node;
  }
  {
    struct j2_str *s = j2_to_str(vm, v);
    if (!s) return CAPY_DOM_NONE;
    size_t idx = capy_dom_create_element(vm->doc, "span", 4u);
    if (idx != CAPY_DOM_NONE) (void)capy_dom_set_text(vm->doc, idx, s->data, s->len);
    return idx;
  }
}

static void es_insert_adjacent(struct j2_vm *vm, size_t el,
                               const char *pos, size_t plen,
                               const char *html, size_t hlen) {
  struct capy_dom_doc *doc = vm->doc;
  size_t par, ref, old_last, first_new, cur;
  int move_nodes = 0;
  if (j2_mem_eq_ci(pos, plen, "beforeend")) {
    capy_j2d_set_inner_html(vm, el, html, hlen, 0);
    return;
  }
  if (j2_mem_eq_ci(pos, plen, "afterbegin")) {
    par = el;
    ref = doc->nodes[el].first_child;
    move_nodes = (ref != CAPY_DOM_NONE);
  } else if (j2_mem_eq_ci(pos, plen, "beforebegin")) {
    par = doc->nodes[el].parent;
    if (par == CAPY_DOM_NONE || par >= doc->node_count) return;
    ref = el;
    move_nodes = 1;
  } else if (j2_mem_eq_ci(pos, plen, "afterend")) {
    par = doc->nodes[el].parent;
    if (par == CAPY_DOM_NONE || par >= doc->node_count) return;
    ref = doc->nodes[el].next_sibling;
    move_nodes = (ref != CAPY_DOM_NONE);
  } else {
    capy_j2d_set_inner_html(vm, el, html, hlen, 0);
    return;
  }
  old_last = doc->nodes[par].last_child;
  capy_j2d_set_inner_html(vm, par, html, hlen, 0);
  if (!move_nodes) return;
  first_new = (old_last == CAPY_DOM_NONE) ? doc->nodes[par].first_child
                                          : doc->nodes[old_last].next_sibling;
  cur = first_new;
  while (cur != CAPY_DOM_NONE && cur < doc->node_count) {
    size_t nx = doc->nodes[cur].next_sibling;
    es_dom_insert_before(doc, par, cur, ref);
    cur = nx;
  }
}

struct j2_val j2_dom_call_child_es(struct j2_vm *vm, struct j2_obj *o,
                                   const char *m, size_t mlen,
                                   const struct j2_val *args, size_t argc,
                                   int *handled) {
  struct capy_dom_doc *doc = vm->doc;
  size_t el = o->dom_node, i;
  if (!doc || el == CAPY_DOM_NONE || el >= doc->node_count) {
    *handled = 0;
    return j2_v_undef();
  }
  if (j2_mem_eq_ci(m, mlen, "append")) {
    *handled = 1;
    for (i = 0u; i < argc; ++i) {
      size_t ch = es_val_to_node(vm, args[i]);
      if (ch != CAPY_DOM_NONE) {
        es_dom_insert_before(doc, el, ch, CAPY_DOM_NONE);
        capy_j2d_check_media_script(vm, ch);
      }
    }
    vm->dom_dirty = 1; vm->style_dirty = 1; j2_notify_mutation(vm, el);
    return j2_v_undef();
  }
  if (j2_mem_eq_ci(m, mlen, "prepend")) {
    size_t ref = doc->nodes[el].first_child;
    *handled = 1;
    for (i = 0u; i < argc; ++i) {
      size_t ch = es_val_to_node(vm, args[i]);
      if (ch != CAPY_DOM_NONE) {
        es_dom_insert_before(doc, el, ch, ref);
        capy_j2d_check_media_script(vm, ch);
      }
    }
    vm->dom_dirty = 1; vm->style_dirty = 1; j2_notify_mutation(vm, el);
    return j2_v_undef();
  }
  if (j2_mem_eq_ci(m, mlen, "before") || j2_mem_eq_ci(m, mlen, "after") ||
      j2_mem_eq_ci(m, mlen, "replacewith")) {
    size_t par = doc->nodes[el].parent;
    size_t ref;
    int is_rep = j2_mem_eq_ci(m, mlen, "replacewith");
    *handled = 1;
    if (par == CAPY_DOM_NONE || par >= doc->node_count) return j2_v_undef();
    ref = j2_mem_eq_ci(m, mlen, "after") ? doc->nodes[el].next_sibling : el;
    for (i = 0u; i < argc; ++i) {
      size_t ch = es_val_to_node(vm, args[i]);
      if (ch != CAPY_DOM_NONE && ch != el) {
        es_dom_insert_before(doc, par, ch, ref);
        capy_j2d_check_media_script(vm, ch);
      }
    }
    if (is_rep) es_dom_unlink(doc, el);
    vm->dom_dirty = 1; vm->style_dirty = 1; j2_notify_mutation(vm, par);
    return j2_v_undef();
  }
  if (j2_mem_eq_ci(m, mlen, "insertadjacenthtml") && argc >= 2u) {
    struct j2_str *pos = j2_to_str(vm, args[0]);
    struct j2_str *html = j2_to_str(vm, args[1]);
    *handled = 1;
    if (pos && html)
      es_insert_adjacent(vm, el, pos->data, pos->len, html->data, html->len);
    vm->style_dirty = 1;
    return j2_v_undef();
  }
  *handled = 0;
  return j2_v_undef();
}

static void es_et_key(const char *t, size_t tlen, char *out, size_t cap) {
  size_t i, p = 3u;
  if (cap < 5u) { out[0] = '\0'; return; }
  out[0] = '_'; out[1] = 'l'; out[2] = '_';
  for (i = 0u; i < tlen && p + 1u < cap; ++i) {
    char c = t[i];
    if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    out[p++] = c;
  }
  out[p] = '\0';
}

struct j2_val j2_et_call_es(struct j2_vm *vm, struct j2_obj *o,
                            const char *m, size_t mlen,
                            const struct j2_val *args, size_t argc,
                            int *handled) {
  char key[48];
  if (j2_mem_eq_ci(m, mlen, "addeventlistener") && argc >= 2u) {
    struct j2_str *tp = j2_to_str(vm, args[0]);
    struct j2_val av, ov;
    struct j2_arr *arr;
    struct j2_obj *ent;
    int once = 0;
    *handled = 1;
    if (!tp || (args[1].kind != J2_FN && args[1].kind != J2_NATFN)) return j2_v_undef();
    if (argc >= 3u && args[2].kind == J2_OBJ && args[2].u.ptr &&
        j2_obj_get_raw((struct j2_obj *)args[2].u.ptr, "once", 4u, &ov, NULL))
      once = j2_to_bool(ov);
    es_et_key(tp->data, tp->len, key, sizeof(key));
    if (j2_obj_get_raw(o, key, strlen(key), &av, NULL) && av.kind == J2_ARR && av.u.ptr) {
      arr = (struct j2_arr *)av.u.ptr;
    } else {
      arr = j2_arr_new(vm, 2u);
      j2_obj_set_c(vm, o, key, j2_v_arr(arr));
    }
    ent = j2_obj_new(vm, NULL);
    if (arr && ent) {
      j2_obj_set_c(vm, ent, "fn", args[1]);
      j2_obj_set_c(vm, ent, "once", j2_v_bool(once));
      j2_arr_push(vm, arr, j2_v_obj(ent));
    }
    return j2_v_undef();
  }
  if (j2_mem_eq_ci(m, mlen, "removeeventlistener") && argc >= 2u) {
    struct j2_str *tp = j2_to_str(vm, args[0]);
    struct j2_val av;
    *handled = 1;
    if (!tp) return j2_v_undef();
    es_et_key(tp->data, tp->len, key, sizeof(key));
    if (j2_obj_get_raw(o, key, strlen(key), &av, NULL) && av.kind == J2_ARR && av.u.ptr) {
      struct j2_arr *arr = (struct j2_arr *)av.u.ptr;
      struct j2_arr *keep = j2_arr_new(vm, arr->len);
      size_t i;
      for (i = 0u; i < arr->len; ++i) {
        struct j2_val fn;
        if (arr->items[i].kind == J2_OBJ && arr->items[i].u.ptr &&
            j2_obj_get_raw((struct j2_obj *)arr->items[i].u.ptr, "fn", 2u, &fn, NULL) &&
            !j2_strict_eq(fn, args[1]))
          j2_arr_push(vm, keep, arr->items[i]);
      }
      j2_obj_set_c(vm, o, key, j2_v_arr(keep));
    }
    return j2_v_undef();
  }
  if (j2_mem_eq_ci(m, mlen, "dispatchevent") && argc && args[0].kind == J2_OBJ &&
      args[0].u.ptr) {
    struct j2_obj *ev = (struct j2_obj *)args[0].u.ptr;
    struct j2_val tv, av;
    *handled = 1;
    if (!j2_obj_get_raw(ev, "type", 4u, &tv, NULL) || tv.kind != J2_STR || !tv.u.ptr)
      return j2_v_bool(1);
    es_et_key(((struct j2_str *)tv.u.ptr)->data, ((struct j2_str *)tv.u.ptr)->len,
              key, sizeof(key));
    j2_obj_set_c(vm, ev, "target", j2_v_obj(o));
    if (j2_obj_get_raw(o, key, strlen(key), &av, NULL) && av.kind == J2_ARR && av.u.ptr) {
      struct j2_arr *arr = (struct j2_arr *)av.u.ptr;
      struct j2_arr *keep = j2_arr_new(vm, arr->len);
      size_t i;
      for (i = 0u; i < arr->len; ++i) {
        struct j2_val ov;
        if (arr->items[i].kind != J2_OBJ || !arr->items[i].u.ptr) continue;
        if (!j2_obj_get_raw((struct j2_obj *)arr->items[i].u.ptr, "once", 4u, &ov, NULL) ||
            !j2_to_bool(ov))
          j2_arr_push(vm, keep, arr->items[i]);
      }
      j2_obj_set_c(vm, o, key, j2_v_arr(keep));
      for (i = 0u; i < arr->len && !ev->ev_stopped; ++i) {
        struct j2_val fn, ev_v = j2_v_obj(ev);
        if (arr->items[i].kind == J2_OBJ && arr->items[i].u.ptr &&
            j2_obj_get_raw((struct j2_obj *)arr->items[i].u.ptr, "fn", 2u, &fn, NULL))
          (void)j2_call(vm, fn, j2_v_obj(o), &ev_v, 1u);
        if (vm->flow == 4) break;
      }
    }
    return j2_v_bool(!ev->ev_prevented);
  }
  *handled = 0;
  return j2_v_undef();
}
