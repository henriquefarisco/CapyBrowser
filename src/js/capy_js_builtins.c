#include "capy_js_internal.h"

/* ---- Freestanding math (zero libm / zero <math.h>) ----------------------- */

#define JS_PI 3.14159265358979323846
#define JS_TWO_PI 6.28318530717958647692
#define JS_HALF_PI 1.57079632679489661923
#define JS_LN2 0.69314718055994530942

int capy_js_isnan(double x) { return x != x; }

int capy_js_isinf(double x) {
  return !capy_js_isnan(x) &&
         (x > 1.7976931348623157e308 || x < -1.7976931348623157e308);
}

double capy_js_fabs(double x) { return x < 0.0 ? -x : x; }

double capy_js_floor(double x) {
  int64_t i;
  if (capy_js_isnan(x) || capy_js_isinf(x)) return x;
  if (x >= 4503599627370496.0 || x <= -4503599627370496.0) return x;
  i = (int64_t)x;
  if ((double)i > x) i--;
  return (double)i;
}

double capy_js_ceil(double x) {
  int64_t i;
  if (capy_js_isnan(x) || capy_js_isinf(x)) return x;
  if (x >= 4503599627370496.0 || x <= -4503599627370496.0) return x;
  i = (int64_t)x;
  if ((double)i < x) i++;
  return (double)i;
}

double capy_js_round(double x) {
  if (capy_js_isnan(x) || capy_js_isinf(x)) return x;
  return capy_js_floor(x + 0.5);
}

double capy_js_fmod(double x, double y) {
  double q;
  if (y == 0.0 || capy_js_isnan(x) || capy_js_isnan(y) || capy_js_isinf(x)) {
    return 0.0;
  }
  q = x / y;
  q = (q >= 0.0) ? capy_js_floor(q) : capy_js_ceil(q);
  return x - q * y;
}

double capy_js_sqrt(double x) {
  double g;
  int i;
  if (x < 0.0 || capy_js_isnan(x)) return 0.0 / 0.0;
  if (x == 0.0 || capy_js_isinf(x)) return x;
  g = x > 1.0 ? x * 0.5 : 1.0;
  for (i = 0; i < 48; i++) {
    double next = 0.5 * (g + x / g);
    if (next == g) break;
    g = next;
  }
  return g;
}

static double js_sin_reduced(double x) {
  double x2 = x * x;
  double term = x;
  double sum = x;
  int k;
  for (k = 1; k <= 9; k++) {
    term = -term * x2 / (double)((2 * k) * (2 * k + 1));
    sum += term;
  }
  return sum;
}

double capy_js_sin(double x) {
  double r;
  if (capy_js_isnan(x) || capy_js_isinf(x)) return 0.0 / 0.0;
  r = capy_js_fmod(x, JS_TWO_PI);
  if (r > JS_PI) r -= JS_TWO_PI;
  else if (r < -JS_PI) r += JS_TWO_PI;
  if (r > JS_HALF_PI) r = JS_PI - r;
  else if (r < -JS_HALF_PI) r = -JS_PI - r;
  return js_sin_reduced(r);
}

double capy_js_cos(double x) { return capy_js_sin(x + JS_HALF_PI); }

static double js_exp_pos(double x) {
  int k = 0, i;
  double r, term = 1.0, sum = 1.0, p = 1.0;
  if (x > 700.0) return 1e308 * 1e308;
  if (x < -700.0) return 0.0;
  k = (int)capy_js_floor(x / JS_LN2 + 0.5);
  r = x - (double)k * JS_LN2;
  for (i = 1; i <= 18; i++) {
    term = term * r / (double)i;
    sum += term;
  }
  if (k >= 0) {
    for (i = 0; i < k; i++) p *= 2.0;
  } else {
    for (i = 0; i < -k; i++) p *= 0.5;
  }
  return sum * p;
}

static double js_ln_pos(double x) {
  int k = 0, i;
  double y, y2, term, sum = 0.0;
  while (x >= 2.0) { x *= 0.5; k++; }
  while (x < 1.0) { x *= 2.0; k--; }
  y = (x - 1.0) / (x + 1.0);
  y2 = y * y;
  term = y;
  for (i = 1; i <= 19; i += 2) {
    sum += term / (double)i;
    term *= y2;
  }
  return 2.0 * sum + (double)k * JS_LN2;
}

double capy_js_pow(double base, double exp) {
  int64_t ie;
  if (exp == 0.0) return 1.0;
  if (capy_js_isnan(base) || capy_js_isnan(exp)) return 0.0 / 0.0;
  if (base == 1.0) return 1.0;
  if (exp >= -1024.0 && exp <= 1024.0 && capy_js_floor(exp) == exp) {
    double res = 1.0, b = base;
    uint64_t n;
    ie = (int64_t)exp;
    if (ie < 0) { b = 1.0 / b; n = (uint64_t)(-ie); }
    else n = (uint64_t)ie;
    while (n > 0) {
      if (n & 1ULL) res *= b;
      b *= b;
      n >>= 1;
    }
    return res;
  }
  if (base == 0.0) return exp > 0.0 ? 0.0 : (1.0 / 0.0);
  if (base < 0.0) return 0.0 / 0.0;
  return js_exp_pos(exp * js_ln_pos(base));
}

double capy_js_prng_next(uint32_t *state) {
  uint32_t x = *state;
  if (x == 0u) x = 0x6D2B79F5u;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  *state = x;
  return (double)(x & 0xFFFFFFu) / 16777216.0;
}

/* ---- Built-in global functions & Math/Array/String methods --------------- */

static int builtins_sandbox_fail(struct capy_js_vm *vm) {
  if (vm->report) vm->report->sandbox_violations++;
  return capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
}

static int builtins_rt_events_ok(const struct capy_js_vm *vm) {
  return vm && vm->rt && vm->policy &&
         ((vm->policy->capabilities & CAPY_JS_CAP_RUNTIME_EVENTS) != 0u);
}

int capy_js_bridge_call_native(struct capy_js_vm *vm,
                               enum capy_js_native_id nat,
                               const struct capy_js_val *args, size_t argc,
                               struct capy_js_val *out) {
  struct capy_js_val sv;
  const char *sb;
  size_t slen = 0;
  int rc;
  capy_js_val_undef(out);
  switch (nat) {
    case NAT_NOOP:
      return CAPY_JS_OK;
    case NAT_PARSE_INT: {
      int radix = 0, ok = 0;
      int64_t iv;
      if (argc < 1u) { out->kind = CAPY_JSV_FLOAT; out->u.f = 0.0 / 0.0; return CAPY_JS_OK; }
      if (argc >= 2u) radix = (int)capy_js_to_i64(vm, &args[1]);
      rc = capy_js_to_string(vm, &args[0], &sv);
      if (rc != CAPY_JS_OK) return rc;
      sb = capy_js_val_bytes(vm, &sv, &slen);
      iv = capy_js_parse_int_str(sb, slen, radix, &ok);
      if (!ok) { out->kind = CAPY_JSV_FLOAT; out->u.f = 0.0 / 0.0; }
      else { out->kind = CAPY_JSV_INT; out->u.i = iv; }
      return CAPY_JS_OK;
    }
    case NAT_PARSE_FLOAT: {
      int ok = 0;
      double dv;
      if (argc < 1u) { out->kind = CAPY_JSV_FLOAT; out->u.f = 0.0 / 0.0; return CAPY_JS_OK; }
      rc = capy_js_to_string(vm, &args[0], &sv);
      if (rc != CAPY_JS_OK) return rc;
      sb = capy_js_val_bytes(vm, &sv, &slen);
      dv = capy_js_parse_float_str(sb, slen, &ok);
      if (!ok) { out->kind = CAPY_JSV_FLOAT; out->u.f = 0.0 / 0.0; }
      else capy_js_val_num(out, dv);
      return CAPY_JS_OK;
    }
    case NAT_NUMBER:
      capy_js_val_num(out, argc >= 1u ? capy_js_to_double(vm, &args[0]) : 0.0);
      return CAPY_JS_OK;
    case NAT_STRING:
      if (argc < 1u) return capy_js_alloc_string(vm, "", 0u, out);
      return capy_js_to_string(vm, &args[0], out);
    case NAT_BOOLEAN:
      out->kind = CAPY_JSV_BOOL;
      out->u.i = (argc >= 1u && capy_js_to_bool(&args[0])) ? 1 : 0;
      return CAPY_JS_OK;
    case NAT_IS_NAN:
      out->kind = CAPY_JSV_BOOL;
      out->u.i = (argc < 1u || capy_js_isnan(capy_js_to_double(vm, &args[0]))) ? 1 : 0;
      return CAPY_JS_OK;
    case NAT_SET_TIMEOUT:
    case NAT_SET_INTERVAL: {
      uint64_t ms = 0;
      uint32_t id = 0;
      if (!builtins_rt_events_ok(vm)) return builtins_sandbox_fail(vm);
      if (argc < 1u || args[0].kind != CAPY_JSV_FUNC) {
        return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
      }
      if (argc >= 2u) {
        int64_t d = capy_js_to_i64(vm, &args[1]);
        ms = d > 0 ? (uint64_t)d : 0u;
      }
      if (!capy_js_rt_add_timer(vm->rt, args[0].u.idx, ms,
                                nat == NAT_SET_INTERVAL, &id)) {
        return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
      }
      out->kind = CAPY_JSV_INT;
      out->u.i = (int64_t)id;
      return CAPY_JS_OK;
    }
    case NAT_CLEAR_TIMEOUT:
    case NAT_CLEAR_INTERVAL:
      if (!builtins_rt_events_ok(vm)) return builtins_sandbox_fail(vm);
      if (argc >= 1u) {
        capy_js_rt_clear_timer(vm->rt, (uint32_t)capy_js_to_i64(vm, &args[0]));
      }
      return CAPY_JS_OK;
    case NAT_REQ_ANIM_FRAME: {
      uint32_t id = 0;
      if (!builtins_rt_events_ok(vm)) return builtins_sandbox_fail(vm);
      if (argc < 1u || args[0].kind != CAPY_JSV_FUNC) {
        return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
      }
      if (!capy_js_rt_add_raf(vm->rt, args[0].u.idx, &id)) {
        return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
      }
      out->kind = CAPY_JSV_INT;
      out->u.i = (int64_t)id;
      return CAPY_JS_OK;
    }
    case NAT_CANCEL_ANIM_FRAME:
      if (!builtins_rt_events_ok(vm)) return builtins_sandbox_fail(vm);
      if (argc >= 1u) {
        capy_js_rt_cancel_raf(vm->rt, (uint32_t)capy_js_to_i64(vm, &args[0]));
      }
      return CAPY_JS_OK;
    case NAT_ADD_EVENT_LISTENER:
    case NAT_REMOVE_EVENT_LISTENER:
      if (!builtins_rt_events_ok(vm)) return builtins_sandbox_fail(vm);
      if (argc < 2u || args[1].kind != CAPY_JSV_FUNC) {
        return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
      }
      rc = capy_js_to_string(vm, &args[0], &sv);
      if (rc != CAPY_JS_OK) return rc;
      sb = capy_js_val_bytes(vm, &sv, &slen);
      if (nat == NAT_ADD_EVENT_LISTENER) {
        if (!capy_js_rt_add_listener(vm->rt, sb, slen, CAPY_DOM_NONE,
                                     args[1].u.idx)) {
          return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
        }
      } else {
        capy_js_rt_remove_listener(vm->rt, sb, slen, CAPY_DOM_NONE,
                                   args[1].u.idx);
      }
      return CAPY_JS_OK;
  }
  return builtins_sandbox_fail(vm);
}

int capy_js_builtins_call_math(struct capy_js_vm *vm, const char *m,
                               size_t mlen, const struct capy_js_val *args,
                               size_t argc, struct capy_js_val *out) {
  double a0 = argc >= 1u ? capy_js_to_double(vm, &args[0]) : 0.0;
  double a1 = argc >= 2u ? capy_js_to_double(vm, &args[1]) : 0.0;
  if (capy_js_mem_eq(m, mlen, "floor", 5u)) { capy_js_val_num(out, capy_js_floor(a0)); return CAPY_JS_OK; }
  if (capy_js_mem_eq(m, mlen, "ceil", 4u)) { capy_js_val_num(out, capy_js_ceil(a0)); return CAPY_JS_OK; }
  if (capy_js_mem_eq(m, mlen, "round", 5u)) { capy_js_val_num(out, capy_js_round(a0)); return CAPY_JS_OK; }
  if (capy_js_mem_eq(m, mlen, "trunc", 5u)) {
    capy_js_val_num(out, a0 >= 0.0 ? capy_js_floor(a0) : capy_js_ceil(a0));
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(m, mlen, "abs", 3u)) { capy_js_val_num(out, capy_js_fabs(a0)); return CAPY_JS_OK; }
  if (capy_js_mem_eq(m, mlen, "sin", 3u)) { capy_js_val_num(out, capy_js_sin(a0)); return CAPY_JS_OK; }
  if (capy_js_mem_eq(m, mlen, "cos", 3u)) { capy_js_val_num(out, capy_js_cos(a0)); return CAPY_JS_OK; }
  if (capy_js_mem_eq(m, mlen, "sqrt", 4u)) { capy_js_val_num(out, capy_js_sqrt(a0)); return CAPY_JS_OK; }
  if (capy_js_mem_eq(m, mlen, "pow", 3u)) { capy_js_val_num(out, capy_js_pow(a0, a1)); return CAPY_JS_OK; }
  if (capy_js_mem_eq(m, mlen, "sign", 4u)) {
    capy_js_val_num(out, a0 > 0.0 ? 1.0 : (a0 < 0.0 ? -1.0 : 0.0));
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(m, mlen, "random", 6u)) {
    uint32_t *st = vm->rt ? &vm->rt->prng_seed : &vm->prng_state;
    capy_js_val_num(out, capy_js_prng_next(st));
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(m, mlen, "min", 3u) || capy_js_mem_eq(m, mlen, "max", 3u)) {
    int is_min = capy_js_mem_eq(m, mlen, "min", 3u);
    double best;
    size_t i;
    if (argc == 0) {
      out->kind = CAPY_JSV_FLOAT;
      out->u.f = is_min ? (1.0 / 0.0) : (-1.0 / 0.0);
      return CAPY_JS_OK;
    }
    best = capy_js_to_double(vm, &args[0]);
    for (i = 1u; i < argc; i++) {
      double v = capy_js_to_double(vm, &args[i]);
      if (is_min ? (v < best) : (v > best)) best = v;
    }
    capy_js_val_num(out, best);
    return CAPY_JS_OK;
  }
  return builtins_sandbox_fail(vm);
}

int capy_js_builtins_call_array(struct capy_js_vm *vm, size_t aid,
                                const char *m, size_t mlen,
                                const struct capy_js_val *args, size_t argc,
                                struct capy_js_val *out) {
  struct capy_js_array_hdr *hdr;
  struct capy_js_val *elems;
  size_t i;
  if (aid >= vm->array_cap || !vm->arrays[aid].in_use) {
    return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
  }
  hdr = &vm->arrays[aid];
  elems = &vm->array_elems[aid * vm->array_elem_cap];
  if (capy_js_mem_eq(m, mlen, "push", 4u)) {
    for (i = 0; i < argc; i++) {
      if (capy_js_array_push(vm, aid, &args[i]) != CAPY_JS_OK) return vm->error;
    }
    out->kind = CAPY_JSV_INT;
    out->u.i = (int64_t)hdr->len;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(m, mlen, "pop", 3u)) {
    if (hdr->len == 0) { capy_js_val_undef(out); return CAPY_JS_OK; }
    *out = elems[--hdr->len];
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(m, mlen, "shift", 5u)) {
    if (hdr->len == 0) { capy_js_val_undef(out); return CAPY_JS_OK; }
    *out = elems[0];
    for (i = 1u; i < hdr->len; i++) elems[i - 1u] = elems[i];
    hdr->len--;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(m, mlen, "unshift", 7u)) {
    if (hdr->len + argc > vm->array_elem_cap) {
      return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    }
    for (i = hdr->len; i > 0; i--) elems[i - 1u + argc] = elems[i - 1u];
    for (i = 0; i < argc; i++) elems[i] = args[i];
    hdr->len += argc;
    out->kind = CAPY_JSV_INT;
    out->u.i = (int64_t)hdr->len;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(m, mlen, "splice", 6u)) {
    int64_t start = argc >= 1u ? capy_js_to_i64(vm, &args[0]) : 0;
    int64_t del;
    size_t st, dc, ins = argc > 2u ? (argc - 2u) : 0u;
    struct capy_js_val removed;
    if (capy_js_array_new(vm, &removed) != CAPY_JS_OK) return vm->error;
    if (start < 0) start += (int64_t)hdr->len;
    if (start < 0) start = 0;
    if ((size_t)start > hdr->len) start = (int64_t)hdr->len;
    st = (size_t)start;
    del = argc >= 2u ? capy_js_to_i64(vm, &args[1]) : (int64_t)(hdr->len - st);
    if (del < 0) del = 0;
    dc = (size_t)del;
    if (dc > hdr->len - st) dc = hdr->len - st;
    for (i = 0; i < dc; i++) {
      if (capy_js_array_push(vm, removed.u.idx, &elems[st + i]) != CAPY_JS_OK) {
        return vm->error;
      }
    }
    if (hdr->len - dc + ins > vm->array_elem_cap) {
      return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    }
    if (ins < dc) {
      size_t diff = dc - ins;
      for (i = st + dc; i < hdr->len; i++) elems[i - diff] = elems[i];
    } else if (ins > dc) {
      size_t diff = ins - dc;
      for (i = hdr->len; i > st + dc; i--) elems[i - 1u + diff] = elems[i - 1u];
    }
    for (i = 0; i < ins; i++) elems[st + i] = args[2u + i];
    hdr->len = hdr->len - dc + ins;
    *out = removed;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(m, mlen, "slice", 5u)) {
    int64_t a = argc >= 1u ? capy_js_to_i64(vm, &args[0]) : 0;
    int64_t b = argc >= 2u ? capy_js_to_i64(vm, &args[1]) : (int64_t)hdr->len;
    struct capy_js_val res;
    if (a < 0) a += (int64_t)hdr->len;
    if (b < 0) b += (int64_t)hdr->len;
    if (a < 0) a = 0;
    if (b > (int64_t)hdr->len) b = (int64_t)hdr->len;
    if (capy_js_array_new(vm, &res) != CAPY_JS_OK) return vm->error;
    for (i = (size_t)a; (int64_t)i < b; i++) {
      if (capy_js_array_push(vm, res.u.idx, &elems[i]) != CAPY_JS_OK) return vm->error;
    }
    *out = res;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(m, mlen, "indexOf", 7u) ||
      capy_js_mem_eq(m, mlen, "includes", 8u)) {
    int want_bool = capy_js_mem_eq(m, mlen, "includes", 8u);
    int64_t found = -1;
    if (argc >= 1u) {
      for (i = 0; i < hdr->len; i++) {
        if (capy_js_val_strict_eq(vm, &elems[i], &args[0])) {
          found = (int64_t)i;
          break;
        }
      }
    }
    out->kind = want_bool ? CAPY_JSV_BOOL : CAPY_JSV_INT;
    out->u.i = want_bool ? (found >= 0 ? 1 : 0) : found;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(m, mlen, "join", 4u)) {
    struct capy_js_val sep, acc, item;
    if (argc >= 1u) {
      if (capy_js_to_string(vm, &args[0], &sep) != CAPY_JS_OK) return vm->error;
    } else {
      if (capy_js_alloc_string(vm, ",", 1u, &sep) != CAPY_JS_OK) return vm->error;
    }
    if (capy_js_alloc_string(vm, "", 0u, &acc) != CAPY_JS_OK) return vm->error;
    for (i = 0; i < hdr->len; i++) {
      if (i > 0 && capy_js_concat_strings(vm, &acc, &sep, &acc) != CAPY_JS_OK) {
        return vm->error;
      }
      if (capy_js_to_string(vm, &elems[i], &item) != CAPY_JS_OK) return vm->error;
      if (capy_js_concat_strings(vm, &acc, &item, &acc) != CAPY_JS_OK) return vm->error;
    }
    *out = acc;
    return CAPY_JS_OK;
  }
  return builtins_sandbox_fail(vm);
}

int capy_js_builtins_call_string(struct capy_js_vm *vm,
                                 const struct capy_js_val *obj, const char *m,
                                 size_t mlen, const struct capy_js_val *args,
                                 size_t argc, struct capy_js_val *out) {
  size_t slen = 0;
  const char *s = capy_js_val_bytes(vm, obj, &slen);
  if (capy_js_mem_eq(m, mlen, "charAt", 6u)) {
    int64_t idx = argc >= 1u ? capy_js_to_i64(vm, &args[0]) : 0;
    if (idx < 0 || (size_t)idx >= slen) return capy_js_alloc_string(vm, "", 0u, out);
    return capy_js_alloc_string(vm, s + (size_t)idx, 1u, out);
  }
  if (capy_js_mem_eq(m, mlen, "indexOf", 7u) ||
      capy_js_mem_eq(m, mlen, "includes", 8u)) {
    int want_bool = capy_js_mem_eq(m, mlen, "includes", 8u);
    struct capy_js_val sv;
    const char *sub;
    size_t subl = 0, i;
    int64_t found = -1;
    if (argc >= 1u) {
      if (capy_js_to_string(vm, &args[0], &sv) != CAPY_JS_OK) return vm->error;
      sub = capy_js_val_bytes(vm, &sv, &subl);
      if (subl == 0) found = 0;
      else if (subl <= slen) {
        for (i = 0; i <= slen - subl; i++) {
          if (capy_js_mem_eq(s + i, subl, sub, subl)) { found = (int64_t)i; break; }
        }
      }
    }
    out->kind = want_bool ? CAPY_JSV_BOOL : CAPY_JSV_INT;
    out->u.i = want_bool ? (found >= 0 ? 1 : 0) : found;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(m, mlen, "slice", 5u) ||
      capy_js_mem_eq(m, mlen, "substring", 9u)) {
    int64_t a = argc >= 1u ? capy_js_to_i64(vm, &args[0]) : 0;
    int64_t b = argc >= 2u ? capy_js_to_i64(vm, &args[1]) : (int64_t)slen;
    if (capy_js_mem_eq(m, mlen, "slice", 5u)) {
      if (a < 0) a += (int64_t)slen;
      if (b < 0) b += (int64_t)slen;
    }
    if (a < 0) a = 0;
    if (b < 0) b = 0;
    if (a > (int64_t)slen) a = (int64_t)slen;
    if (b > (int64_t)slen) b = (int64_t)slen;
    if (b <= a) return capy_js_alloc_string(vm, "", 0u, out);
    return capy_js_alloc_string(vm, s + (size_t)a, (size_t)(b - a), out);
  }
  if (capy_js_mem_eq(m, mlen, "toLowerCase", 11u) ||
      capy_js_mem_eq(m, mlen, "toUpperCase", 11u)) {
    int up = capy_js_mem_eq(m, mlen, "toUpperCase", 11u);
    char tmp[256];
    size_t i, take = slen < sizeof(tmp) ? slen : sizeof(tmp);
    for (i = 0; i < take; i++) {
      char c = s[i];
      if (up && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
      else if (!up && c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
      tmp[i] = c;
    }
    return capy_js_alloc_string(vm, tmp, take, out);
  }
  if (capy_js_mem_eq(m, mlen, "trim", 4u)) {
    size_t a = 0, b = slen;
    while (a < b && (unsigned char)s[a] <= 0x20u) a++;
    while (b > a && (unsigned char)s[b - 1u] <= 0x20u) b--;
    return capy_js_alloc_string(vm, s + a, b - a, out);
  }
  return builtins_sandbox_fail(vm);
}
