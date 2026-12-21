/*
 * CapyJS 2.0: freestanding backtracking NFA RegExp engine.
 * Supports: . ^ $ \d \D \w \W \s \S [a-z] [^...] * + ? {m,n} lazy ?, (groups),
 * alternation |, flags i/g/m, zero malloc/libc.
 */
#include "capy_js2.h"

struct re_ctx {
  const char *p;
  size_t plen;
  const char *s;
  size_t slen;
  int ci;
  int ml;
  size_t cap_s[10];
  size_t cap_e[10];
  int ncap;
  uint32_t steps;
};

static char re_lo(char c) {
  return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int re_is_word(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_';
}

static int re_is_space(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static int re_ch_eq(const struct re_ctx *c, char a, char b) {
  return c->ci ? (re_lo(a) == re_lo(b)) : (a == b);
}

static int re_match_class_esc(char esc, char ch) {
  if (esc == 'd') return ch >= '0' && ch <= '9';
  if (esc == 'D') return !(ch >= '0' && ch <= '9');
  if (esc == 'w') return re_is_word(ch);
  if (esc == 'W') return !re_is_word(ch);
  if (esc == 's') return re_is_space(ch);
  if (esc == 'S') return !re_is_space(ch);
  if (esc == 'n') return ch == '\n';
  if (esc == 'r') return ch == '\r';
  if (esc == 't') return ch == '\t';
  return -1;
}

static int re_match_atom(const struct re_ctx *c, size_t pp, size_t *pend,
                         char ch) {
  if (pp >= c->plen) return 0;
  if (c->p[pp] == '.') {
    *pend = pp + 1u;
    return ch != '\n' && ch != '\r';
  }
  if (c->p[pp] == '\\' && pp + 1u < c->plen) {
    int cls = re_match_class_esc(c->p[pp + 1u], ch);
    *pend = pp + 2u;
    return (cls >= 0) ? cls : re_ch_eq(c, c->p[pp + 1u], ch);
  }
  if (c->p[pp] == '[') {
    size_t i = pp + 1u;
    int neg = 0, hit = 0;
    if (i < c->plen && c->p[i] == '^') { neg = 1; i++; }
    while (i < c->plen && c->p[i] != ']') {
      char c0 = c->p[i];
      if (c0 == '\\' && i + 1u < c->plen) {
        int cls = re_match_class_esc(c->p[i + 1u], ch);
        if (cls >= 0) { if (cls) hit = 1; i += 2u; continue; }
        c0 = c->p[i + 1u]; i += 2u;
      } else {
        i++;
      }
      if (i + 1u < c->plen && c->p[i] == '-' && c->p[i + 1u] != ']') {
        char c1 = c->p[i + 1u];
        char t = c->ci ? re_lo(ch) : ch;
        char l0 = c->ci ? re_lo(c0) : c0;
        char l1 = c->ci ? re_lo(c1) : c1;
        if (t >= l0 && t <= l1) hit = 1;
        i += 2u;
      } else if (re_ch_eq(c, c0, ch)) {
        hit = 1;
      }
    }
    *pend = (i < c->plen) ? i + 1u : i;
    return neg ? !hit : hit;
  }
  *pend = pp + 1u;
  return re_ch_eq(c, c->p[pp], ch);
}

static size_t re_skip_atom(const struct re_ctx *c, size_t pp) {
  if (pp >= c->plen) return pp;
  if (c->p[pp] == '\\' && pp + 1u < c->plen) return pp + 2u;
  if (c->p[pp] == '[') {
    size_t i = pp + 1u;
    while (i < c->plen && c->p[i] != ']') {
      if (c->p[i] == '\\' && i + 1u < c->plen) i += 2u;
      else i++;
    }
    return (i < c->plen) ? i + 1u : i;
  }
  if (c->p[pp] == '(') {
    size_t i = pp + 1u;
    int depth = 1;
    while (i < c->plen && depth > 0) {
      if (c->p[i] == '\\' && i + 1u < c->plen) { i += 2u; continue; }
      if (c->p[i] == '[') {
        while (i < c->plen && c->p[i] != ']') i++;
      } else if (c->p[i] == '(') depth++;
      else if (c->p[i] == ')') depth--;
      i++;
    }
    return i;
  }
  return pp + 1u;
}

static void re_parse_quant(const struct re_ctx *c, size_t qpos, size_t *after,
                           int *qmin, int *qmax, int *lazy) {
  *after = qpos; *qmin = 1; *qmax = 1; *lazy = 0;
  if (qpos >= c->plen) return;
  if (c->p[qpos] == '*') { *qmin = 0; *qmax = 100000; *after = qpos + 1u; }
  else if (c->p[qpos] == '+') { *qmin = 1; *qmax = 100000; *after = qpos + 1u; }
  else if (c->p[qpos] == '?') { *qmin = 0; *qmax = 1; *after = qpos + 1u; }
  else if (c->p[qpos] == '{') {
    size_t i = qpos + 1u;
    int m = 0, n = -1, any = 0;
    while (i < c->plen && c->p[i] >= '0' && c->p[i] <= '9') {
      m = m * 10 + (c->p[i] - '0'); i++; any = 1;
    }
    if (any && i < c->plen && c->p[i] == ',') {
      i++;
      if (i < c->plen && c->p[i] == '}') { n = 100000; }
      else {
        n = 0;
        while (i < c->plen && c->p[i] >= '0' && c->p[i] <= '9') {
          n = n * 10 + (c->p[i] - '0'); i++;
        }
      }
    } else if (any) {
      n = m;
    }
    if (any && i < c->plen && c->p[i] == '}') {
      *qmin = m; *qmax = n; *after = i + 1u;
    }
  }
  if (*after > qpos && *after < c->plen && c->p[*after] == '?') {
    *lazy = 1;
    (*after)++;
  }
}

static int re_match_seq(struct re_ctx *c, size_t pp, size_t pend, size_t sp,
                        size_t *out_end);

static int re_match_alt(struct re_ctx *c, size_t pp, size_t pend, size_t sp,
                        size_t *out_end) {
  size_t i = pp, branch = pp;
  int depth = 0;
  for (; i <= pend; ++i) {
    int is_bar = 0;
    if (i < pend) {
      if (c->p[i] == '\\' && i + 1u < pend) { i++; continue; }
      if (c->p[i] == '[') { while (i < pend && c->p[i] != ']') i++; continue; }
      if (c->p[i] == '(') depth++;
      else if (c->p[i] == ')' && depth > 0) depth--;
      else if (c->p[i] == '|' && depth == 0) is_bar = 1;
    }
    if (i == pend || is_bar) {
      if (re_match_seq(c, branch, i, sp, out_end)) return 1;
      branch = i + 1u;
    }
  }
  return 0;
}

static int re_match_seq(struct re_ctx *c, size_t pp, size_t pend, size_t sp,
                        size_t *out_end) {
  size_t aend, qafter;
  int qmin, qmax, lazy;
  if (++c->steps > 100000u) return 0;
  if (pp >= pend) { *out_end = sp; return 1; }

  if (c->p[pp] == '^') {
    if (sp == 0u || (c->ml && c->s[sp - 1u] == '\n'))
      return re_match_seq(c, pp + 1u, pend, sp, out_end);
    return 0;
  }
  if (c->p[pp] == '$') {
    if (sp == c->slen || (c->ml && c->s[sp] == '\n'))
      return re_match_seq(c, pp + 1u, pend, sp, out_end);
    return 0;
  }
  if (c->p[pp] == '\\' && pp + 1u < pend && c->p[pp + 1u] == 'b') {
    int l = (sp > 0u) ? re_is_word(c->s[sp - 1u]) : 0;
    int r = (sp < c->slen) ? re_is_word(c->s[sp]) : 0;
    if (l != r) return re_match_seq(c, pp + 2u, pend, sp, out_end);
    return 0;
  }

  aend = re_skip_atom(c, pp);
  if (aend > pend) aend = pend;
  re_parse_quant(c, aend, &qafter, &qmin, &qmax, &lazy);
  if (qafter > pend) { qafter = aend; qmin = 1; qmax = 1; lazy = 0; }

  /* Group (...) */
  if (c->p[pp] == '(') {
    size_t gs = pp + 1u, ge = aend - 1u;
    int cap_idx = -1;
    if (gs + 1u < ge && c->p[gs] == '?' && c->p[gs + 1u] == ':') {
      gs += 2u;
    } else if (c->ncap < 10) {
      cap_idx = c->ncap++;
    }
    if (qmin == 1 && qmax == 1) {
      size_t mend = 0u;
      if (!re_match_alt(c, gs, ge, sp, &mend)) return 0;
      if (cap_idx >= 0) { c->cap_s[cap_idx] = sp; c->cap_e[cap_idx] = mend; }
      return re_match_seq(c, qafter, pend, mend, out_end);
    }
    if (qmin == 0 && re_match_seq(c, qafter, pend, sp, out_end)) return 1;
    {
      size_t mend = 0u;
      if (re_match_alt(c, gs, ge, sp, &mend) && mend > sp) {
        if (cap_idx >= 0) { c->cap_s[cap_idx] = sp; c->cap_e[cap_idx] = mend; }
        if (re_match_seq(c, qafter, pend, mend, out_end)) return 1;
        if (qmax > 1) return re_match_seq(c, pp, pend, mend, out_end);
      }
    }
    return 0;
  }

  if (qmin == 1 && qmax == 1) {
    size_t dummy = 0u;
    if (sp < c->slen && re_match_atom(c, pp, &dummy, c->s[sp]))
      return re_match_seq(c, qafter, pend, sp + 1u, out_end);
    return 0;
  }
  {
    int cnt = 0;
    size_t dummy = 0u;
    if (lazy) {
      while (cnt <= qmax && sp + (size_t)cnt <= c->slen) {
        if (cnt >= qmin && re_match_seq(c, qafter, pend, sp + (size_t)cnt, out_end))
          return 1;
        if (sp + (size_t)cnt >= c->slen ||
            !re_match_atom(c, pp, &dummy, c->s[sp + (size_t)cnt]))
          break;
        cnt++;
      }
      return 0;
    }
    while (cnt < qmax && sp + (size_t)cnt < c->slen &&
           re_match_atom(c, pp, &dummy, c->s[sp + (size_t)cnt])) {
      cnt++;
    }
    while (cnt >= qmin) {
      if (re_match_seq(c, qafter, pend, sp + (size_t)cnt, out_end)) return 1;
      cnt--;
    }
    return 0;
  }
}

int j2_re_match(const struct j2_regex *re, const char *s, size_t slen,
                size_t start_pos, size_t *m_start, size_t *m_end,
                size_t cap_s[10], size_t cap_e[10], int *ncap) {
  struct re_ctx c;
  size_t pos;
  if (!re || !re->pattern || !s) return 0;
  c.p = re->pattern->data;
  c.plen = re->pattern->len;
  c.s = s;
  c.slen = slen;
  c.ci = re->flag_i;
  c.ml = re->flag_m;
  for (pos = start_pos; pos <= slen; ++pos) {
    size_t end = pos;
    int i;
    c.ncap = 1;
    c.steps = 0u;
    for (i = 0; i < 10; ++i) { c.cap_s[i] = 0u; c.cap_e[i] = 0u; }
    if (re_match_alt(&c, 0u, c.plen, pos, &end)) {
      c.cap_s[0] = pos; c.cap_e[0] = end;
      if (m_start) *m_start = pos;
      if (m_end) *m_end = end;
      if (cap_s && cap_e) {
        for (i = 0; i < 10; ++i) { cap_s[i] = c.cap_s[i]; cap_e[i] = c.cap_e[i]; }
      }
      if (ncap) *ncap = c.ncap;
      return 1;
    }
  }
  return 0;
}
