/*
 * CapyJS 2.0: Complete ES6+ lexer + recursive-descent evaluator + runtime.
 * Closures, let/const/var, hoisting, arrow fns, defaults, rest/spread,
 * destructuring, class/extends/super/new/this, try/catch/finally/throw,
 * switch, for..in/for..of, template literals, ?., ??, &&=/||=/??=, **,
 * regex literals, async/await, and DOM/event/timer runtime entry points.
 */
#include "capy_js2.h"

#include <string.h>

/* ---- Lexer -------------------------------------------------------------- */

enum j2_tk {
  TK_EOF = 0, TK_ID, TK_NUM, TK_STR, TK_RE, TK_TMPL,
  TK_LP, TK_RP, TK_LB, TK_RB, TK_LK, TK_RK,
  TK_SEMI, TK_COMMA, TK_DOT, TK_Q, TK_COLON, TK_ARROW, TK_ELLIP, TK_OPTCH,
  TK_EQ, TK_PEQ, TK_MEQ, TK_SEQ, TK_DEQ, TK_CEQ, TK_AND_EQ, TK_OR_EQ, TK_NULL_EQ,
  TK_PP, TK_MM, TK_EE, TK_EEE, TK_NE, TK_NEE,
  TK_LT, TK_LE, TK_GT, TK_GE,
  TK_PLUS, TK_MINUS, TK_STAR, TK_POW, TK_SLASH, TK_MOD,
  TK_BANG, TK_TILDE, TK_AMP, TK_PIPE, TK_CARET, TK_SHL, TK_SHR, TK_USHR,
  TK_AND, TK_OR, TK_NULLISH
};

struct j2_tok {
  enum j2_tk k;
  const char *p;
  size_t len;
  const char *flags;
  size_t flen;
  double num;
  int can_regex;
};

struct j2_lx {
  const char *s;
  size_t len;
  size_t pos;
  int allow_re;
  struct j2_tok cur;
};

static int lx_id0(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$';
}
static int lx_id(char c) { return lx_id0(c) || (c >= '0' && c <= '9'); }
static int lx_sp(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f'; }

static void lx_skip(struct j2_lx *lx) {
  while (lx->pos < lx->len) {
    char c = lx->s[lx->pos];
    if (lx_sp(c)) { lx->pos++; continue; }
    if (c == '/' && lx->pos + 1u < lx->len && lx->s[lx->pos + 1u] == '/') {
      lx->pos += 2u;
      while (lx->pos < lx->len && lx->s[lx->pos] != '\n') lx->pos++;
      continue;
    }
    if (c == '/' && lx->pos + 1u < lx->len && lx->s[lx->pos + 1u] == '*') {
      lx->pos += 2u;
      while (lx->pos + 1u < lx->len &&
             !(lx->s[lx->pos] == '*' && lx->s[lx->pos + 1u] == '/')) lx->pos++;
      lx->pos = (lx->pos + 1u < lx->len) ? lx->pos + 2u : lx->len;
      continue;
    }
    break;
  }
}

static void lx_next(struct j2_lx *lx) {
  char c, c2, c3;
  lx_skip(lx);
  lx->cur.p = lx->s + lx->pos;
  lx->cur.len = 0u;
  lx->cur.flags = NULL;
  lx->cur.flen = 0u;
  if (lx->pos >= lx->len) { lx->cur.k = TK_EOF; return; }
  c = lx->s[lx->pos];
  c2 = (lx->pos + 1u < lx->len) ? lx->s[lx->pos + 1u] : 0;
  c3 = (lx->pos + 2u < lx->len) ? lx->s[lx->pos + 2u] : 0;

  if (lx_id0(c)) {
    size_t st = lx->pos++;
    while (lx->pos < lx->len && lx_id(lx->s[lx->pos])) lx->pos++;
    lx->cur.k = TK_ID; lx->cur.p = lx->s + st; lx->cur.len = lx->pos - st;
    lx->allow_re = 0;
    if ((lx->cur.len == 6u && memcmp(lx->cur.p, "return", 6u) == 0) ||
        (lx->cur.len == 5u && memcmp(lx->cur.p, "throw", 5u) == 0) ||
        (lx->cur.len == 4u && memcmp(lx->cur.p, "case", 4u) == 0) ||
        (lx->cur.len == 2u && memcmp(lx->cur.p, "in", 2u) == 0) ||
        (lx->cur.len == 6u && memcmp(lx->cur.p, "typeof", 6u) == 0) ||
        (lx->cur.len == 4u && memcmp(lx->cur.p, "void", 4u) == 0))
      lx->allow_re = 1;
    return;
  }
  if ((c >= '0' && c <= '9') || (c == '.' && c2 >= '0' && c2 <= '9')) {
    size_t st = lx->pos++;
    if (c == '0' && (c2 == 'x' || c2 == 'X')) {
      lx->pos++;
      while (lx->pos < lx->len && ((lx->s[lx->pos] >= '0' && lx->s[lx->pos] <= '9') ||
             (lx->s[lx->pos] >= 'a' && lx->s[lx->pos] <= 'f') ||
             (lx->s[lx->pos] >= 'A' && lx->s[lx->pos] <= 'F'))) lx->pos++;
    } else {
      while (lx->pos < lx->len && ((lx->s[lx->pos] >= '0' && lx->s[lx->pos] <= '9') ||
             lx->s[lx->pos] == '.')) lx->pos++;
      if (lx->pos < lx->len && (lx->s[lx->pos] == 'e' || lx->s[lx->pos] == 'E')) {
        lx->pos++;
        if (lx->pos < lx->len && (lx->s[lx->pos] == '+' || lx->s[lx->pos] == '-')) lx->pos++;
        while (lx->pos < lx->len && lx->s[lx->pos] >= '0' && lx->s[lx->pos] <= '9') lx->pos++;
      }
    }
    lx->cur.k = TK_NUM; lx->cur.p = lx->s + st; lx->cur.len = lx->pos - st;
    lx->cur.num = 0.0;
    (void)j2_parse_num(lx->cur.p, lx->cur.len, &lx->cur.num);
    lx->allow_re = 0;
    return;
  }
  if (c == '"' || c == '\'') {
    char q = lx->s[lx->pos++];
    size_t st = lx->pos;
    while (lx->pos < lx->len && lx->s[lx->pos] != q) {
      if (lx->s[lx->pos] == '\\' && lx->pos + 1u < lx->len) lx->pos++;
      lx->pos++;
    }
    lx->cur.k = TK_STR; lx->cur.p = lx->s + st; lx->cur.len = lx->pos - st;
    if (lx->pos < lx->len) lx->pos++;
    lx->allow_re = 0;
    return;
  }
  if (c == '`') {
    size_t st = ++lx->pos;
    int brace = 0;
    while (lx->pos < lx->len) {
      if (lx->s[lx->pos] == '\\' && lx->pos + 1u < lx->len) { lx->pos += 2u; continue; }
      if (lx->s[lx->pos] == '$' && lx->pos + 1u < lx->len && lx->s[lx->pos + 1u] == '{') {
        brace++; lx->pos += 2u; continue;
      }
      if (brace > 0) {
        if (lx->s[lx->pos] == '{') brace++;
        else if (lx->s[lx->pos] == '}') brace--;
        lx->pos++;
        continue;
      }
      if (lx->s[lx->pos] == '`') break;
      lx->pos++;
    }
    lx->cur.k = TK_TMPL; lx->cur.p = lx->s + st; lx->cur.len = lx->pos - st;
    if (lx->pos < lx->len) lx->pos++;
    lx->allow_re = 0;
    return;
  }
  if (c == '/' && lx->allow_re && c2 != '/' && c2 != '*') {
    size_t st = ++lx->pos, fs;
    int in_cls = 0;
    while (lx->pos < lx->len) {
      char ch = lx->s[lx->pos];
      if (ch == '\\' && lx->pos + 1u < lx->len) { lx->pos += 2u; continue; }
      if (ch == '[') in_cls = 1;
      else if (ch == ']') in_cls = 0;
      else if (ch == '/' && !in_cls) break;
      lx->pos++;
    }
    lx->cur.k = TK_RE; lx->cur.p = lx->s + st; lx->cur.len = lx->pos - st;
    if (lx->pos < lx->len) lx->pos++;
    fs = lx->pos;
    while (lx->pos < lx->len && lx_id(lx->s[lx->pos])) lx->pos++;
    lx->cur.flags = lx->s + fs; lx->cur.flen = lx->pos - fs;
    lx->allow_re = 0;
    return;
  }

  lx->cur.len = 1u;
  lx->allow_re = 1;
  if (c == '.' && c2 == '.' && c3 == '.') { lx->pos += 3u; lx->cur.k = TK_ELLIP; return; }
  if (c == '=' && c2 == '=' && c3 == '=') { lx->pos += 3u; lx->cur.k = TK_EEE; return; }
  if (c == '!' && c2 == '=' && c3 == '=') { lx->pos += 3u; lx->cur.k = TK_NEE; return; }
  if (c == '?' && c2 == '?' && c3 == '=') { lx->pos += 3u; lx->cur.k = TK_NULL_EQ; return; }
  if (c == '&' && c2 == '&' && c3 == '=') { lx->pos += 3u; lx->cur.k = TK_AND_EQ; return; }
  if (c == '|' && c2 == '|' && c3 == '=') { lx->pos += 3u; lx->cur.k = TK_OR_EQ; return; }
  if (c == '>' && c2 == '>' && c3 == '>') { lx->pos += 3u; lx->cur.k = TK_USHR; return; }
  if (c == '=' && c2 == '>') { lx->pos += 2u; lx->cur.k = TK_ARROW; return; }
  if (c == '=' && c2 == '=') { lx->pos += 2u; lx->cur.k = TK_EE; return; }
  if (c == '!' && c2 == '=') { lx->pos += 2u; lx->cur.k = TK_NE; return; }
  if (c == '<' && c2 == '=') { lx->pos += 2u; lx->cur.k = TK_LE; return; }
  if (c == '>' && c2 == '=') { lx->pos += 2u; lx->cur.k = TK_GE; return; }
  if (c == '<' && c2 == '<') { lx->pos += 2u; lx->cur.k = TK_SHL; return; }
  if (c == '>' && c2 == '>') { lx->pos += 2u; lx->cur.k = TK_SHR; return; }
  if (c == '&' && c2 == '&') { lx->pos += 2u; lx->cur.k = TK_AND; return; }
  if (c == '|' && c2 == '|') { lx->pos += 2u; lx->cur.k = TK_OR; return; }
  if (c == '?' && c2 == '?') { lx->pos += 2u; lx->cur.k = TK_NULLISH; return; }
  if (c == '?' && c2 == '.') { lx->pos += 2u; lx->cur.k = TK_OPTCH; lx->allow_re = 0; return; }
  if (c == '+' && c2 == '+') { lx->pos += 2u; lx->cur.k = TK_PP; lx->allow_re = 0; return; }
  if (c == '-' && c2 == '-') { lx->pos += 2u; lx->cur.k = TK_MM; lx->allow_re = 0; return; }
  if (c == '+' && c2 == '=') { lx->pos += 2u; lx->cur.k = TK_PEQ; return; }
  if (c == '-' && c2 == '=') { lx->pos += 2u; lx->cur.k = TK_MEQ; return; }
  if (c == '*' && c2 == '=') { lx->pos += 2u; lx->cur.k = TK_SEQ; return; }
  if (c == '/' && c2 == '=') { lx->pos += 2u; lx->cur.k = TK_DEQ; return; }
  if (c == '%' && c2 == '=') { lx->pos += 2u; lx->cur.k = TK_CEQ; return; }
  if (c == '*' && c2 == '*') { lx->pos += 2u; lx->cur.k = TK_POW; return; }
  lx->pos++;
  switch (c) {
  case '(': lx->cur.k = TK_LP; break;
  case ')': lx->cur.k = TK_RP; lx->allow_re = 0; break;
  case '{': lx->cur.k = TK_LB; break;
  case '}': lx->cur.k = TK_RB; lx->allow_re = 0; break;
  case '[': lx->cur.k = TK_LK; break;
  case ']': lx->cur.k = TK_RK; lx->allow_re = 0; break;
  case ';': lx->cur.k = TK_SEMI; break;
  case ',': lx->cur.k = TK_COMMA; break;
  case '.': lx->cur.k = TK_DOT; lx->allow_re = 0; break;
  case '?': lx->cur.k = TK_Q; break;
  case ':': lx->cur.k = TK_COLON; break;
  case '=': lx->cur.k = TK_EQ; break;
  case '<': lx->cur.k = TK_LT; break;
  case '>': lx->cur.k = TK_GT; break;
  case '+': lx->cur.k = TK_PLUS; break;
  case '-': lx->cur.k = TK_MINUS; break;
  case '*': lx->cur.k = TK_STAR; break;
  case '/': lx->cur.k = TK_SLASH; break;
  case '%': lx->cur.k = TK_MOD; break;
  case '!': lx->cur.k = TK_BANG; break;
  case '~': lx->cur.k = TK_TILDE; break;
  case '&': lx->cur.k = TK_AMP; break;
  case '|': lx->cur.k = TK_PIPE; break;
  case '^': lx->cur.k = TK_CARET; break;
  default: lx->cur.k = TK_EOF; break;
  }
}

static int tk_kw(const struct j2_tok *t, const char *kw) {
  size_t kl = j2_cstr_len(kw);
  return t->k == TK_ID && t->len == kl && memcmp(t->p, kw, kl) == 0;
}

static struct j2_str *unescape_str(struct j2_vm *vm, const char *s, size_t len) {
  char *buf = (char *)j2_raw_alloc(vm, len + 1u);
  size_t i = 0u, o = 0u;
  struct j2_str *res;
  if (!buf) return j2_str_c(vm, "");
  while (i < len) {
    char c = s[i++];
    if (c == '\\' && i < len) {
      char e = s[i++];
      if (e == 'n') c = '\n';
      else if (e == 'r') c = '\r';
      else if (e == 't') c = '\t';
      else if (e == '0') c = '\0';
      else c = e;
    }
    buf[o++] = c;
  }
  res = j2_str_new(vm, buf, o);
  j2_raw_free(vm, buf, len + 1u);
  return res;
}

static void lx_skip_balanced(struct j2_lx *lx, enum j2_tk open, enum j2_tk close) {
  int d = 1;
  lx_next(lx);
  while (lx->cur.k != TK_EOF && d > 0) {
    if (lx->cur.k == open) d++;
    else if (lx->cur.k == close) d--;
    if (d > 0) lx_next(lx);
  }
  if (lx->cur.k == close) lx_next(lx);
}

static void lx_skip_stmt(struct j2_lx *lx) {
  int p = 0, k = 0;
  if (lx->cur.k == TK_LB) { lx_skip_balanced(lx, TK_LB, TK_RB); return; }
  while (lx->cur.k != TK_EOF) {
    if (lx->cur.k == TK_LP) p++;
    else if (lx->cur.k == TK_RP && p > 0) p--;
    else if (lx->cur.k == TK_LK) k++;
    else if (lx->cur.k == TK_RK && k > 0) k--;
    else if (p == 0 && k == 0 && lx->cur.k == TK_LB) {
      lx_skip_balanced(lx, TK_LB, TK_RB);
      return;
    } else if (p == 0 && k == 0 && lx->cur.k == TK_SEMI) {
      lx_next(lx);
      return;
    } else if (p == 0 && k == 0 && lx->cur.k == TK_RB) {
      return;
    }
    lx_next(lx);
  }
}

/* ---- Forward decls ------------------------------------------------------ */
static struct j2_val ev_expr(struct j2_vm *vm, struct j2_lx *lx, int min_prec);
static void ev_stmt(struct j2_vm *vm, struct j2_lx *lx);
static void ev_block(struct j2_vm *vm, struct j2_lx *lx, int new_scope);

static int j2_charge(struct j2_vm *vm) {
  if (++vm->steps > vm->max_steps) {
    j2_throw_err(vm, "RangeError", "Execution step budget exceeded");
    return 0;
  }
  if ((vm->steps & 0x3FFFu) == 0u && vm->hooks.yield) vm->hooks.yield(vm->hooks.user_ctx);
  return 1;
}

/* ---- Property / Method / Call Dispatch ---------------------------------- */

struct j2_val j2_get_prop(struct j2_vm *vm, struct j2_val obj, const char *k,
                          size_t klen) {
  if (obj.kind == J2_STR) {
    struct j2_str *s = (struct j2_str *)obj.u.ptr;
    if (j2_mem_eq_ci(k, klen, "length")) return j2_v_num((double)s->len);
    {
      double di = 0.0;
      if (j2_parse_num(k, klen, &di) && di >= 0.0 && (size_t)di < s->len)
        return j2_v_str(j2_str_new(vm, &s->data[(size_t)di], 1u));
    }
    return j2_v_undef();
  }
  if (obj.kind == J2_ARR) {
    struct j2_arr *a = (struct j2_arr *)obj.u.ptr;
    if (j2_mem_eq_ci(k, klen, "length")) return j2_v_num((double)a->len);
    {
      double di = 0.0;
      if (j2_parse_num(k, klen, &di) && di >= 0.0 && j2_floor(di) == di)
        return j2_arr_get(a, (size_t)di);
    }
    return j2_v_undef();
  }
  if (obj.kind == J2_TYPED) {
    struct j2_typed *t = (struct j2_typed *)obj.u.ptr;
    if (j2_mem_eq_ci(k, klen, "length")) return j2_v_num((double)t->len);
    {
      double di = 0.0;
      if (j2_parse_num(k, klen, &di) && di >= 0.0 && (size_t)di < t->len) {
        size_t idx = (size_t)di;
        if (t->elem_kind == 1) return j2_v_num((double)t->bytes[idx]);
        if (t->elem_kind == 4) return j2_v_num((double)((int32_t *)t->bytes)[idx]);
        return j2_v_num(((double *)t->bytes)[idx]);
      }
    }
    return j2_v_undef();
  }
  if (obj.kind == J2_MAP || obj.kind == J2_SET) {
    struct j2_map *m = (struct j2_map *)obj.u.ptr;
    if (j2_mem_eq_ci(k, klen, "size")) return j2_v_num((double)m->count);
    return j2_v_undef();
  }
  if (obj.kind == J2_FN) {
    struct j2_fn *f = (struct j2_fn *)obj.u.ptr;
    if (j2_mem_eq_ci(k, klen, "prototype") && f->prototype) return j2_v_obj(f->prototype);
    if (f->static_obj) return j2_obj_get(vm, f->static_obj, k, klen);
    return j2_v_undef();
  }
  if (obj.kind == J2_NATFN) {
    struct j2_obj *ns = NULL;
    if (obj.u.nat.id == J2N_PROMISE_CTOR) ns = vm->promise_ns;
    else if (obj.u.nat.id == J2N_DATE_CTOR) ns = vm->date_ns;
    if (ns) return j2_obj_get(vm, ns, k, klen);
    return j2_v_undef();
  }
  if (obj.kind == J2_OBJ) {
    struct j2_obj *o = (struct j2_obj *)obj.u.ptr;
    struct j2_val dv = j2_dom_get_prop(vm, o, k, klen);
    if (dv.kind != J2_UNDEF) return dv;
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
    if (j2_parse_num(k, klen, &di) && di >= 0.0 && (size_t)di < t->len) {
      size_t idx = (size_t)di;
      double dv = j2_to_num(val);
      if (t->elem_kind == 1) t->bytes[idx] = (uint8_t)dv;
      else if (t->elem_kind == 4) ((int32_t *)t->bytes)[idx] = (int32_t)dv;
      else ((double *)t->bytes)[idx] = dv;
    }
    return;
  }
  if (obj.kind == J2_FN) {
    struct j2_fn *f = (struct j2_fn *)obj.u.ptr;
    if (!f->static_obj) f->static_obj = j2_obj_new(vm, NULL);
    j2_obj_set(vm, f->static_obj, k, klen, val);
    return;
  }
  if (obj.kind == J2_OBJ) j2_dom_set_prop(vm, (struct j2_obj *)obj.u.ptr, k, klen, val);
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
      return j2_v_fn(bf);
    }
  }
  if (obj.kind == J2_NATFN) {
    struct j2_obj *ns = NULL;
    struct j2_val own;
    if (obj.u.nat.id == J2N_PROMISE_CTOR) ns = vm->promise_ns;
    else if (obj.u.nat.id == J2N_DATE_CTOR) ns = vm->date_ns;
    if (ns && j2_obj_get_raw(ns, k, klen, &own, NULL) &&
        (own.kind == J2_FN || own.kind == J2_NATFN)) {
      return j2_call(vm, own, obj, args, argc);
    }
    return j2_v_undef();
  }
  if (obj.kind == J2_OBJ) {
    struct j2_obj *o = (struct j2_obj *)obj.u.ptr;
    struct j2_val own;
    if (j2_obj_get_raw(o, k, klen, &own, NULL) &&
        (own.kind == J2_FN || own.kind == J2_NATFN)) {
      return j2_call(vm, own, obj, args, argc);
    }
    {
      struct j2_val dr = j2_dom_call_method(vm, o, k, klen, args, argc);
      if (dr.kind != J2_UNDEF) return dr;
    }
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
    struct j2_env *call_env = j2_env_new(vm, f->closure ? f->closure : vm->global_env);
    struct j2_val res = j2_v_undef();
    size_t i;
    vm->depth++;
    vm->cur_env = call_env;
    if (!f->is_arrow) vm->cur_this = f->has_bound_this ? f->bound_this : this_v;
    if (f->super_ctor) {
      vm->cur_super_proto = f->super_ctor;
    }
    for (i = 0u; i < f->param_count; ++i) {
      struct j2_val av = j2_v_undef();
      if ((int)i == f->rest_idx) {
        struct j2_arr *ra = j2_arr_new(vm, argc > i ? argc - i : 4u);
        size_t k;
        for (k = i; k < argc; ++k) j2_arr_push(vm, ra, args[k]);
        av = j2_v_arr(ra);
      } else if (i < argc) {
        av = args[i];
      } else if (f->def_src && f->def_src[i] && f->def_len[i] > 0u) {
        struct j2_lx dlx;
        memset(&dlx, 0, sizeof(dlx));
        dlx.s = f->def_src[i]; dlx.len = f->def_len[i]; dlx.allow_re = 1;
        lx_next(&dlx);
        av = ev_expr(vm, &dlx, 0);
      }
      j2_env_def(vm, call_env, f->params[i]->data, f->params[i]->len, av, 0);
    }
    vm->flow = 0;
    {
      struct j2_lx blx;
      memset(&blx, 0, sizeof(blx));
      blx.s = f->body_src; blx.len = f->body_len; blx.allow_re = 1;
      lx_next(&blx);
      if (f->is_expr_body) {
        res = ev_expr(vm, &blx, 0);
      } else {
        while (blx.cur.k != TK_EOF && vm->flow == 0) ev_stmt(vm, &blx);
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
    vm->cur_env = saved_env;
    vm->cur_this = saved_this;
    vm->cur_super_proto = saved_sp;
    vm->cur_super_ctor = saved_sc;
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
  if (ctor.kind == J2_NATFN) {
    return j2_call(vm, ctor, j2_v_undef(), args, argc);
  }
  if (ctor.kind == J2_FN) {
    struct j2_fn *f = (struct j2_fn *)ctor.u.ptr;
    struct j2_obj *inst = j2_obj_new(vm, f->prototype);
    struct j2_val r;
    if (f->body_len == 0u && f->super_ctor_fn) {
      (void)j2_call(vm, j2_v_fn(f->super_ctor_fn), j2_v_obj(inst), args, argc);
    }
    r = j2_call(vm, ctor, j2_v_obj(inst), args, argc);
    if (r.kind == J2_OBJ) return r;
    return j2_v_obj(inst);
  }
  return j2_v_undef();
}

/* ---- Function / Class parsing helpers ----------------------------------- */

static struct j2_fn *parse_fn_def(struct j2_vm *vm, struct j2_lx *lx,
                                  int is_async, int is_method,
                                  struct j2_obj *super_proto) {
  struct j2_fn *f = j2_fn_new(vm);
  struct j2_str *tmp_p[16];
  const char *tmp_ds[16];
  size_t tmp_dl[16];
  size_t pc = 0u, bs, be;
  f->is_async = is_async;
  f->closure = vm->cur_env;
  f->prototype = j2_obj_new(vm, super_proto);
  if (super_proto) f->super_ctor = super_proto;
  if (!is_method && lx->cur.k == TK_ID) {
    f->name = j2_str_new(vm, lx->cur.p, lx->cur.len);
    lx_next(lx);
  }
  if (lx->cur.k == TK_LP) {
    lx_next(lx);
    while (lx->cur.k != TK_RP && lx->cur.k != TK_EOF && pc < 16u) {
      if (lx->cur.k == TK_ELLIP) {
        f->rest_idx = (int)pc;
        lx_next(lx);
      }
      if (lx->cur.k != TK_ID) break;
      tmp_p[pc] = j2_str_new(vm, lx->cur.p, lx->cur.len);
      tmp_ds[pc] = NULL; tmp_dl[pc] = 0u;
      lx_next(lx);
      if (lx->cur.k == TK_EQ) {
        lx_next(lx);
        tmp_ds[pc] = lx->cur.p;
        {
          int pd = 0, bd = 0;
          while (lx->cur.k != TK_EOF) {
            if (lx->cur.k == TK_LP) pd++;
            else if (lx->cur.k == TK_RP) { if (pd == 0) break; pd--; }
            else if (lx->cur.k == TK_LB) bd++;
            else if (lx->cur.k == TK_RB && bd > 0) bd--;
            else if (lx->cur.k == TK_COMMA && pd == 0 && bd == 0) break;
            lx_next(lx);
          }
        }
        tmp_dl[pc] = (size_t)(lx->cur.p - tmp_ds[pc]);
      }
      pc++;
      if (lx->cur.k == TK_COMMA) lx_next(lx);
    }
    if (lx->cur.k == TK_RP) lx_next(lx);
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
    lx_next(lx);
    bs = (size_t)(lx->cur.p - lx->s);
    {
      int d = 1;
      while (lx->cur.k != TK_EOF && d > 0) {
        if (lx->cur.k == TK_LB) d++;
        else if (lx->cur.k == TK_RB) d--;
        if (d > 0) lx_next(lx);
      }
    }
    be = (size_t)(lx->cur.p - lx->s);
    if (lx->cur.k == TK_RB) lx_next(lx);
    f->body_src = lx->s + bs;
    f->body_len = (be >= bs) ? (be - bs) : 0u;
    f->is_expr_body = 0;
  }
  return f;
}

static struct j2_fn *parse_class_decl(struct j2_vm *vm, struct j2_lx *lx,
                                      int bind_env) {
  struct j2_str *cname = NULL;
  struct j2_obj *super_proto = NULL;
  struct j2_fn *super_fn = NULL;
  struct j2_fn *ctor_fn = NULL;
  if (lx->cur.k == TK_ID) {
    cname = j2_str_new(vm, lx->cur.p, lx->cur.len);
    lx_next(lx);
  }
  if (tk_kw(&lx->cur, "extends")) {
    struct j2_val sv;
    lx_next(lx);
    sv = ev_expr(vm, lx, 15);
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
  ctor_fn->body_len = 0u;
  if (lx->cur.k == TK_LB) {
    lx_next(lx);
    while (lx->cur.k != TK_RB && lx->cur.k != TK_EOF) {
      int is_static = 0;
      struct j2_str *mname;
      struct j2_fn *mf;
      if (tk_kw(&lx->cur, "static")) { is_static = 1; lx_next(lx); }
      if (lx->cur.k != TK_ID) { lx_next(lx); continue; }
      mname = j2_str_new(vm, lx->cur.p, lx->cur.len);
      lx_next(lx);
      mf = parse_fn_def(vm, lx, 0, 1, super_proto);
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
    if (lx->cur.k == TK_RB) lx_next(lx);
  }
  if (bind_env && cname)
    j2_env_def(vm, vm->cur_env, cname->data, cname->len, j2_v_fn(ctor_fn), 0);
  return ctor_fn;
}

/* ---- Expressions -------------------------------------------------------- */

static struct j2_val eval_template(struct j2_vm *vm, const char *s, size_t len) {
  struct j2_str *out = j2_str_c(vm, "");
  size_t i = 0u, st = 0u;
  while (i < len) {
    if (s[i] == '\\' && i + 1u < len) {
      if (i > st) out = j2_str_cat(vm, out, j2_str_new(vm, s + st, i - st));
      i++;
      { char ch = s[i] == 'n' ? '\n' : s[i] == 't' ? '\t' : s[i];
        out = j2_str_cat(vm, out, j2_str_new(vm, &ch, 1u)); }
      st = ++i;
    } else if (s[i] == '$' && i + 1u < len && s[i + 1u] == '{') {
      size_t es, ee;
      int d = 1;
      if (i > st) out = j2_str_cat(vm, out, j2_str_new(vm, s + st, i - st));
      i += 2u; es = i;
      while (i < len && d > 0) {
        if (s[i] == '{') d++;
        else if (s[i] == '}') d--;
        if (d > 0) i++;
      }
      ee = i;
      if (i < len) i++;
      {
        struct j2_lx elx;
        memset(&elx, 0, sizeof(elx));
        elx.s = s + es; elx.len = ee - es; elx.allow_re = 1;
        lx_next(&elx);
        out = j2_str_cat(vm, out, j2_to_str(vm, ev_expr(vm, &elx, 0)));
      }
      st = i;
    } else {
      i++;
    }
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
    lx_next(lx);
    while (lx->cur.k != TK_RP && lx->cur.k != TK_EOF && argc < 24u) {
      if (lx->cur.k == TK_ELLIP) {
        struct j2_val sv;
        lx_next(lx);
        sv = ev_expr(vm, lx, 2);
        if (sv.kind == J2_ARR) {
          struct j2_arr *a = (struct j2_arr *)sv.u.ptr;
          size_t i;
          for (i = 0u; i < a->len && argc < 24u; ++i) args[argc++] = a->items[i];
        }
      } else {
        args[argc++] = ev_expr(vm, lx, 2);
      }
      if (lx->cur.k == TK_COMMA) lx_next(lx);
      else break;
    }
    if (lx->cur.k == TK_RP) lx_next(lx);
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
    lx_next(lx);
    if (lx->cur.k != TK_ARROW) { *lx = save; return 0; }
  } else if (lx->cur.k == TK_LP) {
    lx_next(lx);
    while (lx->cur.k != TK_RP && lx->cur.k != TK_EOF && pc < 16u) {
      if (lx->cur.k == TK_ELLIP) lx_next(lx);
      if (lx->cur.k != TK_ID) { *lx = save; return 0; }
      tmp_p[pc++] = j2_str_new(vm, lx->cur.p, lx->cur.len);
      lx_next(lx);
      if (lx->cur.k == TK_COMMA) lx_next(lx);
      else if (lx->cur.k != TK_RP) { *lx = save; return 0; }
    }
    if (lx->cur.k != TK_RP) { *lx = save; return 0; }
    lx_next(lx);
    if (lx->cur.k != TK_ARROW) { *lx = save; return 0; }
  } else {
    return 0;
  }
  lx_next(lx); /* '=>' */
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
      lx_next(lx);
      bs = (size_t)(lx->cur.p - lx->s);
      { int d = 1;
        while (lx->cur.k != TK_EOF && d > 0) {
          if (lx->cur.k == TK_LB) d++;
          else if (lx->cur.k == TK_RB) d--;
          if (d > 0) lx_next(lx);
        }
      }
      be = (size_t)(lx->cur.p - lx->s);
      if (lx->cur.k == TK_RB) lx_next(lx);
      f->body_src = lx->s + bs;
      f->body_len = be >= bs ? be - bs : 0u;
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
        lx_next(lx);
      }
      be = (size_t)(lx->cur.p - lx->s);
      f->body_src = lx->s + bs;
      f->body_len = be >= bs ? be - bs : 0u;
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
      !tk_kw(&lx->cur, "function") && !tk_kw(&lx->cur, "async") &&
      !tk_kw(&lx->cur, "await") && !tk_kw(&lx->cur, "typeof") &&
      !tk_kw(&lx->cur, "new") && !tk_kw(&lx->cur, "true") &&
      !tk_kw(&lx->cur, "false") && !tk_kw(&lx->cur, "null")) {
    if (try_parse_arrow(vm, lx, &av)) return av;
  }
  if (lx->cur.k == TK_NUM) { double n = lx->cur.num; lx_next(lx); return j2_v_num(n); }
  if (lx->cur.k == TK_STR) {
    struct j2_str *s = unescape_str(vm, lx->cur.p, lx->cur.len);
    lx_next(lx); return j2_v_str(s);
  }
  if (lx->cur.k == TK_TMPL) {
    const char *tp = lx->cur.p; size_t tl = lx->cur.len;
    lx_next(lx); return eval_template(vm, tp, tl);
  }
  if (lx->cur.k == TK_RE) {
    struct j2_regex *r = j2_regex_new(vm, lx->cur.p, lx->cur.len, lx->cur.flags, lx->cur.flen);
    struct j2_val v; v.kind = J2_REGEX; v.u.ptr = &r->hdr;
    lx_next(lx); return v;
  }
  if (tk_kw(&lx->cur, "true")) { lx_next(lx); return j2_v_bool(1); }
  if (tk_kw(&lx->cur, "false")) { lx_next(lx); return j2_v_bool(0); }
  if (tk_kw(&lx->cur, "null")) { lx_next(lx); return j2_v_null(); }
  if (tk_kw(&lx->cur, "undefined")) { lx_next(lx); return j2_v_undef(); }
  if (tk_kw(&lx->cur, "this")) { lx_next(lx); return vm->cur_this; }
  if (tk_kw(&lx->cur, "super")) {
    lx_next(lx);
    if (lx->cur.k == TK_DOT) {
      struct j2_str *m;
      lx_next(lx);
      m = j2_str_new(vm, lx->cur.p, lx->cur.len);
      lx_next(lx);
      if (lx->cur.k == TK_LP && vm->cur_super_proto) {
        struct j2_val sfn = j2_obj_get(vm, vm->cur_super_proto, m->data, m->len);
        return ev_args_call(vm, lx, sfn, vm->cur_this, 0, 0, NULL, 0u);
      }
    }
    return j2_v_undef();
  }
  if (tk_kw(&lx->cur, "async")) {
    lx_next(lx);
    if (tk_kw(&lx->cur, "function")) {
      lx_next(lx);
      return j2_v_fn(parse_fn_def(vm, lx, 1, 0, NULL));
    }
    if (try_parse_arrow(vm, lx, &av) && av.kind == J2_FN) {
      ((struct j2_fn *)av.u.ptr)->is_async = 1;
      return av;
    }
    return j2_v_undef();
  }
  if (tk_kw(&lx->cur, "await")) {
    struct j2_val v;
    lx_next(lx);
    v = ev_expr(vm, lx, 14);
    j2_drain_microtasks(vm);
    if (v.kind == J2_PROMISE) {
      struct j2_promise *p = (struct j2_promise *)v.u.ptr;
      if (p->state == 2) { j2_throw(vm, p->value); return j2_v_undef(); }
      return p->value;
    }
    return v;
  }
  if (tk_kw(&lx->cur, "function")) {
    lx_next(lx);
    return j2_v_fn(parse_fn_def(vm, lx, 0, 0, NULL));
  }
  if (tk_kw(&lx->cur, "class")) {
    lx_next(lx);
    return j2_v_fn(parse_class_decl(vm, lx, 0));
  }
  if (tk_kw(&lx->cur, "new")) {
    struct j2_val ctor;
    lx_next(lx);
    ctor = ev_primary(vm, lx);
    while (lx->cur.k == TK_DOT) {
      lx_next(lx);
      ctor = j2_get_prop(vm, ctor, lx->cur.p, lx->cur.len);
      lx_next(lx);
    }
    return ev_args_call(vm, lx, ctor, j2_v_undef(), 1, 0, NULL, 0u);
  }
  if (lx->cur.k == TK_LP) {
    struct j2_val v;
    lx_next(lx);
    v = ev_expr(vm, lx, 0);
    if (lx->cur.k == TK_RP) lx_next(lx);
    return v;
  }
  if (lx->cur.k == TK_LK) {
    struct j2_arr *a = j2_arr_new(vm, 8u);
    lx_next(lx);
    while (lx->cur.k != TK_RK && lx->cur.k != TK_EOF) {
      if (lx->cur.k == TK_ELLIP) {
        struct j2_val sv;
        lx_next(lx);
        sv = ev_expr(vm, lx, 2);
        if (sv.kind == J2_ARR) {
          struct j2_arr *sa = (struct j2_arr *)sv.u.ptr;
          size_t i;
          for (i = 0u; i < sa->len; ++i) j2_arr_push(vm, a, sa->items[i]);
        }
      } else {
        j2_arr_push(vm, a, ev_expr(vm, lx, 2));
      }
      if (lx->cur.k == TK_COMMA) lx_next(lx);
      else break;
    }
    if (lx->cur.k == TK_RK) lx_next(lx);
    return j2_v_arr(a);
  }
  if (lx->cur.k == TK_LB) {
    struct j2_obj *o = j2_obj_new(vm, NULL);
    lx_next(lx);
    while (lx->cur.k != TK_RB && lx->cur.k != TK_EOF) {
      struct j2_str *k;
      struct j2_val v;
      if (lx->cur.k == TK_ELLIP) {
        lx_next(lx);
        v = ev_expr(vm, lx, 2);
        if (v.kind == J2_OBJ) {
          struct j2_obj *so = (struct j2_obj *)v.u.ptr;
          size_t i;
          for (i = 0u; i < so->cap; ++i)
            if (so->props[i].used && so->props[i].key)
              j2_obj_set(vm, o, so->props[i].key->data, so->props[i].key->len,
                         so->props[i].val);
        }
      } else {
        if (lx->cur.k == TK_LK) {
          lx_next(lx);
          k = j2_to_str(vm, ev_expr(vm, lx, 0));
          if (lx->cur.k == TK_RK) lx_next(lx);
        } else if (lx->cur.k == TK_STR) {
          k = unescape_str(vm, lx->cur.p, lx->cur.len);
          lx_next(lx);
        } else {
          k = j2_str_new(vm, lx->cur.p, lx->cur.len);
          lx_next(lx);
        }
        if (lx->cur.k == TK_COLON) {
          lx_next(lx);
          v = ev_expr(vm, lx, 2);
        } else {
          v = j2_v_undef();
          (void)j2_env_get(vm->cur_env, k->data, k->len, &v);
        }
        j2_obj_set(vm, o, k->data, k->len, v);
      }
      if (lx->cur.k == TK_COMMA) lx_next(lx);
      else break;
    }
    if (lx->cur.k == TK_RB) lx_next(lx);
    return j2_v_obj(o);
  }
  if (lx->cur.k == TK_ID) {
    struct j2_val v = j2_v_undef();
    const char *p = lx->cur.p; size_t l = lx->cur.len;
    lx_next(lx);
    (void)j2_env_get(vm->cur_env, p, l, &v);
    return v;
  }
  return j2_v_undef();
}

static struct j2_val ev_postfix(struct j2_vm *vm, struct j2_lx *lx) {
  struct j2_val v = ev_primary(vm, lx);
  while (vm->flow == 0) {
    if (lx->cur.k == TK_DOT || lx->cur.k == TK_OPTCH) {
      int opt = (lx->cur.k == TK_OPTCH);
      lx_next(lx);
      if (opt && (v.kind == J2_NULL || v.kind == J2_UNDEF)) {
        if (lx->cur.k == TK_LK) lx_skip_balanced(lx, TK_LK, TK_RK);
        else if (lx->cur.k == TK_LP) lx_skip_balanced(lx, TK_LP, TK_RP);
        else if (lx->cur.k == TK_ID) lx_next(lx);
        v = j2_v_undef();
        continue;
      }
      if (lx->cur.k == TK_LK) {
        struct j2_val idx;
        struct j2_str *ks;
        lx_next(lx);
        idx = ev_expr(vm, lx, 0);
        if (lx->cur.k == TK_RK) lx_next(lx);
        ks = j2_to_str(vm, idx);
        if (lx->cur.k == TK_EQ) {
          lx_next(lx);
          j2_set_prop(vm, v, ks->data, ks->len, ev_expr(vm, lx, 2));
          return v;
        }
        v = j2_get_prop(vm, v, ks->data, ks->len);
      } else if (lx->cur.k == TK_LP) {
        v = ev_args_call(vm, lx, v, j2_v_undef(), 0, 0, NULL, 0u);
      } else if (lx->cur.k == TK_ID) {
        const char *mp = lx->cur.p; size_t ml = lx->cur.len;
        lx_next(lx);
        if (lx->cur.k == TK_LP) {
          v = ev_args_call(vm, lx, j2_v_undef(), v, 0, 1, mp, ml);
        } else if (lx->cur.k == TK_EQ || lx->cur.k == TK_PEQ || lx->cur.k == TK_MEQ) {
          enum j2_tk op = lx->cur.k;
          struct j2_val nv;
          lx_next(lx);
          nv = ev_expr(vm, lx, 2);
          if (op == TK_PEQ) {
            struct j2_val ov = j2_get_prop(vm, v, mp, ml);
            if (ov.kind == J2_STR || nv.kind == J2_STR)
              nv = j2_v_str(j2_str_cat(vm, j2_to_str(vm, ov), j2_to_str(vm, nv)));
            else nv = j2_v_num(j2_to_num(ov) + j2_to_num(nv));
          } else if (op == TK_MEQ) {
            nv = j2_v_num(j2_to_num(j2_get_prop(vm, v, mp, ml)) - j2_to_num(nv));
          }
          j2_set_prop(vm, v, mp, ml, nv);
          return nv;
        } else {
          v = j2_get_prop(vm, v, mp, ml);
        }
      }
    } else if (lx->cur.k == TK_LK) {
      struct j2_str *ks;
      lx_next(lx);
      ks = j2_to_str(vm, ev_expr(vm, lx, 0));
      if (lx->cur.k == TK_RK) lx_next(lx);
      if (lx->cur.k == TK_EQ) {
        struct j2_val nv;
        lx_next(lx);
        nv = ev_expr(vm, lx, 2);
        j2_set_prop(vm, v, ks->data, ks->len, nv);
        return nv;
      }
      v = j2_get_prop(vm, v, ks->data, ks->len);
    } else if (lx->cur.k == TK_LP) {
      v = ev_args_call(vm, lx, v, j2_v_undef(), 0, 0, NULL, 0u);
    } else {
      break;
    }
  }
  return v;
}

static struct j2_val ev_unary(struct j2_vm *vm, struct j2_lx *lx) {
  if (lx->cur.k == TK_BANG) { lx_next(lx); return j2_v_bool(!j2_to_bool(ev_unary(vm, lx))); }
  if (lx->cur.k == TK_MINUS) { lx_next(lx); return j2_v_num(-j2_to_num(ev_unary(vm, lx))); }
  if (lx->cur.k == TK_PLUS) { lx_next(lx); return j2_v_num(j2_to_num(ev_unary(vm, lx))); }
  if (lx->cur.k == TK_TILDE) { lx_next(lx); return j2_v_num((double)(~(int32_t)j2_to_num(ev_unary(vm, lx)))); }
  if (tk_kw(&lx->cur, "typeof")) {
    struct j2_val v;
    lx_next(lx);
    v = ev_unary(vm, lx);
    switch (v.kind) {
    case J2_UNDEF: return j2_v_str(j2_str_c(vm, "undefined"));
    case J2_BOOL: return j2_v_str(j2_str_c(vm, "boolean"));
    case J2_NUM: return j2_v_str(j2_str_c(vm, "number"));
    case J2_STR: return j2_v_str(j2_str_c(vm, "string"));
    case J2_FN:
    case J2_NATFN: return j2_v_str(j2_str_c(vm, "function"));
    default: return j2_v_str(j2_str_c(vm, "object"));
    }
  }
  if (tk_kw(&lx->cur, "void")) { lx_next(lx); (void)ev_unary(vm, lx); return j2_v_undef(); }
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
    if (tk_kw(t, "instanceof") || tk_kw(t, "in")) return 9;
    return -1;
  default: return -1;
  }
}

static struct j2_val ev_expr(struct j2_vm *vm, struct j2_lx *lx, int min_prec) {
  struct j2_val lhs;
  if (min_prec == 0 && lx->cur.k == TK_ID) {
    struct j2_lx save = *lx;
    const char *np = lx->cur.p; size_t nl = lx->cur.len;
    lx_next(lx);
    if (lx->cur.k == TK_EQ || lx->cur.k == TK_PEQ || lx->cur.k == TK_MEQ ||
        lx->cur.k == TK_SEQ || lx->cur.k == TK_DEQ || lx->cur.k == TK_CEQ ||
        lx->cur.k == TK_PP || lx->cur.k == TK_MM ||
        lx->cur.k == TK_AND_EQ || lx->cur.k == TK_OR_EQ || lx->cur.k == TK_NULL_EQ) {
      enum j2_tk op = lx->cur.k;
      struct j2_val cur = j2_v_undef(), nv;
      lx_next(lx);
      (void)j2_env_get(vm->cur_env, np, nl, &cur);
      if (op == TK_PP) nv = j2_v_num(j2_to_num(cur) + 1.0);
      else if (op == TK_MM) nv = j2_v_num(j2_to_num(cur) - 1.0);
      else if (op == TK_EQ) nv = ev_expr(vm, lx, 2);
      else if (op == TK_AND_EQ) nv = j2_to_bool(cur) ? ev_expr(vm, lx, 2) : cur;
      else if (op == TK_OR_EQ) nv = j2_to_bool(cur) ? cur : ev_expr(vm, lx, 2);
      else if (op == TK_NULL_EQ) nv = (cur.kind == J2_NULL || cur.kind == J2_UNDEF) ? ev_expr(vm, lx, 2) : cur;
      else {
        struct j2_val rhs = ev_expr(vm, lx, 2);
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
      lx_next(lx);
      rhs = ev_expr(vm, lx, prec + 1);
      lhs = j2_to_bool(lhs) ? rhs : lhs;
      continue;
    }
    if (op == TK_OR) {
      lx_next(lx);
      rhs = ev_expr(vm, lx, prec + 1);
      lhs = j2_to_bool(lhs) ? lhs : rhs;
      continue;
    }
    if (op == TK_NULLISH) {
      lx_next(lx);
      rhs = ev_expr(vm, lx, prec + 1);
      lhs = (lhs.kind == J2_NULL || lhs.kind == J2_UNDEF) ? rhs : lhs;
      continue;
    }
    if (tk_kw(&lx->cur, "instanceof")) {
      lx_next(lx);
      rhs = ev_expr(vm, lx, prec + 1);
      lhs = j2_v_bool(lhs.kind == J2_OBJ && rhs.kind == J2_FN &&
                      ((struct j2_obj *)lhs.u.ptr)->proto == ((struct j2_fn *)rhs.u.ptr)->prototype);
      continue;
    }
    if (tk_kw(&lx->cur, "in")) {
      struct j2_str *ks = j2_to_str(vm, lhs);
      lx_next(lx);
      rhs = ev_expr(vm, lx, prec + 1);
      lhs = j2_v_bool(rhs.kind == J2_OBJ &&
                      j2_obj_get_raw((struct j2_obj *)rhs.u.ptr, ks->data, ks->len, NULL, NULL));
      continue;
    }
    lx_next(lx);
    rhs = ev_expr(vm, lx, op == TK_POW ? prec : prec + 1);
    switch (op) {
    case TK_PLUS:
      if (lhs.kind == J2_STR || rhs.kind == J2_STR)
        lhs = j2_v_str(j2_str_cat(vm, j2_to_str(vm, lhs), j2_to_str(vm, rhs)));
      else lhs = j2_v_num(j2_to_num(lhs) + j2_to_num(rhs));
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
    lx_next(lx);
    tv = ev_expr(vm, lx, 2);
    if (lx->cur.k == TK_COLON) lx_next(lx);
    fv = ev_expr(vm, lx, 2);
    lhs = j2_to_bool(lhs) ? tv : fv;
  }
  return lhs;
}

/* ---- Statements --------------------------------------------------------- */

static void ev_block(struct j2_vm *vm, struct j2_lx *lx, int new_scope) {
  struct j2_env *saved = vm->cur_env;
  if (lx->cur.k != TK_LB) { ev_stmt(vm, lx); return; }
  if (new_scope) vm->cur_env = j2_env_new(vm, saved);
  lx_next(lx);
  while (lx->cur.k != TK_RB && lx->cur.k != TK_EOF && vm->flow == 0)
    ev_stmt(vm, lx);
  if (lx->cur.k == TK_RB) {
    lx_next(lx);
  } else {
    int depth = 1;
    while (lx->cur.k != TK_EOF && depth > 0) {
      if (lx->cur.k == TK_LB) depth++;
      else if (lx->cur.k == TK_RB) depth--;
      lx_next(lx);
    }
  }
  vm->cur_env = saved;
}

static void ev_var_decl(struct j2_vm *vm, struct j2_lx *lx, int is_const) {
  for (;;) {
    if (lx->cur.k == TK_LK) {
      /* Array destructuring: const [x, ...rest] = expr */
      struct j2_str *names[16];
      int is_rest[16];
      size_t nc = 0u, i;
      struct j2_val rhs = j2_v_undef();
      lx_next(lx);
      while (lx->cur.k != TK_RK && lx->cur.k != TK_EOF && nc < 16u) {
        is_rest[nc] = 0;
        if (lx->cur.k == TK_ELLIP) { is_rest[nc] = 1; lx_next(lx); }
        names[nc++] = (lx->cur.k == TK_ID) ? j2_str_new(vm, lx->cur.p, lx->cur.len) : NULL;
        if (lx->cur.k == TK_ID) lx_next(lx);
        if (lx->cur.k == TK_COMMA) lx_next(lx);
      }
      if (lx->cur.k == TK_RK) lx_next(lx);
      if (lx->cur.k == TK_EQ) { lx_next(lx); rhs = ev_expr(vm, lx, 2); }
      for (i = 0u; i < nc; ++i) {
        if (!names[i]) continue;
        if (is_rest[i] && rhs.kind == J2_ARR) {
          struct j2_arr *src = (struct j2_arr *)rhs.u.ptr;
          struct j2_arr *ra = j2_arr_new(vm, src->len > i ? src->len - i : 4u);
          size_t k;
          for (k = i; k < src->len; ++k) j2_arr_push(vm, ra, src->items[k]);
          j2_env_def(vm, vm->cur_env, names[i]->data, names[i]->len, j2_v_arr(ra), is_const);
        } else if (rhs.kind == J2_ARR) {
          j2_env_def(vm, vm->cur_env, names[i]->data, names[i]->len,
                     j2_arr_get((struct j2_arr *)rhs.u.ptr, i), is_const);
        }
      }
    } else if (lx->cur.k == TK_LB) {
      /* Object destructuring: const {a, b: c} = expr */
      struct j2_str *keys[16], *binds[16];
      size_t nc = 0u, i;
      struct j2_val rhs = j2_v_undef();
      lx_next(lx);
      while (lx->cur.k != TK_RB && lx->cur.k != TK_EOF && nc < 16u) {
        if (lx->cur.k != TK_ID) break;
        keys[nc] = j2_str_new(vm, lx->cur.p, lx->cur.len);
        binds[nc] = keys[nc];
        lx_next(lx);
        if (lx->cur.k == TK_COLON) {
          lx_next(lx);
          if (lx->cur.k == TK_ID) { binds[nc] = j2_str_new(vm, lx->cur.p, lx->cur.len); lx_next(lx); }
        }
        nc++;
        if (lx->cur.k == TK_COMMA) lx_next(lx);
      }
      if (lx->cur.k == TK_RB) lx_next(lx);
      if (lx->cur.k == TK_EQ) { lx_next(lx); rhs = ev_expr(vm, lx, 2); }
      for (i = 0u; i < nc; ++i)
        j2_env_def(vm, vm->cur_env, binds[i]->data, binds[i]->len,
                   j2_get_prop(vm, rhs, keys[i]->data, keys[i]->len), is_const);
    } else if (lx->cur.k == TK_ID) {
      const char *np = lx->cur.p; size_t nl = lx->cur.len;
      struct j2_val init = j2_v_undef();
      lx_next(lx);
      if (lx->cur.k == TK_EQ) { lx_next(lx); init = ev_expr(vm, lx, 2); }
      j2_env_def(vm, vm->cur_env, np, nl, init, is_const);
    } else {
      break;
    }
    if (lx->cur.k == TK_COMMA) lx_next(lx);
    else break;
  }
  if (lx->cur.k == TK_SEMI) lx_next(lx);
}

static void ev_stmt(struct j2_vm *vm, struct j2_lx *lx) {
  if (!j2_charge(vm) || vm->flow != 0) return;
  if (lx->cur.k == TK_SEMI) { lx_next(lx); return; }
  if (lx->cur.k == TK_LB) { ev_block(vm, lx, 1); return; }
  if (tk_kw(&lx->cur, "let")) { lx_next(lx); ev_var_decl(vm, lx, 0); return; }
  if (tk_kw(&lx->cur, "const")) { lx_next(lx); ev_var_decl(vm, lx, 1); return; }
  if (tk_kw(&lx->cur, "var")) { lx_next(lx); ev_var_decl(vm, lx, 0); return; }
  if (tk_kw(&lx->cur, "async")) {
    struct j2_lx save = *lx;
    lx_next(lx);
    if (tk_kw(&lx->cur, "function")) {
      struct j2_fn *f;
      lx_next(lx);
      f = parse_fn_def(vm, lx, 1, 0, NULL);
      if (f->name) j2_env_def(vm, vm->cur_env, f->name->data, f->name->len, j2_v_fn(f), 0);
      return;
    }
    *lx = save;
  }
  if (tk_kw(&lx->cur, "function")) {
    struct j2_fn *f;
    lx_next(lx);
    f = parse_fn_def(vm, lx, 0, 0, NULL);
    if (f->name) j2_env_def(vm, vm->cur_env, f->name->data, f->name->len, j2_v_fn(f), 0);
    return;
  }
  if (tk_kw(&lx->cur, "class")) {
    lx_next(lx);
    (void)parse_class_decl(vm, lx, 1);
    return;
  }
  if (tk_kw(&lx->cur, "return")) {
    lx_next(lx);
    vm->flow_val = (lx->cur.k == TK_SEMI || lx->cur.k == TK_RB || lx->cur.k == TK_EOF)
                       ? j2_v_undef()
                       : ev_expr(vm, lx, 0);
    if (lx->cur.k == TK_SEMI) lx_next(lx);
    vm->flow = 1;
    return;
  }
  if (tk_kw(&lx->cur, "break")) { lx_next(lx); if (lx->cur.k == TK_SEMI) lx_next(lx); vm->flow = 2; return; }
  if (tk_kw(&lx->cur, "continue")) { lx_next(lx); if (lx->cur.k == TK_SEMI) lx_next(lx); vm->flow = 3; return; }
  if (tk_kw(&lx->cur, "throw")) {
    struct j2_val ev;
    lx_next(lx);
    ev = ev_expr(vm, lx, 0);
    if (lx->cur.k == TK_SEMI) lx_next(lx);
    j2_throw(vm, ev);
    return;
  }
  if (tk_kw(&lx->cur, "try")) {
    struct j2_val caught = j2_v_undef();
    int had_throw = 0;
    lx_next(lx);
    ev_block(vm, lx, 1);
    if (vm->flow == 4) { had_throw = 1; caught = vm->thrown_val; vm->flow = 0; }
    if (tk_kw(&lx->cur, "catch")) {
      struct j2_str *en = NULL;
      lx_next(lx);
      if (lx->cur.k == TK_LP) {
        lx_next(lx);
        if (lx->cur.k == TK_ID) { en = j2_str_new(vm, lx->cur.p, lx->cur.len); lx_next(lx); }
        if (lx->cur.k == TK_RP) lx_next(lx);
      }
      if (had_throw) {
        struct j2_env *se = vm->cur_env;
        vm->cur_env = j2_env_new(vm, se);
        if (en) j2_env_def(vm, vm->cur_env, en->data, en->len, caught, 0);
        ev_block(vm, lx, 0);
        vm->cur_env = se;
      } else {
        lx_skip_balanced(lx, TK_LB, TK_RB);
      }
    }
    if (tk_kw(&lx->cur, "finally")) {
      int sf = vm->flow;
      struct j2_val sfv = vm->flow_val;
      vm->flow = 0;
      lx_next(lx);
      ev_block(vm, lx, 1);
      if (vm->flow == 0) { vm->flow = sf; vm->flow_val = sfv; }
    }
    return;
  }
  if (tk_kw(&lx->cur, "if")) {
    int cond;
    lx_next(lx);
    if (lx->cur.k == TK_LP) lx_next(lx);
    cond = j2_to_bool(ev_expr(vm, lx, 0));
    if (lx->cur.k == TK_RP) lx_next(lx);
    if (cond) {
      ev_stmt(vm, lx);
      if (tk_kw(&lx->cur, "else")) { lx_next(lx); lx_skip_stmt(lx); }
    } else {
      lx_skip_stmt(lx);
      if (tk_kw(&lx->cur, "else")) { lx_next(lx); ev_stmt(vm, lx); }
    }
    return;
  }
  if (tk_kw(&lx->cur, "while")) {
    struct j2_lx clx, blx;
    lx_next(lx);
    if (lx->cur.k == TK_LP) lx_next(lx);
    clx = *lx;
    while (j2_charge(vm)) {
      int cond;
      *lx = clx;
      cond = j2_to_bool(ev_expr(vm, lx, 0));
      if (lx->cur.k == TK_RP) lx_next(lx);
      blx = *lx;
      if (!cond) { lx_skip_stmt(lx); break; }
      ev_stmt(vm, lx);
      if (vm->flow == 2) { vm->flow = 0; *lx = blx; lx_skip_stmt(lx); break; }
      if (vm->flow == 3) { vm->flow = 0; continue; }
      if (vm->flow != 0) break;
    }
    return;
  }
  if (tk_kw(&lx->cur, "for")) {
    struct j2_env *se = vm->cur_env;
    struct j2_lx clx, ulx, blx, endlx;
    lx_next(lx);
    if (lx->cur.k == TK_LP) lx_next(lx);
    vm->cur_env = j2_env_new(vm, se);
    if (tk_kw(&lx->cur, "let") || tk_kw(&lx->cur, "var") || tk_kw(&lx->cur, "const")) {
      lx_next(lx);
      ev_var_decl(vm, lx, 0);
    } else if (lx->cur.k != TK_SEMI) {
      (void)ev_expr(vm, lx, 0);
      if (lx->cur.k == TK_SEMI) lx_next(lx);
    } else {
      lx_next(lx);
    }
    clx = *lx;
    while (lx->cur.k != TK_SEMI && lx->cur.k != TK_EOF) lx_next(lx);
    if (lx->cur.k == TK_SEMI) lx_next(lx);
    ulx = *lx;
    { int pd = 0;
      while (lx->cur.k != TK_EOF) {
        if (lx->cur.k == TK_LP) pd++;
        else if (lx->cur.k == TK_RP) { if (pd == 0) break; pd--; }
        lx_next(lx);
      }
      if (lx->cur.k == TK_RP) lx_next(lx);
    }
    blx = *lx;
    endlx = blx;
    lx_skip_stmt(&endlx);
    while (j2_charge(vm)) {
      int cond = 1;
      if (clx.cur.k != TK_SEMI) {
        struct j2_lx tmp = clx;
        cond = j2_to_bool(ev_expr(vm, &tmp, 0));
      }
      if (!cond) break;
      {
        struct j2_lx tmp = blx;
        ev_stmt(vm, &tmp);
      }
      if (vm->flow == 2) { vm->flow = 0; break; }
      if (vm->flow == 3) vm->flow = 0;
      if (vm->flow != 0) break;
      if (ulx.cur.k != TK_RP) {
        struct j2_lx tmp = ulx;
        (void)ev_expr(vm, &tmp, 0);
      }
    }
    *lx = endlx;
    vm->cur_env = se;
    return;
  }
  (void)ev_expr(vm, lx, 0);
  if (lx->cur.k == TK_SEMI) lx_next(lx);
}

/* ---- Runtime lifecycle -------------------------------------------------- */

int j2_init(struct j2_vm *vm, struct capy_dom_doc *doc, const char *page_url,
            const struct j2_hooks *hooks) {
  if (!vm || !hooks || !hooks->alloc || !hooks->free) return -1;
  memset(vm, 0, sizeof(*vm));
  vm->hooks = *hooks;
  vm->doc = doc;
  vm->max_steps = J2_MAX_STEPS_DEFAULT;
  vm->prng = 0x5A3C91E7u;
  vm->vp_w = 1024u;
  vm->vp_h = 640u;
  if (page_url) {
    size_t n = j2_cstr_len(page_url);
    if (n >= sizeof(vm->page_url)) n = sizeof(vm->page_url) - 1u;
    memcpy(vm->page_url, page_url, n);
    vm->page_url[n] = '\0';
  }
  vm->obj_proto = j2_obj_new(vm, NULL);
  vm->global_env = j2_env_new(vm, NULL);
  vm->cur_env = vm->global_env;
  vm->cur_this = j2_v_undef();
  j2_stdlib_register_globals(vm);
  j2_dom_init_globals(vm);
  vm->cur_this = j2_v_obj(vm->window_obj);
  return 0;
}

void j2_destroy(struct j2_vm *vm) {
  struct j2_script_chunk *sc;
  struct j2_gc_hdr *h;
  if (!vm) return;
  sc = vm->scripts;
  while (sc) {
    struct j2_script_chunk *nx = sc->next;
    j2_raw_free(vm, sc->buf, sc->len + 1u);
    j2_raw_free(vm, sc, sizeof(*sc));
    sc = nx;
  }
  vm->scripts = NULL;
  h = vm->gc_head;
  while (h) {
    struct j2_gc_hdr *nx = h->next;
    h->marked = 0u;
    h = nx;
  }
  vm->global_env = NULL; vm->cur_env = NULL;
  vm->window_obj = NULL; vm->doc_obj = NULL; vm->location_obj = NULL;
  vm->history_obj = NULL; vm->navigator_obj = NULL; vm->console_obj = NULL;
  vm->math_obj = NULL; vm->local_storage = NULL; vm->session_storage = NULL;
  vm->obj_proto = NULL; vm->arr_proto = NULL; vm->str_proto = NULL; vm->fn_proto = NULL;
  j2_gc(vm);
}

int j2_eval_slice(struct j2_vm *vm, const char *src, size_t len,
                  struct j2_val *out) {
  struct j2_lx lx;
  struct j2_val last = j2_v_undef();
  if (!vm || !src) return -1;
  memset(&lx, 0, sizeof(lx));
  lx.s = src; lx.len = len; lx.allow_re = 1;
  lx_next(&lx);
  vm->flow = 0; vm->has_error = 0; vm->steps = 0u;
  while (lx.cur.k != TK_EOF && vm->flow == 0) {
    if (lx.cur.k == TK_SEMI) { lx_next(&lx); continue; }
    ev_stmt(vm, &lx);
  }
  j2_drain_microtasks(vm);
  if (out) *out = (vm->flow == 1) ? vm->flow_val : last;
  return vm->has_error ? -1 : 0;
}

int j2_eval(struct j2_vm *vm, const char *src, size_t len, struct j2_val *out) {
  struct j2_script_chunk *sc;
  if (!vm || !src || len == 0u) return 0;
  /* Retain source copy so closures/functions outlive transient caller buffers. */
  sc = (struct j2_script_chunk *)j2_raw_alloc(vm, sizeof(*sc));
  if (!sc) return -1;
  sc->buf = (char *)j2_raw_alloc(vm, len + 1u);
  if (!sc->buf) { j2_raw_free(vm, sc, sizeof(*sc)); return -1; }
  memcpy(sc->buf, src, len);
  sc->buf[len] = '\0';
  sc->len = len;
  sc->next = vm->scripts;
  vm->scripts = sc;
  return j2_eval_slice(vm, sc->buf, sc->len, out);
}

static void j2_walk_scripts(struct j2_vm *vm, size_t idx) {
  const struct capy_dom_node *nd;
  size_t c;
  if (!vm->doc || idx >= vm->doc->node_count) return;
  nd = &vm->doc->nodes[idx];
  if (nd->type == CAPY_DOM_ELEMENT && j2_mem_eq_ci(nd->name, j2_cstr_len(nd->name), "script")) {
    size_t off = 0u, len = 0u;
    if (!capy_dom_find_attr(vm->doc, nd, "src", &off, &len)) {
      c = nd->first_child;
      while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
        if (vm->doc->nodes[c].type == CAPY_DOM_TEXT && vm->doc->nodes[c].text_len > 0u) {
          (void)j2_eval(vm, vm->doc->strings + vm->doc->nodes[c].text_off,
                        vm->doc->nodes[c].text_len, NULL);
        }
        c = vm->doc->nodes[c].next_sibling;
      }
    }
    return;
  }
  c = nd->first_child;
  while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
    j2_walk_scripts(vm, c);
    c = vm->doc->nodes[c].next_sibling;
  }
}

int j2_run_page_scripts(struct j2_vm *vm) {
  if (!vm || !vm->doc || vm->doc->node_count == 0u) return 0;
  j2_walk_scripts(vm, vm->doc->root);
  (void)j2_dispatch_simple(vm, "DOMContentLoaded", CAPY_DOM_NONE);
  (void)j2_dispatch_simple(vm, "load", CAPY_DOM_NONE);
  j2_drain_microtasks(vm);
  return 0;
}

int j2_tick(struct j2_vm *vm, uint64_t now_ms) {
  size_t i;
  if (!vm) return 0;
  vm->now_ms = now_ms;
  for (i = 0u; i < 32u; ++i) {
    if (vm->timers[i].active && now_ms >= vm->timers[i].next_fire_ms) {
      struct j2_val fn = vm->timers[i].fn;
      if (vm->timers[i].repeat) vm->timers[i].next_fire_ms = now_ms + vm->timers[i].interval_ms;
      else vm->timers[i].active = 0;
      (void)j2_call(vm, fn, j2_v_obj(vm->window_obj), NULL, 0u);
    }
  }
  for (i = 0u; i < 16u; ++i) {
    if (vm->rafs[i].active) {
      struct j2_val fn = vm->rafs[i].fn;
      struct j2_val ts = j2_v_num((double)now_ms);
      vm->rafs[i].active = 0;
      (void)j2_call(vm, fn, j2_v_obj(vm->window_obj), &ts, 1u);
    }
  }
  j2_drain_microtasks(vm);
  return vm->dom_dirty || vm->canvas_dirty;
}

static int j2_fire_event(struct j2_vm *vm, const char *type, size_t target_node,
                         struct j2_obj *ev) {
  size_t cur = target_node, i;
  int fired = 0;
  ev->is_event = 1u;
  j2_obj_set_c(vm, ev, "type", j2_v_str(j2_str_c(vm, type)));
  j2_obj_set_c(vm, ev, "target", j2_dom_wrap_elem(vm, target_node));
  j2_obj_set_c(vm, ev, "preventDefault", j2_v_nat(J2N_EV_PREVENT, 0u, (size_t)ev));
  j2_obj_set_c(vm, ev, "stopPropagation", j2_v_nat(J2N_EV_STOP, 0u, (size_t)ev));
  for (;;) {
    j2_obj_set_c(vm, ev, "currentTarget", j2_dom_wrap_elem(vm, cur));
    for (i = 0u; i < 64u; ++i) {
      if (vm->listeners[i].active &&
          j2_mem_eq_ci(vm->listeners[i].event_type, j2_cstr_len(vm->listeners[i].event_type), type) &&
          vm->listeners[i].target_node == cur) {
        struct j2_val evv = j2_v_obj(ev);
        (void)j2_call(vm, vm->listeners[i].fn, j2_dom_wrap_elem(vm, cur), &evv, 1u);
        fired = 1;
      }
    }
    if (ev->ev_stopped || cur == CAPY_DOM_NONE || !vm->doc || cur >= vm->doc->node_count)
      break;
    cur = vm->doc->nodes[cur].parent;
  }
  j2_drain_microtasks(vm);
  return fired;
}

int j2_dispatch_simple(struct j2_vm *vm, const char *type, size_t target_node) {
  struct j2_obj *ev = j2_obj_new(vm, NULL);
  return j2_fire_event(vm, type, target_node, ev);
}

int j2_dispatch_key(struct j2_vm *vm, const char *type, const char *key,
                    int key_code) {
  struct j2_obj *ev = j2_obj_new(vm, NULL);
  j2_obj_set_c(vm, ev, "key", j2_v_str(j2_str_c(vm, key ? key : "")));
  j2_obj_set_c(vm, ev, "keyCode", j2_v_num((double)key_code));
  return j2_fire_event(vm, type, CAPY_DOM_NONE, ev);
}

int j2_dispatch_mouse(struct j2_vm *vm, const char *type, int x, int y,
                      int button, size_t target_node) {
  struct j2_obj *ev = j2_obj_new(vm, NULL);
  j2_obj_set_c(vm, ev, "clientX", j2_v_num((double)x));
  j2_obj_set_c(vm, ev, "clientY", j2_v_num((double)y));
  j2_obj_set_c(vm, ev, "button", j2_v_num((double)button));
  return j2_fire_event(vm, type, target_node, ev);
}

const struct capy_js_canvas *j2_get_canvas(const struct j2_vm *vm,
                                           size_t dom_node) {
  size_t i;
  if (!vm) return NULL;
  for (i = 0u; i < CAPY_JS_MAX_CANVASES; ++i)
    if (vm->canvases[i].in_use && vm->canvases[i].dom_node == dom_node)
      return &vm->canvases[i];
  return NULL;
}

int j2_take_redirect(struct j2_vm *vm, char *out_url, size_t out_cap) {
  size_t n;
  if (!vm || !vm->has_pending_redirect || !out_url || out_cap == 0u) return 0;
  vm->has_pending_redirect = 0;
  n = j2_cstr_len(vm->pending_redirect);
  if (n >= out_cap) n = out_cap - 1u;
  memcpy(out_url, vm->pending_redirect, n);
  out_url[n] = '\0';
  return 1;
}
