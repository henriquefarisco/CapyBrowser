/*
 * CapyJS 2.0: freestanding ES6+ lexer and token-skipping helpers.
 */
#include "capy_js2_eval_internal.h"
#include "capy_js2_tokbuf.h"

#include <string.h>

int j2_lx_id0(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$';
}

int j2_lx_id(char c) { return j2_lx_id0(c) || (c >= '0' && c <= '9'); }

static int lx_sp(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}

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

void j2_lx_next(struct j2_lx *lx) {
  char c, c2, c3;
  if (lx->tb) {
    if (lx->tpos < lx->tend) {
      lx->cur = lx->tb->toks[lx->tpos++];
    } else {
      lx->cur.k = TK_EOF;
      lx->cur.len = 0u;
      lx->cur.flags = NULL;
      lx->cur.flen = 0u;
    }
    return;
  }
  lx_skip(lx);
  lx->cur.p = lx->s + lx->pos;
  lx->cur.len = 0u;
  lx->cur.flags = NULL;
  lx->cur.flen = 0u;
  if (lx->pos >= lx->len) { lx->cur.k = TK_EOF; return; }
  c = lx->s[lx->pos];
  c2 = (lx->pos + 1u < lx->len) ? lx->s[lx->pos + 1u] : 0;
  c3 = (lx->pos + 2u < lx->len) ? lx->s[lx->pos + 2u] : 0;

  if (j2_lx_id0(c)) {
    size_t st = lx->pos++;
    while (lx->pos < lx->len && j2_lx_id(lx->s[lx->pos])) lx->pos++;
    lx->cur.k = TK_ID; lx->cur.p = lx->s + st; lx->cur.len = lx->pos - st;
    lx->allow_re = 0;
    if ((lx->cur.len == 6u && memcmp(lx->cur.p, "return", 6u) == 0) ||
        (lx->cur.len == 5u && memcmp(lx->cur.p, "throw", 5u) == 0) ||
        (lx->cur.len == 4u && memcmp(lx->cur.p, "case", 4u) == 0) ||
        (lx->cur.len == 2u && memcmp(lx->cur.p, "in", 2u) == 0) ||
        (lx->cur.len == 2u && memcmp(lx->cur.p, "of", 2u) == 0) ||
        (lx->cur.len == 6u && memcmp(lx->cur.p, "typeof", 6u) == 0) ||
        (lx->cur.len == 6u && memcmp(lx->cur.p, "delete", 6u) == 0) ||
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
      int seen_dot = (c == '.');
      while (lx->pos < lx->len) {
        char ch = lx->s[lx->pos];
        if ((ch >= '0' && ch <= '9') || ch == '_') { lx->pos++; continue; }
        if (ch == '.' && !seen_dot) { seen_dot = 1; lx->pos++; continue; }
        break;
      }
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
    while (lx->pos < lx->len && j2_lx_id(lx->s[lx->pos])) lx->pos++;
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

int j2_tk_kw(const struct j2_tok *t, const char *kw) {
  size_t kl = j2_cstr_len(kw);
  return t->k == TK_ID && t->len == kl && memcmp(t->p, kw, kl) == 0;
}

struct j2_str *j2_unescape_str(struct j2_vm *vm, const char *s, size_t len) {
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

void j2_lx_skip_balanced(struct j2_lx *lx, enum j2_tk open, enum j2_tk close) {
  int d = 1;
  if (lx->tb && lx->cur.k == open && lx->tpos > 0u) {
    uint32_t m = lx->tb->match[lx->tpos - 1u];
    if (m != UINT32_MAX && (size_t)m < lx->tend) {
      lx->tpos = (size_t)m + 1u;
      j2_lx_next(lx);
      return;
    }
  }
  j2_lx_next(lx);
  while (lx->cur.k != TK_EOF && d > 0) {
    if (lx->cur.k == open) d++;
    else if (lx->cur.k == close) d--;
    if (d > 0) j2_lx_next(lx);
  }
  if (lx->cur.k == close) j2_lx_next(lx);
}

static void lx_skip_stmt_d(struct j2_lx *lx, int depth) {
  int p = 0, k = 0;
  if (depth > 64 || lx->cur.k == TK_EOF) return;
  if (lx->cur.k == TK_LB) { j2_lx_skip_balanced(lx, TK_LB, TK_RB); return; }
  if (lx->cur.k == TK_SEMI) { j2_lx_next(lx); return; }
  if (j2_tk_kw(&lx->cur, "if")) {
    j2_lx_next(lx);
    if (lx->cur.k == TK_LP) j2_lx_skip_balanced(lx, TK_LP, TK_RP);
    lx_skip_stmt_d(lx, depth + 1);
    if (j2_tk_kw(&lx->cur, "else")) { j2_lx_next(lx); lx_skip_stmt_d(lx, depth + 1); }
    return;
  }
  if (j2_tk_kw(&lx->cur, "try")) {
    j2_lx_next(lx);
    if (lx->cur.k == TK_LB) j2_lx_skip_balanced(lx, TK_LB, TK_RB);
    if (j2_tk_kw(&lx->cur, "catch")) {
      j2_lx_next(lx);
      if (lx->cur.k == TK_LP) j2_lx_skip_balanced(lx, TK_LP, TK_RP);
      if (lx->cur.k == TK_LB) j2_lx_skip_balanced(lx, TK_LB, TK_RB);
    }
    if (j2_tk_kw(&lx->cur, "finally")) {
      j2_lx_next(lx);
      if (lx->cur.k == TK_LB) j2_lx_skip_balanced(lx, TK_LB, TK_RB);
    }
    return;
  }
  if (j2_tk_kw(&lx->cur, "while") || j2_tk_kw(&lx->cur, "for") || j2_tk_kw(&lx->cur, "with")) {
    j2_lx_next(lx);
    if (lx->cur.k == TK_LP) j2_lx_skip_balanced(lx, TK_LP, TK_RP);
    lx_skip_stmt_d(lx, depth + 1);
    return;
  }
  if (j2_tk_kw(&lx->cur, "do")) {
    j2_lx_next(lx);
    lx_skip_stmt_d(lx, depth + 1);
    if (j2_tk_kw(&lx->cur, "while")) {
      j2_lx_next(lx);
      if (lx->cur.k == TK_LP) j2_lx_skip_balanced(lx, TK_LP, TK_RP);
      if (lx->cur.k == TK_SEMI) j2_lx_next(lx);
    }
    return;
  }
  if (j2_tk_kw(&lx->cur, "switch")) {
    j2_lx_next(lx);
    if (lx->cur.k == TK_LP) j2_lx_skip_balanced(lx, TK_LP, TK_RP);
    if (lx->cur.k == TK_LB) j2_lx_skip_balanced(lx, TK_LB, TK_RB);
    return;
  }
  if (lx->cur.k == TK_ID) {
    struct j2_lx sv = *lx;
    j2_lx_next(lx);
    if (lx->cur.k == TK_COLON) { j2_lx_next(lx); lx_skip_stmt_d(lx, depth + 1); return; }
    *lx = sv;
  }
  while (lx->cur.k != TK_EOF) {
    if (lx->cur.k == TK_LP) p++;
    else if (lx->cur.k == TK_RP && p > 0) p--;
    else if (lx->cur.k == TK_LK) k++;
    else if (lx->cur.k == TK_RK && k > 0) k--;
    else if (p == 0 && k == 0 && lx->cur.k == TK_LB) {
      j2_lx_skip_balanced(lx, TK_LB, TK_RB);
      return;
    } else if (p == 0 && k == 0 && lx->cur.k == TK_SEMI) {
      j2_lx_next(lx);
      return;
    } else if (p == 0 && k == 0 && lx->cur.k == TK_RB) {
      return;
    }
    j2_lx_next(lx);
  }
}

void j2_lx_skip_stmt(struct j2_lx *lx) {
  lx_skip_stmt_d(lx, 0);
}

static int lx_skip_op_prec(const struct j2_tok *t) {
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

static int lx_skip_is_assign(enum j2_tk k) {
  return k == TK_EQ || k == TK_PEQ || k == TK_MEQ || k == TK_SEQ ||
         k == TK_DEQ || k == TK_CEQ || k == TK_AND_EQ || k == TK_OR_EQ ||
         k == TK_NULL_EQ;
}

static void lx_skip_expr_d(struct j2_lx *lx, int min_prec, int depth);

static void lx_skip_arrow_body(struct j2_lx *lx, int depth) {
  j2_lx_next(lx); /* consume '=>' */
  if (lx->cur.k == TK_LB) j2_lx_skip_balanced(lx, TK_LB, TK_RB);
  else lx_skip_expr_d(lx, 2, depth + 1);
}

static void lx_skip_fn_expr(struct j2_lx *lx, int depth) {
  (void)depth;
  j2_lx_next(lx); /* consume 'function' */
  if (lx->cur.k == TK_STAR) j2_lx_next(lx);
  if (lx->cur.k == TK_ID) j2_lx_next(lx);
  if (lx->cur.k == TK_LP) j2_lx_skip_balanced(lx, TK_LP, TK_RP);
  if (lx->cur.k == TK_LB) j2_lx_skip_balanced(lx, TK_LB, TK_RB);
}

static void lx_skip_unary_postfix(struct j2_lx *lx, int depth) {
  if (depth > 64 || lx->cur.k == TK_EOF) return;
  while (lx->cur.k == TK_BANG || lx->cur.k == TK_MINUS ||
         lx->cur.k == TK_PLUS || lx->cur.k == TK_TILDE ||
         lx->cur.k == TK_PP || lx->cur.k == TK_MM || lx->cur.k == TK_ELLIP ||
         j2_tk_kw(&lx->cur, "delete") || j2_tk_kw(&lx->cur, "typeof") ||
         j2_tk_kw(&lx->cur, "void") || j2_tk_kw(&lx->cur, "await") ||
         j2_tk_kw(&lx->cur, "new")) {
    j2_lx_next(lx);
  }
  if (j2_tk_kw(&lx->cur, "async")) {
    j2_lx_next(lx);
    if (j2_tk_kw(&lx->cur, "function")) {
      lx_skip_fn_expr(lx, depth + 1);
    } else if (lx->cur.k == TK_LP) {
      j2_lx_skip_balanced(lx, TK_LP, TK_RP);
      if (lx->cur.k == TK_ARROW) { lx_skip_arrow_body(lx, depth); return; }
    } else if (lx->cur.k == TK_ID) {
      j2_lx_next(lx);
      if (lx->cur.k == TK_ARROW) { lx_skip_arrow_body(lx, depth); return; }
    }
  } else if (j2_tk_kw(&lx->cur, "function")) {
    lx_skip_fn_expr(lx, depth + 1);
  } else if (j2_tk_kw(&lx->cur, "class")) {
    j2_lx_next(lx);
    if (lx->cur.k == TK_ID) j2_lx_next(lx);
    if (j2_tk_kw(&lx->cur, "extends")) {
      j2_lx_next(lx);
      lx_skip_expr_d(lx, 14, depth + 1);
    }
    if (lx->cur.k == TK_LB) j2_lx_skip_balanced(lx, TK_LB, TK_RB);
  } else if (lx->cur.k == TK_LP) {
    j2_lx_skip_balanced(lx, TK_LP, TK_RP);
    if (lx->cur.k == TK_ARROW) { lx_skip_arrow_body(lx, depth); return; }
  } else if (lx->cur.k == TK_LK) {
    j2_lx_skip_balanced(lx, TK_LK, TK_RK);
  } else if (lx->cur.k == TK_LB) {
    j2_lx_skip_balanced(lx, TK_LB, TK_RB);
  } else if (lx->cur.k == TK_ID) {
    j2_lx_next(lx);
    if (lx->cur.k == TK_ARROW) { lx_skip_arrow_body(lx, depth); return; }
  } else if (lx->cur.k == TK_NUM || lx->cur.k == TK_STR ||
             lx->cur.k == TK_RE || lx->cur.k == TK_TMPL) {
    j2_lx_next(lx);
  } else {
    return;
  }
  while (lx->cur.k != TK_EOF) {
    if (lx->cur.k == TK_DOT || lx->cur.k == TK_OPTCH) {
      j2_lx_next(lx);
      if (lx->cur.k == TK_LK) j2_lx_skip_balanced(lx, TK_LK, TK_RK);
      else if (lx->cur.k == TK_LP) j2_lx_skip_balanced(lx, TK_LP, TK_RP);
      else if (lx->cur.k == TK_ID) j2_lx_next(lx);
    } else if (lx->cur.k == TK_LK) {
      j2_lx_skip_balanced(lx, TK_LK, TK_RK);
    } else if (lx->cur.k == TK_LP) {
      j2_lx_skip_balanced(lx, TK_LP, TK_RP);
    } else if (lx->cur.k == TK_PP || lx->cur.k == TK_MM) {
      j2_lx_next(lx);
    } else {
      break;
    }
  }
}

static void lx_skip_expr_d(struct j2_lx *lx, int min_prec, int depth) {
  if (!lx || depth > 64 || lx->cur.k == TK_EOF) return;
  lx_skip_unary_postfix(lx, depth);
  if (min_prec <= 2 && lx_skip_is_assign(lx->cur.k)) {
    j2_lx_next(lx);
    lx_skip_expr_d(lx, 2, depth + 1);
    return;
  }
  while (lx->cur.k != TK_EOF) {
    int prec = lx_skip_op_prec(&lx->cur);
    enum j2_tk op;
    if (prec < min_prec) break;
    op = lx->cur.k;
    j2_lx_next(lx);
    lx_skip_expr_d(lx, op == TK_POW ? prec : prec + 1, depth + 1);
  }
  if (min_prec <= 2 && lx->cur.k == TK_Q) {
    j2_lx_next(lx);
    lx_skip_expr_d(lx, 2, depth + 1);
    if (lx->cur.k == TK_COLON) j2_lx_next(lx);
    lx_skip_expr_d(lx, 2, depth + 1);
  }
  while (min_prec == 0 && lx->cur.k == TK_COMMA) {
    j2_lx_next(lx);
    lx_skip_expr_d(lx, 2, depth + 1);
  }
}

void j2_lx_skip_expr(struct j2_lx *lx, int min_prec) {
  lx_skip_expr_d(lx, min_prec, 0);
}
