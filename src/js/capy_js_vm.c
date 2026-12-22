#include "capy_js_internal.h"

/* ---- Value constructors & conversions ------------------------------------ */

void capy_js_val_undef(struct capy_js_val *v) {
  v->kind = CAPY_JSV_UNDEFINED;
  v->u.i = 0;
}

void capy_js_val_num(struct capy_js_val *v, double d) {
  if (!capy_js_isnan(d) && !capy_js_isinf(d) &&
      d >= -9007199254740992.0 && d <= 9007199254740992.0) {
    int64_t iv = (int64_t)d;
    if ((double)iv == d) {
      v->kind = CAPY_JSV_INT;
      v->u.i = iv;
      return;
    }
  }
  v->kind = CAPY_JSV_FLOAT;
  v->u.f = d;
}

int capy_js_val_is_num(const struct capy_js_val *v) {
  return v && (v->kind == CAPY_JSV_INT || v->kind == CAPY_JSV_FLOAT);
}

static int vm_is_space(unsigned char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' ||
         c == '\v';
}

double capy_js_parse_float_str(const char *s, size_t len, int *ok_out) {
  size_t i = 0;
  int neg = 0, digits = 0;
  double val = 0.0;
  if (ok_out) *ok_out = 0;
  if (!s) return 0.0 / 0.0;
  while (i < len && vm_is_space((unsigned char)s[i])) i++;
  if (i < len && (s[i] == '+' || s[i] == '-')) {
    neg = (s[i] == '-');
    i++;
  }
  while (i < len && s[i] >= '0' && s[i] <= '9') {
    val = val * 10.0 + (double)(s[i] - '0');
    digits = 1;
    i++;
  }
  if (i < len && s[i] == '.') {
    double place = 0.1;
    i++;
    while (i < len && s[i] >= '0' && s[i] <= '9') {
      val += (double)(s[i] - '0') * place;
      place *= 0.1;
      digits = 1;
      i++;
    }
  }
  if (digits && i < len && (s[i] == 'e' || s[i] == 'E')) {
    size_t ep = i + 1u;
    int eneg = 0, exp = 0, edig = 0;
    if (ep < len && (s[ep] == '+' || s[ep] == '-')) {
      eneg = (s[ep] == '-');
      ep++;
    }
    while (ep < len && s[ep] >= '0' && s[ep] <= '9') {
      if (exp < 308) exp = exp * 10 + (s[ep] - '0');
      edig = 1;
      ep++;
    }
    if (edig) {
      double scale = capy_js_pow(10.0, eneg ? (double)(-exp) : (double)exp);
      val *= scale;
    }
  }
  if (!digits) return 0.0 / 0.0;
  if (ok_out) *ok_out = 1;
  return neg ? -val : val;
}

int64_t capy_js_parse_int_str(const char *s, size_t len, int radix,
                              int *ok_out) {
  size_t i = 0;
  int neg = 0, digits = 0;
  uint64_t val = 0;
  if (ok_out) *ok_out = 0;
  if (!s) return 0;
  while (i < len && vm_is_space((unsigned char)s[i])) i++;
  if (i < len && (s[i] == '+' || s[i] == '-')) {
    neg = (s[i] == '-');
    i++;
  }
  if (radix == 0) {
    if (i + 1u < len && s[i] == '0' && (s[i + 1u] == 'x' || s[i + 1u] == 'X')) {
      radix = 16;
      i += 2u;
    } else {
      radix = 10;
    }
  } else if (radix == 16 && i + 1u < len && s[i] == '0' &&
             (s[i + 1u] == 'x' || s[i + 1u] == 'X')) {
    i += 2u;
  }
  if (radix < 2 || radix > 36) return 0;
  while (i < len) {
    unsigned char c = (unsigned char)s[i];
    int d = -1;
    if (c >= '0' && c <= '9') d = (int)(c - '0');
    else if (c >= 'a' && c <= 'z') d = (int)(c - 'a' + 10);
    else if (c >= 'A' && c <= 'Z') d = (int)(c - 'A' + 10);
    if (d < 0 || d >= radix) break;
    digits = 1;
    if (val < (9223372036854775807ULL - (uint64_t)d) / (uint64_t)radix) {
      val = val * (uint64_t)radix + (uint64_t)d;
    }
    i++;
  }
  if (!digits) return 0;
  if (ok_out) *ok_out = 1;
  return neg ? -(int64_t)val : (int64_t)val;
}

double capy_js_to_double(const struct capy_js_vm *vm,
                         const struct capy_js_val *v) {
  if (!v) return 0.0;
  switch (v->kind) {
    case CAPY_JSV_INT: return (double)v->u.i;
    case CAPY_JSV_FLOAT: return v->u.f;
    case CAPY_JSV_BOOL: return v->u.i ? 1.0 : 0.0;
    case CAPY_JSV_NULL: return 0.0;
    case CAPY_JSV_UNDEFINED: return 0.0 / 0.0;
    case CAPY_JSV_STRING: {
      size_t slen = 0;
      const char *sb = capy_js_val_bytes(vm, v, &slen);
      int ok = 0;
      size_t i = 0;
      while (i < slen && vm_is_space((unsigned char)sb[i])) i++;
      if (i == slen) return 0.0;
      return capy_js_parse_float_str(sb, slen, &ok);
    }
    default: return 0.0 / 0.0;
  }
}

int64_t capy_js_to_i64(const struct capy_js_vm *vm,
                       const struct capy_js_val *v) {
  double d;
  if (!v) return 0;
  if (v->kind == CAPY_JSV_INT || v->kind == CAPY_JSV_BOOL) return v->u.i;
  d = capy_js_to_double(vm, v);
  if (capy_js_isnan(d) || capy_js_isinf(d)) return 0;
  if (d >= 9223372036854775807.0) return 9223372036854775807LL;
  if (d <= -9223372036854775808.0) return (-9223372036854775807LL - 1LL);
  return (int64_t)d;
}

int capy_js_to_bool(const struct capy_js_val *v) {
  if (!v) return 0;
  switch (v->kind) {
    case CAPY_JSV_UNDEFINED:
    case CAPY_JSV_NULL: return 0;
    case CAPY_JSV_BOOL:
    case CAPY_JSV_INT: return v->u.i != 0;
    case CAPY_JSV_FLOAT: return !capy_js_isnan(v->u.f) && v->u.f != 0.0;
    case CAPY_JSV_STRING: return v->u.str.len != 0;
    default: return 1;
  }
}

/* ---- VM error, budget, string arena -------------------------------------- */

int capy_js_fail(struct capy_js_vm *vm, int err) {
  if (vm->error == CAPY_JS_OK) vm->error = err;
  return vm->error;
}

int capy_js_charge_step(struct capy_js_vm *vm) {
  uint32_t max_steps = vm->policy->budget.max_steps;
  if (max_steps == 0) max_steps = CAPY_JS_DEFAULT_MAX_STEPS;
  if (vm->error != CAPY_JS_OK) return vm->error;
  if (vm->report->steps_used >= max_steps) {
    return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_STEPS);
  }
  vm->report->steps_used++;
  return CAPY_JS_OK;
}

int capy_js_alloc_string(struct capy_js_vm *vm, const char *bytes, size_t len,
                         struct capy_js_val *out) {
  size_t i;
  if (len > vm->max_str_bytes ||
      vm->str_used > vm->max_str_bytes - len ||
      vm->str_used + len > vm->str_cap) {
    return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
  }
  out->kind = CAPY_JSV_STRING;
  out->u.str.off = vm->str_used;
  out->u.str.len = len;
  for (i = 0; i < len; i++) {
    vm->strings[vm->str_used + i] = bytes[i];
  }
  vm->str_used += len;
  if (vm->report) vm->report->string_bytes_used = vm->str_used;
  return CAPY_JS_OK;
}

const char *capy_js_val_bytes(const struct capy_js_vm *vm,
                              const struct capy_js_val *v, size_t *len_out) {
  if (!v || v->kind != CAPY_JSV_STRING || v->u.str.off > vm->str_used ||
      v->u.str.len > vm->str_used - v->u.str.off) {
    *len_out = 0;
    return "";
  }
  *len_out = v->u.str.len;
  return vm->strings + v->u.str.off;
}

static size_t format_i64(int64_t val, char *buf, size_t cap) {
  char rev[24];
  size_t r = 0, w = 0;
  uint64_t mag;
  int neg = 0;
  if (cap == 0) return 0;
  if (val < 0) {
    neg = 1;
    mag = (uint64_t)(-(val + 1)) + 1ULL;
  } else {
    mag = (uint64_t)val;
  }
  if (mag == 0) {
    rev[r++] = '0';
  } else {
    while (mag > 0 && r < sizeof(rev)) {
      rev[r++] = (char)('0' + (mag % 10ULL));
      mag /= 10ULL;
    }
  }
  if (neg && w < cap) buf[w++] = '-';
  while (r > 0 && w < cap) buf[w++] = rev[--r];
  return w;
}

static size_t format_double(double d, char *buf, size_t cap) {
  size_t w = 0;
  int neg = 0;
  double ad, frac;
  int64_t ipart;
  uint64_t fscaled;
  char fdig[8];
  int flen = 6;
  int i;
  if (cap == 0) return 0;
  if (capy_js_isnan(d)) {
    capy_js_copy_cstr(buf, cap, "NaN", 3u);
    return capy_js_cstr_len(buf);
  }
  if (capy_js_isinf(d)) {
    const char *s = d < 0.0 ? "-Infinity" : "Infinity";
    capy_js_copy_cstr(buf, cap, s, capy_js_cstr_len(s));
    return capy_js_cstr_len(buf);
  }
  if (d >= -9007199254740992.0 && d <= 9007199254740992.0) {
    int64_t iv = (int64_t)d;
    if ((double)iv == d) return format_i64(iv, buf, cap);
  }
  if (d < 0.0) {
    neg = 1;
    ad = -d;
  } else {
    ad = d;
  }
  if (ad > 1e15) ad = 1e15;
  ipart = (int64_t)capy_js_floor(ad);
  frac = ad - (double)ipart;
  fscaled = (uint64_t)(frac * 1000000.0 + 0.5);
  if (fscaled >= 1000000ULL) {
    ipart++;
    fscaled = 0ULL;
  }
  if (neg && w < cap) buf[w++] = '-';
  w += format_i64(ipart, buf + w, cap - w);
  if (fscaled > 0ULL && w + 1u < cap) {
    for (i = 5; i >= 0; i--) {
      fdig[i] = (char)('0' + (fscaled % 10ULL));
      fscaled /= 10ULL;
    }
    while (flen > 0 && fdig[flen - 1] == '0') flen--;
    if (flen > 0) {
      buf[w++] = '.';
      for (i = 0; i < flen && w < cap; i++) buf[w++] = fdig[i];
    }
  }
  return w;
}

int capy_js_to_string(struct capy_js_vm *vm, const struct capy_js_val *v,
                      struct capy_js_val *out) {
  char num[48];
  size_t n;
  switch (v->kind) {
    case CAPY_JSV_STRING:
      *out = *v;
      return CAPY_JS_OK;
    case CAPY_JSV_INT:
      n = format_i64(v->u.i, num, sizeof(num));
      return capy_js_alloc_string(vm, num, n, out);
    case CAPY_JSV_FLOAT:
      n = format_double(v->u.f, num, sizeof(num));
      return capy_js_alloc_string(vm, num, n, out);
    case CAPY_JSV_BOOL:
      return v->u.i ? capy_js_alloc_string(vm, "true", 4u, out)
                    : capy_js_alloc_string(vm, "false", 5u, out);
    case CAPY_JSV_NULL:
      return capy_js_alloc_string(vm, "null", 4u, out);
    case CAPY_JSV_UNDEFINED:
      return capy_js_alloc_string(vm, "undefined", 9u, out);
    case CAPY_JSV_DOCUMENT:
      return capy_js_alloc_string(vm, "[object Document]", 17u, out);
    case CAPY_JSV_CONSOLE:
      return capy_js_alloc_string(vm, "[object Console]", 16u, out);
    case CAPY_JSV_ELEMENT:
      return capy_js_alloc_string(vm, "[object Element]", 16u, out);
    case CAPY_JSV_WINDOW:
      return capy_js_alloc_string(vm, "[object Window]", 15u, out);
    case CAPY_JSV_LOCATION:
      if (vm->rt) {
        return capy_js_alloc_string(vm, vm->rt->page_url,
                                    capy_js_cstr_len(vm->rt->page_url), out);
      }
      return capy_js_alloc_string(vm, "", 0u, out);
    case CAPY_JSV_CANVAS_CTX:
      return capy_js_alloc_string(vm, "[object CanvasRenderingContext2D]", 33u,
                                  out);
    case CAPY_JSV_ARRAY:
      return capy_js_alloc_string(vm, "[object Array]", 14u, out);
    case CAPY_JSV_OBJECT:
      return capy_js_alloc_string(vm, "[object Object]", 15u, out);
    case CAPY_JSV_FUNC:
    case CAPY_JSV_NATIVE_FN:
      return capy_js_alloc_string(vm, "[Function]", 10u, out);
    case CAPY_JSV_MATH:
      return capy_js_alloc_string(vm, "[object Math]", 13u, out);
    case CAPY_JSV_DATE:
      return capy_js_alloc_string(vm, "[object Date]", 13u, out);
    case CAPY_JSV_PERFORMANCE:
      return capy_js_alloc_string(vm, "[object Performance]", 20u, out);
  }
  return capy_js_alloc_string(vm, "", 0u, out);
}

int capy_js_concat_strings(struct capy_js_vm *vm, const struct capy_js_val *a,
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
      vm->str_used + la + lb > vm->str_cap) {
    return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
  }
  out->kind = CAPY_JSV_STRING;
  out->u.str.off = vm->str_used;
  out->u.str.len = la + lb;
  for (i = 0; i < la; i++) vm->strings[vm->str_used++] = pa[i];
  for (i = 0; i < lb; i++) vm->strings[vm->str_used++] = pb[i];
  if (vm->report) vm->report->string_bytes_used = vm->str_used;
  return CAPY_JS_OK;
}

int capy_js_apply_num_op(struct capy_js_vm *vm, enum capy_js_tok_kind op,
                         const struct capy_js_val *a,
                         const struct capy_js_val *b,
                         struct capy_js_val *out) {
  double da, db;
  if (a->kind == CAPY_JSV_INT && b->kind == CAPY_JSV_INT) {
    int64_t ai = a->u.i, bi = b->u.i;
    if (op == TOK_PLUS || op == TOK_PLUS_ASSIGN) {
      out->kind = CAPY_JSV_INT;
      out->u.i = (int64_t)((uint64_t)ai + (uint64_t)bi);
      return CAPY_JS_OK;
    }
    if (op == TOK_MINUS || op == TOK_MINUS_ASSIGN) {
      out->kind = CAPY_JSV_INT;
      out->u.i = (int64_t)((uint64_t)ai - (uint64_t)bi);
      return CAPY_JS_OK;
    }
    if (op == TOK_STAR || op == TOK_STAR_ASSIGN) {
      out->kind = CAPY_JSV_INT;
      out->u.i = (int64_t)((uint64_t)ai * (uint64_t)bi);
      return CAPY_JS_OK;
    }
    if (op == TOK_SLASH || op == TOK_SLASH_ASSIGN) {
      if (bi == 0 || (ai == (-9223372036854775807LL - 1LL) && bi == -1)) {
        return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
      }
      if (ai % bi == 0) {
        out->kind = CAPY_JSV_INT;
        out->u.i = ai / bi;
        return CAPY_JS_OK;
      }
      capy_js_val_num(out, (double)ai / (double)bi);
      return CAPY_JS_OK;
    }
    if (op == TOK_PERCENT || op == TOK_PERCENT_ASSIGN) {
      if (bi == 0 || (ai == (-9223372036854775807LL - 1LL) && bi == -1)) {
        return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
      }
      out->kind = CAPY_JSV_INT;
      out->u.i = ai % bi;
      return CAPY_JS_OK;
    }
  }
  if (op == TOK_AMP_ASSIGN || op == TOK_PIPE_ASSIGN || op == TOK_CARET_ASSIGN ||
      op == TOK_LSHIFT_ASSIGN || op == TOK_RSHIFT_ASSIGN) {
    int32_t ai = (int32_t)capy_js_to_i64(vm, a);
    int32_t bi = (int32_t)capy_js_to_i64(vm, b);
    uint32_t sh = (uint32_t)bi & 31u;
    out->kind = CAPY_JSV_INT;
    if (op == TOK_AMP_ASSIGN) out->u.i = (int64_t)(ai & bi);
    else if (op == TOK_PIPE_ASSIGN) out->u.i = (int64_t)(ai | bi);
    else if (op == TOK_CARET_ASSIGN) out->u.i = (int64_t)(ai ^ bi);
    else if (op == TOK_LSHIFT_ASSIGN) out->u.i = (int64_t)(int32_t)((uint32_t)ai << sh);
    else out->u.i = (int64_t)(ai >> sh);
    return CAPY_JS_OK;
  }
  da = capy_js_to_double(vm, a);
  db = capy_js_to_double(vm, b);
  if (op == TOK_PLUS || op == TOK_PLUS_ASSIGN) capy_js_val_num(out, da + db);
  else if (op == TOK_MINUS || op == TOK_MINUS_ASSIGN) capy_js_val_num(out, da - db);
  else if (op == TOK_STAR || op == TOK_STAR_ASSIGN) capy_js_val_num(out, da * db);
  else if (op == TOK_SLASH || op == TOK_SLASH_ASSIGN) {
    if (db == 0.0) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    capy_js_val_num(out, da / db);
  } else {
    if (db == 0.0) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    capy_js_val_num(out, capy_js_fmod(da, db));
  }
  return CAPY_JS_OK;
}

int capy_js_val_strict_eq(const struct capy_js_vm *vm,
                          const struct capy_js_val *a,
                          const struct capy_js_val *b) {
  if (capy_js_val_is_num(a) && capy_js_val_is_num(b)) {
    double da = capy_js_to_double(vm, a);
    double db = capy_js_to_double(vm, b);
    if (capy_js_isnan(da) || capy_js_isnan(db)) return 0;
    return da == db;
  }
  if (a->kind != b->kind) return 0;
  switch (a->kind) {
    case CAPY_JSV_UNDEFINED:
    case CAPY_JSV_NULL: return 1;
    case CAPY_JSV_BOOL:
    case CAPY_JSV_INT: return a->u.i == b->u.i;
    case CAPY_JSV_FLOAT: return a->u.f == b->u.f;
    case CAPY_JSV_STRING: {
      size_t al = 0, bl = 0;
      const char *ab = capy_js_val_bytes(vm, a, &al);
      const char *bb = capy_js_val_bytes(vm, b, &bl);
      return capy_js_mem_eq(ab, al, bb, bl);
    }
    case CAPY_JSV_ELEMENT:
    case CAPY_JSV_ARRAY:
    case CAPY_JSV_OBJECT:
    case CAPY_JSV_FUNC:
    case CAPY_JSV_NATIVE_FN:
    case CAPY_JSV_CANVAS_CTX: return a->u.idx == b->u.idx;
    default: return 1;
  }
}

/* ---- Bounded Array & Object Pools ---------------------------------------- */

int capy_js_array_new(struct capy_js_vm *vm, struct capy_js_val *out) {
  size_t i;
  for (i = 0; i < vm->array_cap; i++) {
    if (!vm->arrays[i].in_use) {
      vm->arrays[i].in_use = 1;
      vm->arrays[i].marked = 0;
      vm->arrays[i].len = 0;
      out->kind = CAPY_JSV_ARRAY;
      out->u.idx = i;
      return CAPY_JS_OK;
    }
  }
  return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
}

int capy_js_array_get(struct capy_js_vm *vm, size_t arr_id, int64_t index,
                      struct capy_js_val *out) {
  capy_js_val_undef(out);
  if (arr_id >= vm->array_cap || !vm->arrays[arr_id].in_use) {
    return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
  }
  if (index < 0 || (size_t)index >= vm->arrays[arr_id].len) {
    return CAPY_JS_OK;
  }
  *out = vm->array_elems[arr_id * vm->array_elem_cap + (size_t)index];
  return CAPY_JS_OK;
}

int capy_js_array_set(struct capy_js_vm *vm, size_t arr_id, int64_t index,
                      const struct capy_js_val *val) {
  size_t idx, j;
  struct capy_js_val *elems;
  if (arr_id >= vm->array_cap || !vm->arrays[arr_id].in_use) {
    return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
  }
  if (index < 0 || (size_t)index >= vm->array_elem_cap) {
    return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
  }
  idx = (size_t)index;
  elems = &vm->array_elems[arr_id * vm->array_elem_cap];
  for (j = vm->arrays[arr_id].len; j < idx; j++) {
    capy_js_val_undef(&elems[j]);
  }
  elems[idx] = *val;
  if (idx + 1u > vm->arrays[arr_id].len) {
    vm->arrays[arr_id].len = idx + 1u;
  }
  return CAPY_JS_OK;
}

int capy_js_array_push(struct capy_js_vm *vm, size_t arr_id,
                       const struct capy_js_val *val) {
  if (arr_id >= vm->array_cap || !vm->arrays[arr_id].in_use) {
    return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
  }
  if (vm->arrays[arr_id].len >= vm->array_elem_cap) {
    return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
  }
  vm->array_elems[arr_id * vm->array_elem_cap + vm->arrays[arr_id].len] = *val;
  vm->arrays[arr_id].len++;
  return CAPY_JS_OK;
}

int capy_js_obj_new(struct capy_js_vm *vm, struct capy_js_val *out) {
  size_t i;
  for (i = 0; i < vm->object_cap; i++) {
    if (!vm->objects[i].in_use) {
      vm->objects[i].in_use = 1;
      vm->objects[i].marked = 0;
      vm->objects[i].count = 0;
      out->kind = CAPY_JSV_OBJECT;
      out->u.idx = i;
      return CAPY_JS_OK;
    }
  }
  return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
}

int capy_js_obj_get(struct capy_js_vm *vm, size_t obj_id, const char *key,
                    size_t key_len, struct capy_js_val *out) {
  size_t i;
  struct capy_js_prop *props;
  capy_js_val_undef(out);
  if (obj_id >= vm->object_cap || !vm->objects[obj_id].in_use) {
    return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
  }
  props = &vm->obj_props[obj_id * vm->obj_prop_cap];
  for (i = 0; i < vm->objects[obj_id].count; i++) {
    if (capy_js_mem_eq(props[i].key, capy_js_cstr_len(props[i].key), key,
                       key_len)) {
      *out = props[i].val;
      return CAPY_JS_OK;
    }
  }
  return CAPY_JS_OK;
}

int capy_js_obj_set(struct capy_js_vm *vm, size_t obj_id, const char *key,
                    size_t key_len, const struct capy_js_val *val) {
  size_t i;
  struct capy_js_prop *props;
  if (obj_id >= vm->object_cap || !vm->objects[obj_id].in_use) {
    return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
  }
  props = &vm->obj_props[obj_id * vm->obj_prop_cap];
  for (i = 0; i < vm->objects[obj_id].count; i++) {
    if (capy_js_mem_eq(props[i].key, capy_js_cstr_len(props[i].key), key,
                       key_len)) {
      props[i].val = *val;
      return CAPY_JS_OK;
    }
  }
  if (vm->objects[obj_id].count >= vm->obj_prop_cap) {
    return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
  }
  i = vm->objects[obj_id].count++;
  capy_js_copy_cstr(props[i].key, sizeof(props[i].key), key, key_len);
  props[i].val = *val;
  return CAPY_JS_OK;
}

/* ---- Policy, Report, Status & One-Shot Page Script Runner ---------------- */

void capy_js_report_reset(struct capy_js_report *r,
                          const struct capy_js_policy *p) {
  size_t i;
  uint8_t *raw = (uint8_t *)r;
  for (i = 0; i < sizeof(*r); i++) raw[i] = 0;
  r->bridge_abi_version = p ? p->bridge_abi_version : 0u;
  r->status = CAPY_JS_OK;
}

void capy_js_policy_init_default(struct capy_js_policy *policy) {
  if (!policy) return;
  policy->bridge_abi_version = CAPY_JS_DOM_BRIDGE_ABI_VERSION;
  policy->enabled = 1;
  policy->capabilities = CAPY_JS_CAP_SAFE_DOM_DEFAULT;
  policy->budget.max_steps = CAPY_JS_DEFAULT_MAX_STEPS;
  policy->budget.max_call_depth = CAPY_JS_DEFAULT_MAX_CALL_DEPTH;
  policy->budget.max_dom_mutations = CAPY_JS_DEFAULT_MAX_DOM_MUTATIONS;
  policy->budget.max_string_bytes = CAPY_JS_DEFAULT_MAX_STRING_BYTES;
  policy->budget.max_scripts = CAPY_JS_DEFAULT_MAX_SCRIPTS;
}

void capy_js_policy_init_disabled(struct capy_js_policy *policy) {
  if (!policy) return;
  policy->bridge_abi_version = CAPY_JS_DOM_BRIDGE_ABI_VERSION;
  policy->enabled = 0;
  policy->capabilities = CAPY_JS_CAP_NONE;
  policy->budget.max_steps = 0u;
  policy->budget.max_call_depth = 0u;
  policy->budget.max_dom_mutations = 0u;
  policy->budget.max_string_bytes = 0u;
  policy->budget.max_scripts = 0u;
}

void capy_js_policy_init_interactive(struct capy_js_policy *policy) {
  if (!policy) return;
  policy->bridge_abi_version = CAPY_JS_DOM_BRIDGE_ABI_VERSION;
  policy->enabled = 1;
  policy->capabilities = CAPY_JS_CAP_INTERACTIVE_DEFAULT;
  policy->budget.max_steps = 32768u;
  policy->budget.max_call_depth = 24u;
  policy->budget.max_dom_mutations = 128u;
  policy->budget.max_string_bytes = CAPY_JS_RT_STR_CAP;
  policy->budget.max_scripts = 32u;
}

const char *capy_js_status_name(int status) {
  switch (status) {
    case CAPY_JS_OK: return "OK";
    case CAPY_JS_ERR_INVALID: return "INVALID";
    case CAPY_JS_ERR_ABI_MISMATCH: return "ABI_MISMATCH";
    case CAPY_JS_ERR_DISABLED: return "DISABLED";
    case CAPY_JS_ERR_SYNTAX: return "SYNTAX";
    case CAPY_JS_ERR_BUDGET_STEPS: return "BUDGET_STEPS";
    case CAPY_JS_ERR_BUDGET_DEPTH: return "BUDGET_DEPTH";
    case CAPY_JS_ERR_BUDGET_MEMORY: return "BUDGET_MEMORY";
    case CAPY_JS_ERR_BUDGET_MUTATIONS: return "BUDGET_MUTATIONS";
    case CAPY_JS_ERR_SANDBOX: return "SANDBOX";
    case CAPY_JS_ERR_CAPABILITY: return "CAPABILITY";
    case CAPY_JS_ERR_RUNTIME: return "RUNTIME";
    default: return "UNKNOWN";
  }
}

int capy_js_run_page_scripts(struct capy_dom_doc *doc,
                             const struct capy_js_policy *policy,
                             struct capy_js_report *report) {
  struct capy_js_report local_report;
  struct capy_js_report *out = report ? report : &local_report;
  uint32_t max_scripts;
  size_t i;
  int first_err = CAPY_JS_OK;

  capy_js_report_reset(out, policy);
  if (!doc || !policy) {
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

  max_scripts = policy->budget.max_scripts;
  if (max_scripts == 0) max_scripts = CAPY_JS_DEFAULT_MAX_SCRIPTS;

  for (i = 0; i < doc->node_count; i++) {
    const struct capy_dom_node *n = &doc->nodes[i];
    size_t child;
    size_t dummy_off = 0, dummy_len = 0;
    if (n->type != CAPY_DOM_ELEMENT || !capy_js_str_eq(n->name, "script")) {
      continue;
    }
    out->scripts_found++;
    if (capy_dom_find_attr(doc, n, "src", &dummy_off, &dummy_len)) {
      continue;
    }
    if (out->scripts_executed >= max_scripts) {
      if (first_err == CAPY_JS_OK) first_err = CAPY_JS_ERR_BUDGET_STEPS;
      break;
    }
    child = n->first_child;
    while (child != CAPY_DOM_NONE && child < doc->node_count) {
      const struct capy_dom_node *cn = &doc->nodes[child];
      if (cn->type == CAPY_DOM_TEXT && cn->text_len > 0 &&
          cn->text_off <= doc->string_len &&
          cn->text_len <= doc->string_len - cn->text_off) {
        int rc = capy_js_eval_with_report(
            doc, doc->strings + cn->text_off, cn->text_len, policy, out);
        out->scripts_executed++;
        if (rc != CAPY_JS_OK) {
          out->scripts_failed++;
          if (first_err == CAPY_JS_OK) first_err = rc;
          if (rc == CAPY_JS_ERR_BUDGET_STEPS ||
              rc == CAPY_JS_ERR_BUDGET_MEMORY ||
              rc == CAPY_JS_ERR_BUDGET_MUTATIONS) {
            out->status = first_err;
            return out->status;
          }
        }
      }
      child = cn->next_sibling;
    }
  }
  out->status = first_err;
  return out->status;
}
