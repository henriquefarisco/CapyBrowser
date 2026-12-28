/*
 * CapyJS 2.0: extended ES6+ stdlib — Object.defineProperty/fromEntries/is,
 * Promise.race/allSettled/finally, Symbol, WeakMap/WeakSet, ArrayBuffer,
 * DataView, TextEncoder/TextDecoder, Array/String/RegExp/Map/Set/TypedArray.
 */
#include "capy_js2.h"

#include <string.h>

void j2_stdlib_register_extra(struct j2_vm *vm, struct j2_obj *obj_ns,
                              struct j2_obj *prom_ns) {
  j2_obj_set_c(vm, obj_ns, "getOwnPropertyNames", j2_v_nat(J2N_OBJ_GET_OWN_NAMES, 0u, 0u));
  j2_obj_set_c(vm, obj_ns, "getPrototypeOf", j2_v_nat(J2N_OBJ_GET_PROTO, 0u, 0u));
  j2_obj_set_c(vm, obj_ns, "is", j2_v_nat(J2N_OBJ_IS, 0u, 0u));
  j2_obj_set_c(vm, prom_ns, "allSettled", j2_v_nat(J2N_PROMISE_ALL_SETTLED, 0u, 0u));
  j2_env_def(vm, vm->global_env, "queueMicrotask", 14u, j2_v_nat(J2N_QUEUE_MICROTASK, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "Symbol", 6u, j2_v_nat(J2N_SYMBOL_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "WeakMap", 7u, j2_v_nat(J2N_WEAKMAP_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "WeakSet", 7u, j2_v_nat(J2N_WEAKSET_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "ArrayBuffer", 11u, j2_v_nat(J2N_ARRAYBUF_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "DataView", 8u, j2_v_nat(J2N_DATAVIEW_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "TextEncoder", 11u, j2_v_nat(J2N_TEXTENC_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "TextDecoder", 11u, j2_v_nat(J2N_TEXTDEC_CTOR, 0u, 0u), 0);
  j2_stdlib_register_es(vm, obj_ns, prom_ns);
}

struct j2_val j2_stdlib_call_extra_nat(struct j2_vm *vm, uint16_t id,
                                       uint16_t aux, const struct j2_val *args,
                                       size_t argc) {
  (void)aux;
  switch (id) {
  case J2N_OBJ_DEF_PROP:
    if (argc >= 3u && args[0].kind == J2_OBJ && args[2].kind == J2_OBJ) {
      struct j2_obj *tgt = (struct j2_obj *)args[0].u.ptr;
      struct j2_str *k = j2_to_str(vm, args[1]);
      struct j2_obj *desc = (struct j2_obj *)args[2].u.ptr;
      struct j2_val v = j2_v_undef(), g = j2_v_undef(), s = j2_v_undef();
      struct j2_prop *pr = NULL;
      int has_v = j2_obj_get_raw(desc, "value", 5u, &v, NULL);
      int has_g = j2_obj_get_raw(desc, "get", 3u, &g, NULL);
      int has_s = j2_obj_get_raw(desc, "set", 3u, &s, NULL);
      if (has_v || !j2_obj_get_raw(tgt, k->data, k->len, NULL, &pr))
        j2_obj_set(vm, tgt, k->data, k->len, v);
      if (j2_obj_get_raw(tgt, k->data, k->len, NULL, &pr) && pr) {
        if (has_g && (g.kind == J2_FN || g.kind == J2_NATFN)) { pr->has_get = 1u; pr->getter = g; }
        if (has_s && (s.kind == J2_FN || s.kind == J2_NATFN)) { pr->has_set = 1u; pr->setter = s; }
        {
          struct j2_val wr;
          if (j2_obj_get_raw(desc, "writable", 8u, &wr, NULL) && !j2_to_bool(wr))
            pr->is_const = 1u;
        }
      }
      return args[0];
    }
    return argc ? args[0] : j2_v_undef();
  case J2N_OBJ_FROM_ENTRIES: {
    struct j2_obj *o = j2_obj_new(vm, NULL);
    if (argc && args[0].kind == J2_ARR) {
      struct j2_arr *src = (struct j2_arr *)args[0].u.ptr;
      size_t i;
      for (i = 0u; i < src->len; ++i) {
        if (src->items[i].kind == J2_ARR) {
          struct j2_arr *p = (struct j2_arr *)src->items[i].u.ptr;
          if (p->len >= 2u) {
            struct j2_str *k = j2_to_str(vm, p->items[0]);
            j2_obj_set(vm, o, k->data, k->len, p->items[1]);
          }
        }
      }
    }
    return j2_v_obj(o);
  }
  case J2N_OBJ_GET_OWN_NAMES: {
    struct j2_arr *res = j2_arr_new(vm, 8u);
    if (argc && args[0].kind == J2_OBJ) {
      struct j2_obj *o = (struct j2_obj *)args[0].u.ptr;
      size_t i;
      for (i = 0u; i < o->cap; ++i)
        if (o->props[i].used && o->props[i].key)
          j2_arr_push(vm, res, j2_v_str(o->props[i].key));
    }
    return j2_v_arr(res);
  }
  case J2N_OBJ_GET_PROTO:
    if (argc && args[0].kind == J2_OBJ)
      return j2_v_obj(((struct j2_obj *)args[0].u.ptr)->proto);
    return j2_v_null();
  case J2N_OBJ_IS:
    if (argc < 2u) return j2_v_bool(argc == 0u);
    if (args[0].kind == J2_NUM && args[1].kind == J2_NUM) {
      if (j2_isnan(args[0].u.n) && j2_isnan(args[1].u.n)) return j2_v_bool(1);
      if (args[0].u.n == 0.0 && args[1].u.n == 0.0)
        return j2_v_bool((1.0 / args[0].u.n) == (1.0 / args[1].u.n));
    }
    return j2_v_bool(j2_strict_eq(args[0], args[1]));
  case J2N_PROMISE_RACE: {
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_val v;
    if (argc && args[0].kind == J2_ARR) {
      struct j2_arr *src = (struct j2_arr *)args[0].u.ptr;
      size_t i;
      for (i = 0u; i < src->len && p->state == 0; ++i) {
        struct j2_val el = src->items[i];
        if (el.kind == J2_PROMISE) {
          struct j2_promise *sp = (struct j2_promise *)el.u.ptr;
          if (sp->state == 1) j2_promise_resolve(vm, p, sp->value);
          else if (sp->state == 2) j2_promise_reject(vm, p, sp->value);
        } else j2_promise_resolve(vm, p, el);
      }
    }
    memset(&v, 0, sizeof(v)); v.kind = J2_PROMISE; v.u.ptr = &p->hdr; return v;
  }
  case J2N_PROMISE_ALL_SETTLED: {
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_arr *out = j2_arr_new(vm, 8u);
    struct j2_val v;
    if (argc && args[0].kind == J2_ARR) {
      struct j2_arr *src = (struct j2_arr *)args[0].u.ptr;
      size_t i;
      for (i = 0u; i < src->len; ++i) {
        struct j2_obj *e = j2_obj_new(vm, NULL);
        if (src->items[i].kind == J2_PROMISE) {
          struct j2_promise *sp = (struct j2_promise *)src->items[i].u.ptr;
          if (sp->state == 2) {
            j2_obj_set_c(vm, e, "status", j2_v_str(j2_str_c(vm, "rejected")));
            j2_obj_set_c(vm, e, "reason", sp->value);
          } else {
            j2_obj_set_c(vm, e, "status", j2_v_str(j2_str_c(vm, "fulfilled")));
            j2_obj_set_c(vm, e, "value", sp->value);
          }
        } else {
          j2_obj_set_c(vm, e, "status", j2_v_str(j2_str_c(vm, "fulfilled")));
          j2_obj_set_c(vm, e, "value", src->items[i]);
        }
        j2_arr_push(vm, out, j2_v_obj(e));
      }
    }
    j2_promise_resolve(vm, p, j2_v_arr(out));
    memset(&v, 0, sizeof(v)); v.kind = J2_PROMISE; v.u.ptr = &p->hdr; return v;
  }
  case J2N_QUEUE_MICROTASK:
    if (argc) j2_mtask_push(vm, args[0], j2_v_undef());
    return j2_v_undef();
  case J2N_SYMBOL_CTOR: {
    struct j2_val v; memset(&v, 0, sizeof(v));
    v.kind = J2_SYMBOL;
    v.u.dom_node = (size_t)(++vm->next_sym_id + 100u);
    return v;
  }
  case J2N_WEAKMAP_CTOR: {
    struct j2_map *m = j2_map_new(vm, 0);
    struct j2_val v;
    if (m) m->is_weak = 1u;
    memset(&v, 0, sizeof(v)); v.kind = J2_MAP; v.u.ptr = m ? &m->hdr : NULL; return v;
  }
  case J2N_WEAKSET_CTOR: {
    struct j2_map *m = j2_map_new(vm, 1);
    struct j2_val v;
    if (m) m->is_weak = 1u;
    memset(&v, 0, sizeof(v)); v.kind = J2_SET; v.u.ptr = m ? &m->hdr : NULL; return v;
  }
  case J2N_ARRAYBUF_CTOR: {
    size_t n = argc ? (size_t)j2_to_num(args[0]) : 0u;
    struct j2_obj *ab = j2_obj_new(vm, NULL);
    if (n > 8u * 1024u * 1024u) n = 8u * 1024u * 1024u;
    ab->is_arraybuf = 1u;
    ab->backing = j2_typed_new(vm, 1, n);
    j2_obj_set_c(vm, ab, "byteLength", j2_v_num((double)n));
    return j2_v_obj(ab);
  }
  case J2N_DATAVIEW_CTOR: {
    struct j2_obj *dv = j2_obj_new(vm, NULL);
    dv->is_dataview = 1u;
    if (argc && args[0].kind == J2_OBJ)
      dv->backing = ((struct j2_obj *)args[0].u.ptr)->backing;
    else if (argc && args[0].kind == J2_TYPED)
      dv->backing = (struct j2_typed *)args[0].u.ptr;
    j2_obj_set_c(vm, dv, "byteLength", j2_v_num(dv->backing ? (double)dv->backing->len : 0.0));
    return j2_v_obj(dv);
  }
  case J2N_TEXTENC_CTOR: {
    struct j2_obj *te = j2_obj_new(vm, NULL);
    te->is_textenc = 1u;
    j2_obj_set_c(vm, te, "encoding", j2_v_str(j2_str_c(vm, "utf-8")));
    return j2_v_obj(te);
  }
  case J2N_TEXTDEC_CTOR: {
    struct j2_obj *td = j2_obj_new(vm, NULL);
    td->is_textdec = 1u;
    j2_obj_set_c(vm, td, "encoding", j2_v_str(j2_str_c(vm, "utf-8")));
    return j2_v_obj(td);
  }
  default: return j2_stdlib_call_es_nat(vm, id, aux, args, argc);
  }
}

struct j2_val j2_stdlib_call_arr(struct j2_vm *vm, struct j2_arr *a,
                                 const char *m, size_t mlen,
                                 const struct j2_val *args, size_t argc) {
  if (j2_mem_eq_ci(m, mlen, "push")) {
    size_t i; for (i = 0u; i < argc; ++i) j2_arr_push(vm, a, args[i]);
    return j2_v_num((double)a->len);
  }
  if (j2_mem_eq_ci(m, mlen, "pop"))
    return a->len ? a->items[--a->len] : j2_v_undef();
  if (j2_mem_eq_ci(m, mlen, "shift")) {
    struct j2_val r;
    if (!a->len) return j2_v_undef();
    r = a->items[0];
    if (a->len > 1u) memmove(a->items, a->items + 1u, (a->len - 1u) * sizeof(*a->items));
    a->len--; return r;
  }
  if (j2_mem_eq_ci(m, mlen, "unshift")) {
    size_t i;
    for (i = 0u; i < argc; ++i) j2_arr_push(vm, a, j2_v_undef());
    if (a->len > argc) memmove(a->items + argc, a->items, (a->len - argc) * sizeof(*a->items));
    for (i = 0u; i < argc; ++i) a->items[i] = args[i];
    return j2_v_num((double)a->len);
  }
  if (j2_mem_eq_ci(m, mlen, "join")) {
    struct j2_str *sep = argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, ",");
    struct j2_str *out = j2_str_c(vm, "");
    size_t i;
    for (i = 0u; i < a->len; ++i) {
      if (i > 0u) out = j2_str_cat(vm, out, sep);
      out = j2_str_cat(vm, out, j2_to_str(vm, a->items[i]));
    }
    return j2_v_str(out);
  }
  if (j2_mem_eq_ci(m, mlen, "indexof") && argc) {
    size_t i;
    for (i = 0u; i < a->len; ++i)
      if (j2_strict_eq(a->items[i], args[0])) return j2_v_num((double)i);
    return j2_v_num(-1.0);
  }
  if (j2_mem_eq_ci(m, mlen, "lastindexof") && argc) {
    size_t i;
    for (i = a->len; i > 0u; --i)
      if (j2_strict_eq(a->items[i - 1u], args[0])) return j2_v_num((double)(i - 1u));
    return j2_v_num(-1.0);
  }
  if (j2_mem_eq_ci(m, mlen, "includes") && argc) {
    size_t i;
    for (i = 0u; i < a->len; ++i)
      if (j2_strict_eq(a->items[i], args[0])) return j2_v_bool(1);
    return j2_v_bool(0);
  }
  if (j2_mem_eq_ci(m, mlen, "slice")) {
    int64_t s = argc ? (int64_t)j2_to_num(args[0]) : 0;
    int64_t e = (argc >= 2u) ? (int64_t)j2_to_num(args[1]) : (int64_t)a->len;
    struct j2_arr *r = j2_arr_new(vm, 8u);
    if (s < 0) s = (int64_t)a->len + s;
    if (s < 0) s = 0;
    if (e < 0) e = (int64_t)a->len + e;
    if (e > (int64_t)a->len) e = (int64_t)a->len;
    while (s < e) { j2_arr_push(vm, r, a->items[s]); s++; }
    return j2_v_arr(r);
  }
  if (j2_mem_eq_ci(m, mlen, "splice")) {
    int64_t st = argc ? (int64_t)j2_to_num(args[0]) : 0;
    int64_t del = argc >= 2u ? (int64_t)j2_to_num(args[1]) : ((int64_t)a->len - st);
    struct j2_arr *rem = j2_arr_new(vm, 4u);
    struct j2_arr *rest = j2_arr_new(vm, 8u);
    size_t i, ins = argc > 2u ? argc - 2u : 0u;
    if (st < 0) st = (int64_t)a->len + st;
    if (st < 0) st = 0;
    if (st > (int64_t)a->len) st = (int64_t)a->len;
    if (del < 0) del = 0;
    if (st + del > (int64_t)a->len) del = (int64_t)a->len - st;
    for (i = 0u; i < (size_t)del; ++i) j2_arr_push(vm, rem, a->items[(size_t)st + i]);
    for (i = (size_t)(st + del); i < a->len; ++i) j2_arr_push(vm, rest, a->items[i]);
    a->len = (size_t)st;
    for (i = 0u; i < ins; ++i) j2_arr_push(vm, a, args[2u + i]);
    for (i = 0u; i < rest->len; ++i) j2_arr_push(vm, a, rest->items[i]);
    return j2_v_arr(rem);
  }
  if (j2_mem_eq_ci(m, mlen, "foreach") && argc) {
    size_t i;
    for (i = 0u; i < a->len; ++i) {
      struct j2_val ca[2] = {a->items[i], j2_v_num((double)i)};
      (void)j2_call(vm, args[0], j2_v_undef(), ca, 2u);
      if (vm->flow == 4) break;
    }
    return j2_v_undef();
  }
  if (j2_mem_eq_ci(m, mlen, "map") && argc) {
    struct j2_arr *r = j2_arr_new(vm, a->len + 1u);
    size_t i;
    for (i = 0u; i < a->len; ++i) {
      struct j2_val ca[2] = {a->items[i], j2_v_num((double)i)};
      j2_arr_push(vm, r, j2_call(vm, args[0], j2_v_undef(), ca, 2u));
      if (vm->flow == 4) break;
    }
    return j2_v_arr(r);
  }
  if (j2_mem_eq_ci(m, mlen, "filter") && argc) {
    struct j2_arr *r = j2_arr_new(vm, 8u);
    size_t i;
    for (i = 0u; i < a->len; ++i) {
      struct j2_val ca[2] = {a->items[i], j2_v_num((double)i)};
      if (j2_to_bool(j2_call(vm, args[0], j2_v_undef(), ca, 2u))) j2_arr_push(vm, r, a->items[i]);
      if (vm->flow == 4) break;
    }
    return j2_v_arr(r);
  }
  if (j2_mem_eq_ci(m, mlen, "reduce") && argc) {
    struct j2_val acc = argc >= 2u ? args[1] : (a->len ? a->items[0] : j2_v_undef());
    size_t i = argc >= 2u ? 0u : 1u;
    for (; i < a->len; ++i) {
      struct j2_val ca[3] = {acc, a->items[i], j2_v_num((double)i)};
      acc = j2_call(vm, args[0], j2_v_undef(), ca, 3u);
      if (vm->flow == 4) break;
    }
    return acc;
  }
  if (j2_mem_eq_ci(m, mlen, "find") && argc) {
    size_t i;
    for (i = 0u; i < a->len; ++i) {
      struct j2_val ca[2] = {a->items[i], j2_v_num((double)i)};
      if (j2_to_bool(j2_call(vm, args[0], j2_v_undef(), ca, 2u))) return a->items[i];
    }
    return j2_v_undef();
  }
  if (j2_mem_eq_ci(m, mlen, "findindex") && argc) {
    size_t i;
    for (i = 0u; i < a->len; ++i) {
      struct j2_val ca[2] = {a->items[i], j2_v_num((double)i)};
      if (j2_to_bool(j2_call(vm, args[0], j2_v_undef(), ca, 2u))) return j2_v_num((double)i);
    }
    return j2_v_num(-1.0);
  }
  if (j2_mem_eq_ci(m, mlen, "some") && argc) {
    size_t i;
    for (i = 0u; i < a->len; ++i) {
      struct j2_val ca[2] = {a->items[i], j2_v_num((double)i)};
      if (j2_to_bool(j2_call(vm, args[0], j2_v_undef(), ca, 2u))) return j2_v_bool(1);
    }
    return j2_v_bool(0);
  }
  if (j2_mem_eq_ci(m, mlen, "every") && argc) {
    size_t i;
    for (i = 0u; i < a->len; ++i) {
      struct j2_val ca[2] = {a->items[i], j2_v_num((double)i)};
      if (!j2_to_bool(j2_call(vm, args[0], j2_v_undef(), ca, 2u))) return j2_v_bool(0);
    }
    return j2_v_bool(1);
  }
  if (j2_mem_eq_ci(m, mlen, "sort")) {
    size_t i, j;
    for (i = 1u; i < a->len; ++i) {
      struct j2_val key = a->items[i];
      j = i;
      while (j > 0u) {
        double cmp;
        if (argc && (args[0].kind == J2_FN || args[0].kind == J2_NATFN)) {
          struct j2_val ca[2] = {a->items[j - 1u], key};
          cmp = j2_to_num(j2_call(vm, args[0], j2_v_undef(), ca, 2u));
        } else {
          struct j2_str *sa = j2_to_str(vm, a->items[j - 1u]), *sb = j2_to_str(vm, key);
          cmp = (double)strcmp(sa->data, sb->data);
        }
        if (cmp <= 0.0) break;
        a->items[j] = a->items[j - 1u]; j--;
      }
      a->items[j] = key;
    }
    return j2_v_arr(a);
  }
  if (j2_mem_eq_ci(m, mlen, "flat") || j2_mem_eq_ci(m, mlen, "flatmap") ||
      j2_mem_eq_ci(m, mlen, "at")) {
    int h = 0;
    struct j2_val rv = j2_stdlib_call_arr_es(vm, a, m, mlen, args, argc, &h);
    if (h) return rv;
  }
  if (j2_mem_eq_ci(m, mlen, "fill") && argc) {
    size_t st = argc >= 2u ? (size_t)j2_to_num(args[1]) : 0u;
    size_t en = argc >= 3u ? (size_t)j2_to_num(args[2]) : a->len;
    size_t i;
    if (en > a->len) en = a->len;
    for (i = st; i < en; ++i) a->items[i] = args[0];
    return j2_v_arr(a);
  }
  if (j2_mem_eq_ci(m, mlen, "concat")) {
    struct j2_arr *r = j2_arr_new(vm, a->len + 8u);
    size_t i, k;
    for (i = 0u; i < a->len; ++i) j2_arr_push(vm, r, a->items[i]);
    for (k = 0u; k < argc; ++k) {
      if (args[k].kind == J2_ARR) {
        struct j2_arr *b = (struct j2_arr *)args[k].u.ptr;
        for (i = 0u; i < b->len; ++i) j2_arr_push(vm, r, b->items[i]);
      } else j2_arr_push(vm, r, args[k]);
    }
    return j2_v_arr(r);
  }
  if (j2_mem_eq_ci(m, mlen, "reverse")) {
    size_t i;
    for (i = 0u; i < a->len / 2u; ++i) {
      struct j2_val t = a->items[i];
      a->items[i] = a->items[a->len - 1u - i];
      a->items[a->len - 1u - i] = t;
    }
    return j2_v_arr(a);
  }
  return j2_v_undef();
}

struct j2_val j2_stdlib_call_str(struct j2_vm *vm, struct j2_str *s,
                                 const char *m, size_t mlen,
                                 const struct j2_val *args, size_t argc) {
  if (j2_mem_eq_ci(m, mlen, "touppercase") || j2_mem_eq_ci(m, mlen, "tolowercase")) {
    int up = j2_mem_eq_ci(m, mlen, "touppercase");
    struct j2_str *r = j2_str_new(vm, s->data, s->len);
    size_t i;
    for (i = 0u; i < r->len; ++i) {
      if (up && r->data[i] >= 'a' && r->data[i] <= 'z') r->data[i] -= 32;
      else if (!up && r->data[i] >= 'A' && r->data[i] <= 'Z') r->data[i] += 32;
    }
    return j2_v_str(r);
  }
  if (j2_mem_eq_ci(m, mlen, "trim") || j2_mem_eq_ci(m, mlen, "trimstart") || j2_mem_eq_ci(m, mlen, "trimend")) {
    size_t st = 0u, en = s->len;
    if (!j2_mem_eq_ci(m, mlen, "trimend"))
      while (st < en && (s->data[st] == ' ' || s->data[st] == '\t' || s->data[st] == '\n' || s->data[st] == '\r')) st++;
    if (!j2_mem_eq_ci(m, mlen, "trimstart"))
      while (en > st && (s->data[en - 1u] == ' ' || s->data[en - 1u] == '\t' || s->data[en - 1u] == '\n' || s->data[en - 1u] == '\r')) en--;
    return j2_v_str(j2_str_new(vm, s->data + st, en - st));
  }
  if (j2_mem_eq_ci(m, mlen, "slice") || j2_mem_eq_ci(m, mlen, "substring")) {
    int64_t a = argc ? (int64_t)j2_to_num(args[0]) : 0;
    int64_t b = argc >= 2u ? (int64_t)j2_to_num(args[1]) : (int64_t)s->len;
    if (a < 0) a = (int64_t)s->len + a;
    if (a < 0) a = 0;
    if (b < 0) b = (int64_t)s->len + b;
    if (b > (int64_t)s->len) b = (int64_t)s->len;
    if (b < a) b = a;
    return j2_v_str(j2_str_new(vm, s->data + a, (size_t)(b - a)));
  }
  if (j2_mem_eq_ci(m, mlen, "substr") && argc) {
    int64_t a = (int64_t)j2_to_num(args[0]);
    int64_t ln = argc >= 2u ? (int64_t)j2_to_num(args[1]) : (int64_t)s->len;
    if (a < 0) a = (int64_t)s->len + a;
    if (a < 0) a = 0;
    if (ln < 0) ln = 0;
    if (a + ln > (int64_t)s->len) ln = (int64_t)s->len - a;
    return j2_v_str(j2_str_new(vm, s->data + a, (size_t)(ln > 0 ? ln : 0)));
  }
  if (j2_mem_eq_ci(m, mlen, "indexof") && argc) {
    struct j2_str *n = j2_to_str(vm, args[0]);
    size_t from = argc >= 2u ? (size_t)j2_to_num(args[1]) : 0u;
    const char *hit;
    if (from > s->len) return j2_v_num(-1.0);
    hit = j2_find_sub(s->data + from, s->len - from, n->data, n->len);
    return j2_v_num(hit ? (double)(hit - s->data) : -1.0);
  }
  if (j2_mem_eq_ci(m, mlen, "lastindexof") && argc) {
    struct j2_str *n = j2_to_str(vm, args[0]);
    const char *last = NULL, *cur = s->data;
    size_t rem = s->len;
    while (rem >= n->len && n->len > 0u) {
      const char *hit = j2_find_sub(cur, rem, n->data, n->len);
      if (!hit) break;
      last = hit; cur = hit + 1; rem = s->len - (size_t)(cur - s->data);
    }
    return j2_v_num(last ? (double)(last - s->data) : -1.0);
  }
  if (j2_mem_eq_ci(m, mlen, "includes") && argc) {
    struct j2_str *n = j2_to_str(vm, args[0]);
    return j2_v_bool(j2_find_sub(s->data, s->len, n->data, n->len) != NULL);
  }
  if (j2_mem_eq_ci(m, mlen, "startswith") && argc) {
    struct j2_str *n = j2_to_str(vm, args[0]);
    return j2_v_bool(s->len >= n->len && memcmp(s->data, n->data, n->len) == 0);
  }
  if (j2_mem_eq_ci(m, mlen, "endswith") && argc) {
    struct j2_str *n = j2_to_str(vm, args[0]);
    return j2_v_bool(s->len >= n->len && memcmp(s->data + s->len - n->len, n->data, n->len) == 0);
  }
  if (j2_mem_eq_ci(m, mlen, "repeat") && argc) {
    int cnt = (int)j2_to_num(args[0]);
    struct j2_str *out = j2_str_c(vm, "");
    int i;
    if (cnt > 256) cnt = 256;
    for (i = 0; i < cnt; ++i) out = j2_str_cat(vm, out, s);
    return j2_v_str(out);
  }
  if ((j2_mem_eq_ci(m, mlen, "padstart") || j2_mem_eq_ci(m, mlen, "padend")) && argc) {
    size_t target = (size_t)j2_to_num(args[0]);
    struct j2_str *pad = argc >= 2u ? j2_to_str(vm, args[1]) : j2_str_c(vm, " ");
    struct j2_str *pre = j2_str_c(vm, "");
    int start = j2_mem_eq_ci(m, mlen, "padstart");
    if (target <= s->len || pad->len == 0u) return j2_v_str(s);
    while (pre->len + s->len < target) pre = j2_str_cat(vm, pre, pad);
    pre = j2_str_new(vm, pre->data, target - s->len);
    return j2_v_str(start ? j2_str_cat(vm, pre, s) : j2_str_cat(vm, s, pre));
  }
  if (j2_mem_eq_ci(m, mlen, "charat")) {
    size_t i = argc ? (size_t)j2_to_num(args[0]) : 0u;
    return i >= s->len ? j2_v_str(j2_str_c(vm, "")) : j2_v_str(j2_str_new(vm, &s->data[i], 1u));
  }
  if (j2_mem_eq_ci(m, mlen, "charcodeat") || j2_mem_eq_ci(m, mlen, "codepointat")) {
    size_t i = argc ? (size_t)j2_to_num(args[0]) : 0u;
    return i >= s->len ? j2_v_num(0.0 / 0.0) : j2_v_num((double)(uint8_t)s->data[i]);
  }
  if (j2_mem_eq_ci(m, mlen, "split") && argc) {
    struct j2_arr *r = j2_arr_new(vm, 8u);
    struct j2_str *sep = j2_to_str(vm, args[0]);
    size_t pos = 0u;
    if (sep->len == 0u) {
      for (pos = 0u; pos < s->len; ++pos) j2_arr_push(vm, r, j2_v_str(j2_str_new(vm, &s->data[pos], 1u)));
      return j2_v_arr(r);
    }
    while (pos <= s->len) {
      const char *hit = j2_find_sub(s->data + pos, s->len - pos, sep->data, sep->len);
      if (!hit) { j2_arr_push(vm, r, j2_v_str(j2_str_new(vm, s->data + pos, s->len - pos))); break; }
      j2_arr_push(vm, r, j2_v_str(j2_str_new(vm, s->data + pos, (size_t)(hit - (s->data + pos)))));
      pos = (size_t)(hit - s->data) + sep->len;
    }
    return j2_v_arr(r);
  }
  if ((j2_mem_eq_ci(m, mlen, "replace") || j2_mem_eq_ci(m, mlen, "replaceall")) && argc >= 2u) {
    int all = j2_mem_eq_ci(m, mlen, "replaceall");
    struct j2_str *rep = j2_to_str(vm, args[1]);
    if (args[0].kind == J2_REGEX) {
      struct j2_regex *re = (struct j2_regex *)args[0].u.ptr;
      struct j2_str *out = j2_str_c(vm, "");
      size_t pos = 0u, ms = 0u, me = 0u;
      int global = all || re->flag_g;
      while (pos <= s->len && j2_re_match(re, s->data, s->len, pos, &ms, &me, NULL, NULL, NULL)) {
        out = j2_str_cat(vm, out, j2_str_new(vm, s->data + pos, ms - pos));
        out = j2_str_cat(vm, out, rep);
        pos = (me > ms) ? me : (pos + 1u);
        if (!global) break;
      }
      out = j2_str_cat(vm, out, j2_str_new(vm, s->data + pos, s->len - pos));
      return j2_v_str(out);
    } else {
      struct j2_str *n = j2_to_str(vm, args[0]);
      struct j2_str *out = j2_str_c(vm, "");
      size_t pos = 0u;
      if (n->len == 0u) return j2_v_str(s);
      for (;;) {
        const char *hit = j2_find_sub(s->data + pos, s->len - pos, n->data, n->len);
        if (!hit) break;
        out = j2_str_cat(vm, out, j2_str_new(vm, s->data + pos, (size_t)(hit - (s->data + pos))));
        out = j2_str_cat(vm, out, rep);
        pos = (size_t)(hit - s->data) + n->len;
        if (!all) break;
      }
      out = j2_str_cat(vm, out, j2_str_new(vm, s->data + pos, s->len - pos));
      return j2_v_str(out);
    }
  }
  if (j2_mem_eq_ci(m, mlen, "match") && argc && args[0].kind == J2_REGEX) {
    size_t cs[10], ce[10]; int ncap = 0, i;
    if (j2_re_match((struct j2_regex *)args[0].u.ptr, s->data, s->len, 0u, NULL, NULL, cs, ce, &ncap)) {
      struct j2_arr *r = j2_arr_new(vm, 4u);
      for (i = 0; i < ncap; ++i) j2_arr_push(vm, r, j2_v_str(j2_str_new(vm, s->data + cs[i], ce[i] - cs[i])));
      return j2_v_arr(r);
    }
    return j2_v_null();
  }
  if (j2_mem_eq_ci(m, mlen, "search") && argc && args[0].kind == J2_REGEX) {
    size_t ms = 0u, me = 0u;
    return j2_re_match((struct j2_regex *)args[0].u.ptr, s->data, s->len, 0u, &ms, &me, NULL, NULL, NULL)
               ? j2_v_num((double)ms) : j2_v_num(-1.0);
  }
  if (j2_mem_eq_ci(m, mlen, "localecompare") && argc)
    return j2_v_num((double)strcmp(s->data, j2_to_str(vm, args[0])->data));
  return j2_v_undef();
}

struct j2_val j2_stdlib_call_re(struct j2_vm *vm, struct j2_regex *re,
                                const char *m, size_t mlen,
                                const struct j2_val *args, size_t argc) {
  struct j2_str *s = argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "");
  size_t ms = 0u, me = 0u, cs[10], ce[10]; int ncap = 0, i;
  if (j2_mem_eq_ci(m, mlen, "test"))
    return j2_v_bool(j2_re_match(re, s->data, s->len, 0u, &ms, &me, NULL, NULL, NULL));
  if (j2_mem_eq_ci(m, mlen, "exec")) {
    if (j2_re_match(re, s->data, s->len, 0u, &ms, &me, cs, ce, &ncap)) {
      struct j2_arr *r = j2_arr_new(vm, 4u);
      for (i = 0; i < ncap; ++i) j2_arr_push(vm, r, j2_v_str(j2_str_new(vm, s->data + cs[i], ce[i] - cs[i])));
      return j2_v_arr(r);
    }
    return j2_v_null();
  }
  return j2_v_undef();
}

struct j2_val j2_stdlib_call_map(struct j2_vm *vm, struct j2_map *mp,
                                 const char *m, size_t mlen,
                                 const struct j2_val *args, size_t argc) {
  size_t i;
  if (j2_mem_eq_ci(m, mlen, "set") || j2_mem_eq_ci(m, mlen, "add")) {
    struct j2_val k = argc ? args[0] : j2_v_undef();
    struct j2_val v = (mp->is_set || argc < 2u) ? j2_v_bool(1) : args[1];
    struct j2_val r;
    if (mp->is_weak && k.kind != J2_OBJ && k.kind != J2_ARR &&
        k.kind != J2_FN && k.kind != J2_MAP && k.kind != J2_SET &&
        k.kind != J2_PROMISE && k.kind != J2_REGEX && k.kind != J2_TYPED) {
      j2_throw_err(vm, "TypeError", "Invalid value used as weak key");
      return j2_v_undef();
    }
    for (i = 0u; i < mp->cap; ++i)
      if (mp->entries[i].used && j2_strict_eq(mp->entries[i].key, k)) {
        mp->entries[i].val = v; goto ret_self;
      }
    for (i = 0u; i < mp->cap; ++i)
      if (!mp->entries[i].used) {
        mp->entries[i].used = 1u; mp->entries[i].key = k; mp->entries[i].val = v;
        mp->count++; break;
      }
  ret_self:
    memset(&r, 0, sizeof(r)); r.kind = mp->is_set ? J2_SET : J2_MAP; r.u.ptr = &mp->hdr; return r;
  }
  if (j2_mem_eq_ci(m, mlen, "get") && argc) {
    for (i = 0u; i < mp->cap; ++i)
      if (mp->entries[i].used && j2_strict_eq(mp->entries[i].key, args[0])) return mp->entries[i].val;
    return j2_v_undef();
  }
  if (j2_mem_eq_ci(m, mlen, "has") && argc) {
    for (i = 0u; i < mp->cap; ++i)
      if (mp->entries[i].used && j2_strict_eq(mp->entries[i].key, args[0])) return j2_v_bool(1);
    return j2_v_bool(0);
  }
  if (j2_mem_eq_ci(m, mlen, "delete") && argc) {
    for (i = 0u; i < mp->cap; ++i)
      if (mp->entries[i].used && j2_strict_eq(mp->entries[i].key, args[0])) {
        mp->entries[i].used = 0u; mp->count--; return j2_v_bool(1);
      }
    return j2_v_bool(0);
  }
  if (j2_mem_eq_ci(m, mlen, "clear")) {
    for (i = 0u; i < mp->cap; ++i) mp->entries[i].used = 0u;
    mp->count = 0u; return j2_v_undef();
  }
  if (j2_mem_eq_ci(m, mlen, "foreach") && argc) {
    for (i = 0u; i < mp->cap; ++i)
      if (mp->entries[i].used) {
        struct j2_val ca[2] = {mp->is_set ? mp->entries[i].key : mp->entries[i].val, mp->entries[i].key};
        (void)j2_call(vm, args[0], j2_v_undef(), ca, 2u);
      }
    return j2_v_undef();
  }
  return j2_v_undef();
}

struct j2_val j2_stdlib_call_promise(struct j2_vm *vm, struct j2_promise *p,
                                     const char *m, size_t mlen,
                                     const struct j2_val *args, size_t argc) {
  struct j2_val r;
  struct j2_promise *np = NULL;
  if (j2_mem_eq_ci(m, mlen, "then"))
    np = j2_promise_then(vm, p, argc ? args[0] : j2_v_undef(), argc >= 2u ? args[1] : j2_v_undef());
  else if (j2_mem_eq_ci(m, mlen, "catch"))
    np = j2_promise_then(vm, p, j2_v_undef(), argc ? args[0] : j2_v_undef());
  else if (j2_mem_eq_ci(m, mlen, "finally")) {
    if (argc && (args[0].kind == J2_FN || args[0].kind == J2_NATFN))
      (void)j2_call(vm, args[0], j2_v_undef(), NULL, 0u);
    np = j2_promise_then(vm, p, j2_v_undef(), j2_v_undef());
  }
  if (!np) return j2_v_undef();
  memset(&r, 0, sizeof(r)); r.kind = J2_PROMISE; r.u.ptr = &np->hdr; return r;
}

struct j2_val j2_stdlib_call_typed(struct j2_vm *vm, struct j2_typed *t,
                                   const char *m, size_t mlen,
                                   const struct j2_val *args, size_t argc) {
  if (j2_mem_eq_ci(m, mlen, "set") && argc && t->bytes) {
    size_t off = argc >= 2u ? (size_t)j2_to_num(args[1]) : 0u;
    if (args[0].kind == J2_ARR) {
      struct j2_arr *a = (struct j2_arr *)args[0].u.ptr;
      size_t i;
      for (i = 0u; i < a->len && off + i < t->len; ++i)
        if (t->elem_kind == 1) t->bytes[off + i] = (uint8_t)j2_to_num(a->items[i]);
    } else if (args[0].kind == J2_TYPED) {
      struct j2_typed *s = (struct j2_typed *)args[0].u.ptr;
      if (s->bytes && t->elem_kind == 1 && s->elem_kind == 1 && off + s->len <= t->len)
        memcpy(t->bytes + off, s->bytes, s->len);
    }
    return j2_v_undef();
  }
  if (j2_mem_eq_ci(m, mlen, "slice") || j2_mem_eq_ci(m, mlen, "subarray")) {
    size_t st = argc ? (size_t)j2_to_num(args[0]) : 0u;
    size_t en = argc >= 2u ? (size_t)j2_to_num(args[1]) : t->len;
    struct j2_typed *nt;
    size_t stride = t->elem_kind == 5 ? 4u : (size_t)t->elem_kind;
    struct j2_val v;
    if (st > t->len) st = t->len;
    if (en > t->len) en = t->len;
    if (en < st) en = st;
    nt = j2_typed_new(vm, t->elem_kind, en - st);
    if (nt && nt->bytes && t->bytes && en > st)
      memcpy(nt->bytes, t->bytes + st * stride, (en - st) * stride);
    memset(&v, 0, sizeof(v)); v.kind = J2_TYPED; v.u.ptr = &nt->hdr; return v;
  }
  return j2_v_undef();
}

struct j2_val j2_stdlib_call_obj(struct j2_vm *vm, struct j2_obj *o,
                                 const char *m, size_t mlen,
                                 const struct j2_val *args, size_t argc) {
  if (o->is_date && j2_mem_eq_ci(m, mlen, "gettime")) return j2_v_num(o->date_ms);
  if (j2_mem_eq_ci(m, mlen, "hasownproperty") && argc) {
    struct j2_str *k = j2_to_str(vm, args[0]);
    return j2_v_bool(j2_obj_get_raw(o, k->data, k->len, NULL, NULL));
  }
  if (j2_mem_eq_ci(m, mlen, "tostring")) return j2_v_str(j2_to_str(vm, j2_v_obj(o)));
  return j2_v_undef();
}
