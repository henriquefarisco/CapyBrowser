/*
 * CapyJS 2.0: Standard Library — JSON, Promise + microtasks, RegExp, Object,
 * Array, String, Math, Date, Map/Set, Error, URL, Base64, URI encoding.
 */
#include "capy_js2.h"

#include <string.h>

/* ---- Microtask Queue & Promise ------------------------------------------ */

void j2_mtask_push(struct j2_vm *vm, struct j2_val fn, struct j2_val arg) {
  size_t next = (vm->mtask_tail + 1u) & 127u;
  if (next == vm->mtask_head) return;
  vm->mtasks[vm->mtask_tail].fn = fn;
  vm->mtasks[vm->mtask_tail].arg = arg;
  vm->mtask_tail = next;
}

void j2_drain_microtasks(struct j2_vm *vm) {
  int guard = 0;
  vm->gc_lock++;
  while (vm->mtask_head != vm->mtask_tail && guard++ < 512) {
    struct j2_microtask mt = vm->mtasks[vm->mtask_head];
    vm->mtask_head = (vm->mtask_head + 1u) & 127u;
    if (mt.fn.kind == J2_FN || mt.fn.kind == J2_NATFN) {
      int saved_flow = vm->flow;
      vm->flow = 0;
      (void)j2_call(vm, mt.fn, j2_v_undef(), &mt.arg, 1u);
      if (vm->flow == 4) vm->flow = 0;
      else vm->flow = saved_flow;
    }
  }
  vm->gc_lock--;
}

static void j2_promise_notify(struct j2_vm *vm, struct j2_promise *p) {
  size_t i;
  for (i = 0u; i < p->waiter_count; ++i) {
    struct j2_promise_waiter w = p->waiters[i];
    struct j2_val cb = (p->state == 1) ? w.on_fulfill : w.on_reject;
    if (cb.kind == J2_FN || cb.kind == J2_NATFN) {
      struct j2_val res = j2_call(vm, cb, j2_v_undef(), &p->value, 1u);
      if (vm->flow == 4) {
        vm->flow = 0;
        if (w.next_promise) j2_promise_reject(vm, w.next_promise, vm->thrown_val);
      } else if (w.next_promise) {
        if (res.kind == J2_PROMISE) {
          struct j2_promise *rp = (struct j2_promise *)res.u.ptr;
          if (rp->state == 1) j2_promise_resolve(vm, w.next_promise, rp->value);
          else if (rp->state == 2) j2_promise_reject(vm, w.next_promise, rp->value);
        } else {
          j2_promise_resolve(vm, w.next_promise, res);
        }
      }
    } else if (w.next_promise) {
      if (p->state == 1) j2_promise_resolve(vm, w.next_promise, p->value);
      else j2_promise_reject(vm, w.next_promise, p->value);
    }
  }
  p->waiter_count = 0u;
}

void j2_promise_resolve(struct j2_vm *vm, struct j2_promise *p,
                        struct j2_val v) {
  if (!p || p->state != 0) return;
  if (v.kind == J2_PROMISE && (struct j2_promise *)v.u.ptr != p) {
    struct j2_promise *rp = (struct j2_promise *)v.u.ptr;
    if (rp->state == 1) { p->state = 1; p->value = rp->value; }
    else if (rp->state == 2) { p->state = 2; p->value = rp->value; }
    else return;
  } else {
    p->state = 1;
    p->value = v;
  }
  j2_promise_notify(vm, p);
}

void j2_promise_reject(struct j2_vm *vm, struct j2_promise *p,
                       struct j2_val v) {
  if (!p || p->state != 0) return;
  p->state = 2;
  p->value = v;
  j2_promise_notify(vm, p);
}

struct j2_promise *j2_promise_then(struct j2_vm *vm, struct j2_promise *p,
                                   struct j2_val on_f, struct j2_val on_r) {
  struct j2_promise *np = j2_promise_new(vm);
  if (!p || !np) return np;
  if (p->waiter_count >= p->waiter_cap) {
    size_t ncap = p->waiter_cap ? p->waiter_cap * 2u : 4u;
    struct j2_promise_waiter *nw =
        (struct j2_promise_waiter *)j2_raw_alloc(vm, ncap * sizeof(*nw));
    if (!nw) return np;
    if (p->waiters) {
      memcpy(nw, p->waiters, p->waiter_count * sizeof(*nw));
      j2_raw_free(vm, p->waiters, p->waiter_cap * sizeof(*nw));
    }
    p->waiters = nw;
    p->waiter_cap = ncap;
  }
  p->waiters[p->waiter_count].on_fulfill = on_f;
  p->waiters[p->waiter_count].on_reject = on_r;
  p->waiters[p->waiter_count].next_promise = np;
  p->waiter_count++;
  if (p->state != 0) {
    struct j2_val cb = (p->state == 1) ? on_f : on_r;
    if (cb.kind == J2_FN || cb.kind == J2_NATFN) {
      j2_promise_notify(vm, p);
    } else {
      p->waiter_count--;
      if (p->state == 1) j2_promise_resolve(vm, np, p->value);
      else j2_promise_reject(vm, np, p->value);
    }
  }
  (void)j2_mtask_push;
  return np;
}

/* ---- JSON parse / stringify --------------------------------------------- */

static size_t jp_ws(const char *s, size_t len, size_t p) {
  while (p < len && (s[p] == ' ' || s[p] == '\t' || s[p] == '\n' || s[p] == '\r')) p++;
  return p;
}

static struct j2_val jp_val(struct j2_vm *vm, const char *s, size_t len,
                            size_t *pos, int depth);

static struct j2_str *jp_str(struct j2_vm *vm, const char *s, size_t len,
                             size_t *pos) {
  size_t p = *pos, cap = 64u, o = 0u;
  char *buf;
  struct j2_str *res;
  if (p >= len || s[p] != '"') return j2_str_c(vm, "");
  p++;
  buf = (char *)j2_raw_alloc(vm, cap);
  while (p < len && s[p] != '"') {
    char c = s[p++];
    if (c == '\\' && p < len) {
      char e = s[p++];
      if (e == 'n') c = '\n';
      else if (e == 'r') c = '\r';
      else if (e == 't') c = '\t';
      else if (e == 'u' && p + 4u <= len) {
        uint32_t cp = 0u;
        int k;
        for (k = 0; k < 4; ++k) {
          char h = s[p + k];
          int d = (h >= '0' && h <= '9') ? (h - '0')
                : (h >= 'a' && h <= 'f') ? (h - 'a' + 10)
                : (h >= 'A' && h <= 'F') ? (h - 'A' + 10) : 0;
          cp = (cp << 4) | (uint32_t)d;
        }
        p += 4u;
        if (cp < 0x80u) c = (char)cp;
        else if (cp < 0x800u && o + 2u < cap) {
          buf[o++] = (char)(0xC0u | (cp >> 6));
          c = (char)(0x80u | (cp & 0x3Fu));
        } else c = '?';
      } else c = e;
    }
    if (o + 4u >= cap) {
      size_t ncap = cap * 2u;
      char *nb = (char *)j2_raw_alloc(vm, ncap);
      if (!nb) break;
      memcpy(nb, buf, o);
      j2_raw_free(vm, buf, cap);
      buf = nb;
      cap = ncap;
    }
    buf[o++] = c;
  }
  if (p < len && s[p] == '"') p++;
  *pos = p;
  res = j2_str_new(vm, buf, o);
  j2_raw_free(vm, buf, cap);
  return res;
}

static struct j2_val jp_val(struct j2_vm *vm, const char *s, size_t len,
                            size_t *pos, int depth) {
  size_t p = jp_ws(s, len, *pos);
  if (depth > 32 || p >= len) { *pos = p; return j2_v_undef(); }
  if (s[p] == '"') { *pos = p; return j2_v_str(jp_str(vm, s, len, pos)); }
  if (s[p] == '{') {
    struct j2_obj *o = j2_obj_new(vm, NULL);
    p = jp_ws(s, len, p + 1u);
    while (p < len && s[p] != '}') {
      struct j2_str *k;
      struct j2_val v;
      if (s[p] != '"') break;
      k = jp_str(vm, s, len, &p);
      p = jp_ws(s, len, p);
      if (p < len && s[p] == ':') p++;
      v = jp_val(vm, s, len, &p, depth + 1);
      if (k) j2_obj_set(vm, o, k->data, k->len, v);
      p = jp_ws(s, len, p);
      if (p < len && s[p] == ',') p = jp_ws(s, len, p + 1u);
      else break;
    }
    if (p < len && s[p] == '}') p++;
    *pos = p;
    return j2_v_obj(o);
  }
  if (s[p] == '[') {
    struct j2_arr *a = j2_arr_new(vm, 8u);
    p = jp_ws(s, len, p + 1u);
    while (p < len && s[p] != ']') {
      j2_arr_push(vm, a, jp_val(vm, s, len, &p, depth + 1));
      p = jp_ws(s, len, p);
      if (p < len && s[p] == ',') p = jp_ws(s, len, p + 1u);
      else break;
    }
    if (p < len && s[p] == ']') p++;
    *pos = p;
    return j2_v_arr(a);
  }
  if (p + 4u <= len && memcmp(s + p, "true", 4u) == 0) { *pos = p + 4u; return j2_v_bool(1); }
  if (p + 5u <= len && memcmp(s + p, "false", 5u) == 0) { *pos = p + 5u; return j2_v_bool(0); }
  if (p + 4u <= len && memcmp(s + p, "null", 4u) == 0) { *pos = p + 4u; return j2_v_null(); }
  {
    size_t st = p;
    double n = 0.0;
    while (p < len && (s[p] == '-' || s[p] == '+' || s[p] == '.' ||
                       s[p] == 'e' || s[p] == 'E' ||
                       (s[p] >= '0' && s[p] <= '9'))) p++;
    if (p > st && j2_parse_num(s + st, p - st, &n)) {
      *pos = p;
      return j2_v_num(n);
    }
  }
  j2_throw_err(vm, "SyntaxError", "Invalid JSON");
  return j2_v_undef();
}

struct j2_val j2_json_parse(struct j2_vm *vm, const char *s, size_t len) {
  size_t p = 0u;
  if (!s) return j2_v_undef();
  return jp_val(vm, s, len, &p, 0);
}

static struct j2_str *js_esc_str(struct j2_vm *vm, const struct j2_str *st) {
  struct j2_str *out = j2_str_c(vm, "\"");
  size_t i;
  for (i = 0u; i < st->len; ++i) {
    char c = st->data[i];
    if (c == '"') out = j2_str_cat(vm, out, j2_str_c(vm, "\\\""));
    else if (c == '\\') out = j2_str_cat(vm, out, j2_str_c(vm, "\\\\"));
    else if (c == '\n') out = j2_str_cat(vm, out, j2_str_c(vm, "\\n"));
    else if (c == '\r') out = j2_str_cat(vm, out, j2_str_c(vm, "\\r"));
    else if (c == '\t') out = j2_str_cat(vm, out, j2_str_c(vm, "\\t"));
    else out = j2_str_cat(vm, out, j2_str_new(vm, &c, 1u));
  }
  return j2_str_cat(vm, out, j2_str_c(vm, "\""));
}

static struct j2_str *js_indent_cat(struct j2_vm *vm, struct j2_str *out,
                                    const char *ind, size_t ilen, int depth) {
  int k;
  out = j2_str_cat(vm, out, j2_str_c(vm, "\n"));
  for (k = 0; k < depth; ++k) out = j2_str_cat(vm, out, j2_str_new(vm, ind, ilen));
  return out;
}

static struct j2_str *js_stringify_ex(struct j2_vm *vm, struct j2_val v,
                                      int depth, const char *ind, size_t ilen) {
  if (depth > 20) return j2_str_c(vm, "null");
  switch (v.kind) {
  case J2_NULL:
  case J2_UNDEF: return j2_str_c(vm, "null");
  case J2_BOOL: return j2_str_c(vm, v.u.b ? "true" : "false");
  case J2_NUM: {
    char b[64];
    return j2_str_new(vm, b, j2_fmt_num(v.u.n, b, sizeof(b)));
  }
  case J2_STR: return js_esc_str(vm, (const struct j2_str *)v.u.ptr);
  case J2_ARR: {
    struct j2_arr *a = (struct j2_arr *)v.u.ptr;
    struct j2_str *out = j2_str_c(vm, "[");
    size_t i;
    if (a->len == 0u) return j2_str_c(vm, "[]");
    for (i = 0u; i < a->len; ++i) {
      if (i > 0u) out = j2_str_cat(vm, out, j2_str_c(vm, ","));
      if (ilen > 0u) out = js_indent_cat(vm, out, ind, ilen, depth + 1);
      out = j2_str_cat(vm, out, js_stringify_ex(vm, a->items[i], depth + 1, ind, ilen));
    }
    if (ilen > 0u) out = js_indent_cat(vm, out, ind, ilen, depth);
    return j2_str_cat(vm, out, j2_str_c(vm, "]"));
  }
  case J2_OBJ: {
    struct j2_obj *o = (struct j2_obj *)v.u.ptr;
    struct j2_str *out = j2_str_c(vm, "{");
    size_t i;
    int first = 1;
    for (i = 0u; i < o->cap; ++i) {
      if (!o->props[i].used || !o->props[i].key) continue;
      if (o->props[i].val.kind == J2_UNDEF || o->props[i].val.kind == J2_FN ||
          o->props[i].val.kind == J2_NATFN)
        continue;
      if (!first) out = j2_str_cat(vm, out, j2_str_c(vm, ","));
      first = 0;
      if (ilen > 0u) out = js_indent_cat(vm, out, ind, ilen, depth + 1);
      out = j2_str_cat(vm, out, js_esc_str(vm, o->props[i].key));
      out = j2_str_cat(vm, out, j2_str_c(vm, ilen > 0u ? ": " : ":"));
      out = j2_str_cat(vm, out, js_stringify_ex(vm, o->props[i].val, depth + 1, ind, ilen));
    }
    if (first) return j2_str_c(vm, "{}");
    if (ilen > 0u) out = js_indent_cat(vm, out, ind, ilen, depth);
    return j2_str_cat(vm, out, j2_str_c(vm, "}"));
  }
  default: return j2_str_c(vm, "null");
  }
}

struct j2_str *j2_json_stringify(struct j2_vm *vm, struct j2_val v, int depth) {
  return js_stringify_ex(vm, v, depth, NULL, 0u);
}

/* ---- Base64 + URI helpers ----------------------------------------------- */

static struct j2_str *j2_btoa(struct j2_vm *vm, const struct j2_str *s) {
  static const char tbl[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  struct j2_str *out = j2_str_c(vm, "");
  size_t i;
  for (i = 0u; i < s->len; i += 3u) {
    uint32_t a = (uint8_t)s->data[i];
    uint32_t b = (i + 1u < s->len) ? (uint8_t)s->data[i + 1u] : 0u;
    uint32_t c = (i + 2u < s->len) ? (uint8_t)s->data[i + 2u] : 0u;
    uint32_t t = (a << 16) | (b << 8) | c;
    char ch[4];
    ch[0] = tbl[(t >> 18) & 63u];
    ch[1] = tbl[(t >> 12) & 63u];
    ch[2] = (i + 1u < s->len) ? tbl[(t >> 6) & 63u] : '=';
    ch[3] = (i + 2u < s->len) ? tbl[t & 63u] : '=';
    out = j2_str_cat(vm, out, j2_str_new(vm, ch, 4u));
  }
  return out;
}

static int b64_idx(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return 26 + (c - 'a');
  if (c >= '0' && c <= '9') return 52 + (c - '0');
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

static struct j2_str *j2_atob(struct j2_vm *vm, const struct j2_str *s) {
  struct j2_str *out = j2_str_c(vm, "");
  size_t i;
  for (i = 0u; i + 3u < s->len; i += 4u) {
    int a = b64_idx(s->data[i]), b = b64_idx(s->data[i + 1u]);
    int c = b64_idx(s->data[i + 2u]), d = b64_idx(s->data[i + 3u]);
    char buf[3];
    size_t n = 1u;
    if (a < 0 || b < 0) break;
    buf[0] = (char)((a << 2) | (b >> 4));
    if (c >= 0) { buf[1] = (char)(((b & 15) << 4) | (c >> 2)); n = 2u; }
    if (d >= 0) { buf[2] = (char)(((c & 3) << 6) | d); n = 3u; }
    out = j2_str_cat(vm, out, j2_str_new(vm, buf, n));
  }
  return out;
}

static struct j2_str *j2_encode_uri(struct j2_vm *vm, const struct j2_str *s) {
  static const char hex[] = "0123456789ABCDEF";
  struct j2_str *out = j2_str_c(vm, "");
  size_t i;
  for (i = 0u; i < s->len; ++i) {
    unsigned char c = (unsigned char)s->data[i];
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
      char ch = (char)c;
      out = j2_str_cat(vm, out, j2_str_new(vm, &ch, 1u));
    } else {
      char e[3] = {'%', hex[c >> 4], hex[c & 15u]};
      out = j2_str_cat(vm, out, j2_str_new(vm, e, 3u));
    }
  }
  return out;
}

static int j2_hx(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static struct j2_str *j2_decode_uri(struct j2_vm *vm, const struct j2_str *s) {
  struct j2_str *out = j2_str_c(vm, "");
  size_t i;
  for (i = 0u; i < s->len; ++i) {
    char c = s->data[i];
    if (c == '%' && i + 2u < s->len) {
      int h0 = j2_hx(s->data[i + 1u]), h1 = j2_hx(s->data[i + 2u]);
      if (h0 >= 0 && h1 >= 0) {
        c = (char)((h0 << 4) | h1);
        i += 2u;
      }
    }
    out = j2_str_cat(vm, out, j2_str_new(vm, &c, 1u));
  }
  return out;
}

/* ---- Register Standard Globals ------------------------------------------ */

void j2_stdlib_register_globals(struct j2_vm *vm) {
  struct j2_obj *json_o = j2_obj_new(vm, NULL);
  struct j2_obj *obj_ns = j2_obj_new(vm, NULL);
  struct j2_obj *arr_ns = j2_obj_new(vm, NULL);
  struct j2_obj *str_ns = j2_obj_new(vm, NULL);
  struct j2_obj *prom_ns = j2_obj_new(vm, NULL);
  struct j2_obj *date_ns = j2_obj_new(vm, NULL);
  struct j2_obj *math_o = j2_obj_new(vm, NULL);
  static const char *const math_fns[] = {
      "abs", "floor", "ceil", "round", "trunc", "sqrt", "sin", "cos", "pow",
      "min", "max", "random", "exp", "log", "sign"};
  size_t i;

  vm->math_obj = math_o;
  j2_obj_set_c(vm, math_o, "PI", j2_v_num(3.14159265358979323846));
  j2_obj_set_c(vm, math_o, "E", j2_v_num(2.71828182845904523536));
  for (i = 0u; i < sizeof(math_fns) / sizeof(math_fns[0]); ++i)
    j2_obj_set_c(vm, math_o, math_fns[i], j2_v_nat(J2N_MATH_FN, (uint16_t)i, 0u));
  j2_env_def(vm, vm->global_env, "Math", 4u, j2_v_obj(math_o), 0);

  j2_obj_set_c(vm, json_o, "parse", j2_v_nat(J2N_JSON_PARSE, 0u, 0u));
  j2_obj_set_c(vm, json_o, "stringify", j2_v_nat(J2N_JSON_STRINGIFY, 0u, 0u));
  j2_env_def(vm, vm->global_env, "JSON", 4u, j2_v_obj(json_o), 0);

  j2_obj_set_c(vm, obj_ns, "keys", j2_v_nat(J2N_OBJ_KEYS, 0u, 0u));
  j2_obj_set_c(vm, obj_ns, "values", j2_v_nat(J2N_OBJ_VALUES, 0u, 0u));
  j2_obj_set_c(vm, obj_ns, "entries", j2_v_nat(J2N_OBJ_ENTRIES, 0u, 0u));
  j2_obj_set_c(vm, obj_ns, "assign", j2_v_nat(J2N_OBJ_ASSIGN, 0u, 0u));
  j2_obj_set_c(vm, obj_ns, "create", j2_v_nat(J2N_OBJ_CREATE, 0u, 0u));
  j2_obj_set_c(vm, obj_ns, "freeze", j2_v_nat(J2N_OBJ_FREEZE, 0u, 0u));
  j2_obj_set_c(vm, obj_ns, "hasOwn", j2_v_nat(J2N_OBJ_HAS_OWN, 0u, 0u));
  j2_obj_set_c(vm, obj_ns, "fromEntries", j2_v_nat(J2N_OBJ_FROM_ENTRIES, 0u, 0u));
  j2_obj_set_c(vm, obj_ns, "defineProperty", j2_v_nat(J2N_OBJ_DEF_PROP, 0u, 0u));
  j2_env_def(vm, vm->global_env, "Object", 6u, j2_v_obj(obj_ns), 0);

  j2_obj_set_c(vm, arr_ns, "isArray", j2_v_nat(J2N_ARR_IS_ARRAY, 0u, 0u));
  j2_obj_set_c(vm, arr_ns, "from", j2_v_nat(J2N_ARR_FROM, 0u, 0u));
  j2_env_def(vm, vm->global_env, "Array", 5u, j2_v_obj(arr_ns), 0);

  vm->str_ns = str_ns;
  j2_obj_set_c(vm, str_ns, "fromCharCode", j2_v_nat(J2N_STR_FROM_CHAR, 0u, 0u));
  j2_env_def(vm, vm->global_env, "String", 6u, j2_v_nat(J2N_STRING, 0u, 0u), 0);

  vm->promise_ns = prom_ns;
  j2_obj_set_c(vm, prom_ns, "resolve", j2_v_nat(J2N_PROMISE_RESOLVE, 0u, 0u));
  j2_obj_set_c(vm, prom_ns, "reject", j2_v_nat(J2N_PROMISE_REJECT, 0u, 0u));
  j2_obj_set_c(vm, prom_ns, "all", j2_v_nat(J2N_PROMISE_ALL, 0u, 0u));
  j2_obj_set_c(vm, prom_ns, "race", j2_v_nat(J2N_PROMISE_RACE, 0u, 0u));
  j2_env_def(vm, vm->global_env, "Promise", 7u, j2_v_nat(J2N_PROMISE_CTOR, 0u, 0u), 0);

  vm->date_ns = date_ns;
  j2_obj_set_c(vm, date_ns, "now", j2_v_nat(J2N_DATE_NOW, 0u, 0u));
  j2_env_def(vm, vm->global_env, "Date", 4u, j2_v_nat(J2N_DATE_CTOR, 0u, 0u), 0);

  j2_env_def(vm, vm->global_env, "parseInt", 8u, j2_v_nat(J2N_PARSE_INT, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "parseFloat", 10u, j2_v_nat(J2N_PARSE_FLOAT, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "isNaN", 5u, j2_v_nat(J2N_IS_NAN, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "isFinite", 8u, j2_v_nat(J2N_IS_FINITE, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "Number", 6u, j2_v_nat(J2N_NUMBER, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "Boolean", 7u, j2_v_nat(J2N_BOOLEAN, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "encodeURIComponent", 18u, j2_v_nat(J2N_ENCODE_URI, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "decodeURIComponent", 18u, j2_v_nat(J2N_DECODE_URI, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "btoa", 4u, j2_v_nat(J2N_BTOA, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "atob", 4u, j2_v_nat(J2N_ATOB, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "Error", 5u, j2_v_nat(J2N_ERROR_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "TypeError", 9u, j2_v_nat(J2N_ERROR_CTOR, 1u, 0u), 0);
  j2_env_def(vm, vm->global_env, "RangeError", 10u, j2_v_nat(J2N_ERROR_CTOR, 2u, 0u), 0);
  j2_env_def(vm, vm->global_env, "SyntaxError", 11u, j2_v_nat(J2N_ERROR_CTOR, 3u, 0u), 0);
  j2_env_def(vm, vm->global_env, "ReferenceError", 14u, j2_v_nat(J2N_ERROR_CTOR, 4u, 0u), 0);
  j2_env_def(vm, vm->global_env, "Map", 3u, j2_v_nat(J2N_MAP_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "Set", 3u, j2_v_nat(J2N_SET_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "RegExp", 6u, j2_v_nat(J2N_REGEXP_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "Uint8Array", 10u, j2_v_nat(J2N_TYPED_CTOR, 1u, 0u), 0);
  j2_env_def(vm, vm->global_env, "Int32Array", 10u, j2_v_nat(J2N_TYPED_CTOR, 4u, 0u), 0);
  j2_env_def(vm, vm->global_env, "Float32Array", 12u, j2_v_nat(J2N_TYPED_CTOR, 5u, 0u), 0);
  j2_env_def(vm, vm->global_env, "Float64Array", 12u, j2_v_nat(J2N_TYPED_CTOR, 8u, 0u), 0);
  j2_stdlib_register_extra(vm, obj_ns, prom_ns);
}

void j2_stdlib_mirror_window(struct j2_vm *vm) {
  static const char *const k_std[] = {
    "Math", "JSON", "Object", "Array", "String", "Number", "Boolean", "RegExp",
    "Date", "Promise", "Map", "Set", "Error", "TypeError", "RangeError",
    "SyntaxError", "ReferenceError", "Uint8Array", "Int32Array", "Float32Array",
    "Float64Array", "parseInt", "parseFloat", "isNaN", "isFinite",
    "encodeURIComponent", "decodeURIComponent", "btoa", "atob"
  };
  size_t i;
  struct j2_val wv = j2_v_obj(vm->window_obj), v;
  j2_env_def(vm, vm->global_env, "self", 4u, wv, 0);
  j2_obj_set_c(vm, vm->window_obj, "window", wv);
  j2_obj_set_c(vm, vm->window_obj, "self", wv);
  j2_obj_set_c(vm, vm->window_obj, "globalThis", wv);
  for (i = 0u; i < sizeof(k_std) / sizeof(k_std[0]); ++i) {
    size_t l = j2_cstr_len(k_std[i]);
    if (j2_env_get(vm->global_env, k_std[i], l, &v))
      j2_obj_set(vm, vm->window_obj, k_std[i], l, v);
  }
}

struct j2_val j2_stdlib_call_nat(struct j2_vm *vm, uint16_t id, uint16_t aux,
                                 struct j2_val this_v,
                                 const struct j2_val *args, size_t argc) {
  (void)this_v;
  switch (id) {
  case J2N_PARSE_INT: {
    struct j2_str *s = argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "");
    int radix = (argc >= 2u) ? (int)j2_to_num(args[1]) : 10;
    size_t i = 0u;
    int64_t sign = 1, val = 0;
    int any = 0;
    if (radix == 0) radix = 10;
    while (i < s->len && (s->data[i] == ' ' || s->data[i] == '\t')) i++;
    if (i < s->len && s->data[i] == '-') { sign = -1; i++; }
    else if (i < s->len && s->data[i] == '+') i++;
    if (radix == 16 && i + 1u < s->len && s->data[i] == '0' &&
        (s->data[i + 1u] == 'x' || s->data[i + 1u] == 'X')) i += 2u;
    while (i < s->len) {
      char c = s->data[i++];
      int d = (c >= '0' && c <= '9') ? (c - '0')
            : (c >= 'a' && c <= 'z') ? (c - 'a' + 10)
            : (c >= 'A' && c <= 'Z') ? (c - 'A' + 10) : 99;
      if (d >= radix) break;
      val = val * radix + d;
      any = 1;
    }
    return any ? j2_v_num((double)(sign * val)) : j2_v_num(0.0 / 0.0);
  }
  case J2N_PARSE_FLOAT:
  case J2N_NUMBER: return argc ? j2_v_num(j2_to_num(args[0])) : j2_v_num(0.0);
  case J2N_IS_NAN: return j2_v_bool(argc ? j2_isnan(j2_to_num(args[0])) : 1);
  case J2N_IS_FINITE: {
    double d = argc ? j2_to_num(args[0]) : 0.0 / 0.0;
    return j2_v_bool(!j2_isnan(d) && !j2_isinf(d));
  }
  case J2N_STRING: return argc ? j2_v_str(j2_to_str(vm, args[0])) : j2_v_str(j2_str_c(vm, ""));
  case J2N_BOOLEAN: return j2_v_bool(argc ? j2_to_bool(args[0]) : 0);
  case J2N_ENCODE_URI: return j2_v_str(j2_encode_uri(vm, argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "")));
  case J2N_DECODE_URI: return j2_v_str(j2_decode_uri(vm, argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "")));
  case J2N_BTOA: return j2_v_str(j2_btoa(vm, argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "")));
  case J2N_ATOB: return j2_v_str(j2_atob(vm, argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "")));
  case J2N_JSON_PARSE: {
    struct j2_str *s = argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "");
    return j2_json_parse(vm, s->data, s->len);
  }
  case J2N_JSON_STRINGIFY: {
    char ind[12];
    size_t ilen = 0u;
    if (argc >= 3u) {
      if (args[2].kind == J2_NUM) {
        int n = (int)j2_to_num(args[2]);
        if (n > 10) n = 10;
        while (n > 0 && ilen < 10u) { ind[ilen++] = ' '; n--; }
      } else if (args[2].kind == J2_STR) {
        struct j2_str *sp = (struct j2_str *)args[2].u.ptr;
        ilen = sp->len < 10u ? sp->len : 10u;
        if (ilen > 0u) memcpy(ind, sp->data, ilen);
      }
    }
    ind[ilen] = '\0';
    return j2_v_str(js_stringify_ex(vm, argc ? args[0] : j2_v_undef(), 0, ind, ilen));
  }
  case J2N_DATE_NOW: return j2_v_num((double)vm->now_ms);
  case J2N_DATE_CTOR: {
    struct j2_obj *d = j2_obj_new(vm, NULL);
    d->is_date = 1u;
    d->date_ms = argc ? j2_to_num(args[0]) : (double)vm->now_ms;
    return j2_v_obj(d);
  }
  case J2N_MATH_FN: {
    double a = argc ? j2_to_num(args[0]) : 0.0;
    double b = argc >= 2u ? j2_to_num(args[1]) : 0.0;
    switch (aux) {
    case 0: return j2_v_num(j2_abs(a));
    case 1: return j2_v_num(j2_floor(a));
    case 2: return j2_v_num(j2_ceil(a));
    case 3: return j2_v_num(j2_round(a));
    case 4: return j2_v_num(a < 0 ? j2_ceil(a) : j2_floor(a));
    case 5: return j2_v_num(j2_sqrt(a));
    case 6: return j2_v_num(j2_sin(a));
    case 7: return j2_v_num(j2_cos(a));
    case 8: return j2_v_num(j2_pow(a, b));
    case 9: {
      double m = argc ? j2_to_num(args[0]) : (1.0 / 0.0);
      size_t i;
      for (i = 1u; i < argc; ++i) { double v = j2_to_num(args[i]); if (v < m) m = v; }
      return j2_v_num(m);
    }
    case 10: {
      double m = argc ? j2_to_num(args[0]) : (-1.0 / 0.0);
      size_t i;
      for (i = 1u; i < argc; ++i) { double v = j2_to_num(args[i]); if (v > m) m = v; }
      return j2_v_num(m);
    }
    case 11: return j2_v_num(j2_rand(vm));
    case 12: return j2_v_num(j2_exp(a));
    case 13: return j2_v_num(j2_log(a));
    case 14: return j2_v_num(a > 0 ? 1.0 : (a < 0 ? -1.0 : 0.0));
    default: return j2_v_num(0.0 / 0.0);
    }
  }
  case J2N_OBJ_KEYS:
  case J2N_OBJ_VALUES:
  case J2N_OBJ_ENTRIES: {
    struct j2_arr *res = j2_arr_new(vm, 8u);
    if (argc && args[0].kind == J2_OBJ) {
      struct j2_obj *o = (struct j2_obj *)args[0].u.ptr;
      size_t i;
      for (i = 0u; i < o->cap; ++i) {
        if (!o->props[i].used || !o->props[i].key) continue;
        if (id == J2N_OBJ_KEYS) j2_arr_push(vm, res, j2_v_str(o->props[i].key));
        else if (id == J2N_OBJ_VALUES) j2_arr_push(vm, res, o->props[i].val);
        else {
          struct j2_arr *p = j2_arr_new(vm, 2u);
          j2_arr_push(vm, p, j2_v_str(o->props[i].key));
          j2_arr_push(vm, p, o->props[i].val);
          j2_arr_push(vm, res, j2_v_arr(p));
        }
      }
    }
    return j2_v_arr(res);
  }
  case J2N_OBJ_ASSIGN: {
    struct j2_obj *dst = (argc && args[0].kind == J2_OBJ)
                             ? (struct j2_obj *)args[0].u.ptr
                             : j2_obj_new(vm, NULL);
    size_t k, i;
    for (k = 1u; k < argc; ++k) {
      if (args[k].kind != J2_OBJ) continue;
      {
        struct j2_obj *src = (struct j2_obj *)args[k].u.ptr;
        for (i = 0u; i < src->cap; ++i) {
          if (src->props[i].used && src->props[i].key)
            j2_obj_set(vm, dst, src->props[i].key->data, src->props[i].key->len,
                       src->props[i].val);
        }
      }
    }
    return j2_v_obj(dst);
  }
  case J2N_OBJ_CREATE: {
    struct j2_obj *p = (argc && args[0].kind == J2_OBJ)
                           ? (struct j2_obj *)args[0].u.ptr
                           : NULL;
    return j2_v_obj(j2_obj_new(vm, p));
  }
  case J2N_OBJ_FREEZE:
    if (argc && args[0].kind == J2_OBJ) ((struct j2_obj *)args[0].u.ptr)->frozen = 1u;
    return argc ? args[0] : j2_v_undef();
  case J2N_OBJ_HAS_OWN:
    if (argc >= 2u && args[0].kind == J2_OBJ) {
      struct j2_str *k = j2_to_str(vm, args[1]);
      return j2_v_bool(j2_obj_get_raw((struct j2_obj *)args[0].u.ptr, k->data, k->len, NULL, NULL));
    }
    return j2_v_bool(0);
  case J2N_ARR_IS_ARRAY: return j2_v_bool(argc && args[0].kind == J2_ARR);
  case J2N_ARR_FROM: {
    struct j2_arr *res = j2_arr_new(vm, 8u);
    int has_map = (argc >= 2u && (args[1].kind == J2_FN || args[1].kind == J2_NATFN));
    size_t i;
    if (argc && args[0].kind == J2_ARR) {
      struct j2_arr *src = (struct j2_arr *)args[0].u.ptr;
      for (i = 0u; i < src->len; ++i) j2_arr_push(vm, res, src->items[i]);
    } else if (argc && args[0].kind == J2_STR) {
      struct j2_str *s = (struct j2_str *)args[0].u.ptr;
      for (i = 0u; i < s->len; ++i) j2_arr_push(vm, res, j2_v_str(j2_str_new(vm, &s->data[i], 1u)));
    } else if (argc && args[0].kind == J2_TYPED) {
      struct j2_typed *t = (struct j2_typed *)args[0].u.ptr;
      for (i = 0u; t && t->bytes && i < t->len; ++i) {
        double v = t->elem_kind == 1 ? (double)t->bytes[i]
                 : t->elem_kind == 4 ? (double)((const int32_t *)t->bytes)[i]
                 : t->elem_kind == 5 ? (double)((const float *)t->bytes)[i]
                                     : ((const double *)t->bytes)[i];
        j2_arr_push(vm, res, j2_v_num(v));
      }
    }
    if (has_map) {
      for (i = 0u; i < res->len; ++i) {
        struct j2_val ma[2] = {res->items[i], j2_v_num((double)i)};
        res->items[i] = j2_call(vm, args[1], j2_v_undef(), ma, 2u);
      }
    }
    return j2_v_arr(res);
  }
  case J2N_STR_FROM_CHAR: {
    char c = (char)(argc ? (int)j2_to_num(args[0]) : 0);
    return j2_v_str(j2_str_new(vm, &c, 1u));
  }
  case J2N_ERROR_CTOR: {
    static const char *const names[5] = {
        "Error", "TypeError", "RangeError", "SyntaxError", "ReferenceError"};
    struct j2_obj *e = j2_obj_new(vm, NULL);
    e->is_error = 1u;
    j2_obj_set_c(vm, e, "name", j2_v_str(j2_str_c(vm, names[aux < 5 ? aux : 0])));
    j2_obj_set_c(vm, e, "message",
                 j2_v_str(argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "")));
    return j2_v_obj(e);
  }
  case J2N_MAP_CTOR: {
    struct j2_map *m = j2_map_new(vm, 0);
    struct j2_val v; v.kind = J2_MAP; v.u.ptr = &m->hdr; return v;
  }
  case J2N_SET_CTOR: {
    struct j2_map *m = j2_map_new(vm, 1);
    struct j2_val v; v.kind = J2_SET; v.u.ptr = &m->hdr; return v;
  }
  case J2N_REGEXP_CTOR: {
    struct j2_str *p = argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "");
    struct j2_str *f = argc >= 2u ? j2_to_str(vm, args[1]) : j2_str_c(vm, "");
    struct j2_regex *r = j2_regex_new(vm, p->data, p->len, f->data, f->len);
    struct j2_val v; v.kind = J2_REGEX; v.u.ptr = &r->hdr; return v;
  }
  case J2N_PROMISE_RESOLVE: {
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_val v;
    j2_promise_resolve(vm, p, argc ? args[0] : j2_v_undef());
    v.kind = J2_PROMISE; v.u.ptr = &p->hdr; return v;
  }
  case J2N_PROMISE_REJECT: {
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_val v;
    j2_promise_reject(vm, p, argc ? args[0] : j2_v_undef());
    v.kind = J2_PROMISE; v.u.ptr = &p->hdr; return v;
  }
  case J2N_PROMISE_ALL: {
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_arr *out = j2_arr_new(vm, 8u);
    struct j2_val v;
    if (argc && args[0].kind == J2_ARR) {
      struct j2_arr *src = (struct j2_arr *)args[0].u.ptr;
      size_t i;
      for (i = 0u; i < src->len; ++i) {
        struct j2_val el = src->items[i];
        if (el.kind == J2_PROMISE) {
          struct j2_promise *sp = (struct j2_promise *)el.u.ptr;
          if (sp->state == 2) { j2_promise_reject(vm, p, sp->value); break; }
          j2_arr_push(vm, out, sp->value);
        } else {
          j2_arr_push(vm, out, el);
        }
      }
    }
    if (p->state == 0) j2_promise_resolve(vm, p, j2_v_arr(out));
    v.kind = J2_PROMISE; v.u.ptr = &p->hdr; return v;
  }
  case J2N_PROMISE_CTOR: {
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_val pv;
    pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr;
    if (argc && (args[0].kind == J2_FN || args[0].kind == J2_NATFN)) {
      struct j2_val cbs[2];
      cbs[0] = j2_v_nat(J2N_PROMISE_RESOLVE_CB, 0u, (size_t)p);
      cbs[1] = j2_v_nat(J2N_PROMISE_REJECT_CB, 0u, (size_t)p);
      (void)j2_call(vm, args[0], j2_v_undef(), cbs, 2u);
      if (vm->flow == 4) { vm->flow = 0; j2_promise_reject(vm, p, vm->thrown_val); }
    }
    return pv;
  }
  case J2N_TYPED_CTOR: {
    size_t n = 0u;
    struct j2_typed *t;
    struct j2_val v;
    int ek = (int)(aux ? aux : 1u);
    if (argc && args[0].kind == J2_NUM) n = (size_t)j2_to_num(args[0]);
    else if (argc && args[0].kind == J2_ARR) n = ((struct j2_arr *)args[0].u.ptr)->len;
    else if (argc && args[0].kind == J2_OBJ && ((struct j2_obj *)args[0].u.ptr)->backing) {
      struct j2_typed *b = ((struct j2_obj *)args[0].u.ptr)->backing;
      size_t stride = ek == 5 ? 4u : (size_t)ek;
      n = b->len / stride;
    }
    t = j2_typed_new(vm, ek, n);
    if (argc && args[0].kind == J2_ARR && t && t->bytes) {
      struct j2_arr *a = (struct j2_arr *)args[0].u.ptr;
      size_t i;
      for (i = 0u; i < a->len && i < n; ++i) {
        double dv = j2_to_num(a->items[i]);
        if (ek == 1) t->bytes[i] = (uint8_t)dv;
        else if (ek == 4) ((int32_t *)t->bytes)[i] = (int32_t)dv;
        else if (ek == 5) ((float *)t->bytes)[i] = (float)dv;
        else ((double *)t->bytes)[i] = dv;
      }
    } else if (argc && args[0].kind == J2_OBJ && ((struct j2_obj *)args[0].u.ptr)->backing && t && t->bytes) {
      struct j2_typed *b = ((struct j2_obj *)args[0].u.ptr)->backing;
      size_t stride = ek == 5 ? 4u : (size_t)ek;
      if (b->bytes && n * stride <= b->len) memcpy(t->bytes, b->bytes, n * stride);
    }
    memset(&v, 0, sizeof(v));
    v.kind = J2_TYPED; v.u.ptr = &t->hdr; return v;
  }
  default: return j2_stdlib_call_extra_nat(vm, id, aux, args, argc);
  }
}

struct j2_val j2_stdlib_call_num(struct j2_vm *vm, double num,
                                 const char *m, size_t mlen,
                                 const struct j2_val *args, size_t argc) {
  if (j2_mem_eq_ci(m, mlen, "tostring")) {
    int radix = argc ? (int)j2_to_num(args[0]) : 10;
    char buf[80];
    if (radix == 10 || radix == 0) {
      return j2_v_str(j2_str_new(vm, buf, j2_fmt_num(num, buf, sizeof(buf))));
    }
    if (radix >= 2 && radix <= 36) {
      static const char dig[] = "0123456789abcdefghijklmnopqrstuvwxyz";
      int neg = (num < 0.0);
      uint64_t u = (uint64_t)(neg ? -num : num);
      char tmp[72];
      size_t n = 0u, p = 0u;
      if (num != num) return j2_v_str(j2_str_c(vm, "NaN"));
      if (u == 0u) tmp[n++] = '0';
      while (u > 0u && n < sizeof(tmp)) { tmp[n++] = dig[u % (uint64_t)radix]; u /= (uint64_t)radix; }
      if (neg && p < sizeof(buf)) buf[p++] = '-';
      while (n > 0u && p < sizeof(buf)) buf[p++] = tmp[--n];
      return j2_v_str(j2_str_new(vm, buf, p));
    }
    return j2_v_str(j2_str_new(vm, buf, j2_fmt_num(num, buf, sizeof(buf))));
  }
  if (j2_mem_eq_ci(m, mlen, "tofixed")) {
    int d = argc ? (int)j2_to_num(args[0]) : 0;
    char buf[80];
    double scale = 1.0, v;
    int64_t ip, fp;
    int i, neg;
    size_t p = 0u, n = 0u;
    char tmp[32];
    if (d < 0) d = 0;
    if (d > 12) d = 12;
    neg = (num < 0.0);
    v = neg ? -num : num;
    for (i = 0; i < d; ++i) scale *= 10.0;
    ip = (int64_t)v;
    fp = (int64_t)((v - (double)ip) * scale + 0.5);
    if ((double)fp >= scale) { fp = 0; ip++; }
    if (neg) buf[p++] = '-';
    if (ip == 0) tmp[n++] = '0';
    while (ip > 0 && n < sizeof(tmp)) { tmp[n++] = (char)('0' + (ip % 10)); ip /= 10; }
    while (n > 0 && p < sizeof(buf)) buf[p++] = tmp[--n];
    if (d > 0 && p < sizeof(buf)) {
      buf[p++] = '.';
      n = 0u;
      for (i = 0; i < d; ++i) { tmp[n++] = (char)('0' + (fp % 10)); fp /= 10; }
      while (n > 0 && p < sizeof(buf)) buf[p++] = tmp[--n];
    }
    return j2_v_str(j2_str_new(vm, buf, p));
  }
  return j2_v_undef();
}

/* Array/String/RegExp/Map/Promise/Object/TypedArray live in capy_js2_stdlib_extra.c. */
