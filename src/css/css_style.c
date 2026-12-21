/*
 * capy-browser-core: CSS3 stylesheet parser, cascade, custom variables,
 * @media evaluator, UA stylesheet, and full selector matcher.
 */
#include "css_style.h"

#include <string.h>

static char cs_lower(char c) {
  return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int cs_is_space(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static int cs_is_ident(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '-' || c == '_';
}

static int cs_eq_ci(const char *a, size_t alen, const char *lit) {
  size_t i;
  for (i = 0u; i < alen; ++i) {
    if (lit[i] == '\0' || cs_lower(a[i]) != cs_lower(lit[i])) return 0;
  }
  return lit[alen] == '\0';
}

static int cs_eq_exact(const char *a, size_t alen, const char *b, size_t blen) {
  return alen == blen && (alen == 0u || memcmp(a, b, alen) == 0);
}

static const char *cs_find_substr(const char *hay, size_t hlen,
                                  const char *needle) {
  size_t nlen = strlen(needle), i, j;
  if (!hay || nlen == 0u || nlen > hlen) return NULL;
  for (i = 0u; i + nlen <= hlen; ++i) {
    if (hay[i] != needle[0]) continue;
    for (j = 1u; j < nlen && hay[i + j] == needle[j]; ++j) {}
    if (j == nlen) return hay + i;
  }
  return NULL;
}

static void cs_trim(const char **p, size_t *n) {
  const char *s = *p;
  size_t len = *n;
  while (len > 0u && cs_is_space(s[0])) { s++; len--; }
  while (len > 0u && cs_is_space(s[len - 1u])) { len--; }
  *p = s;
  *n = len;
}

static int cs_hex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static int cs_intern(struct capy_style_sheet *sh, const char *src, size_t len,
                     int lower, size_t *off_out, size_t *len_out) {
  size_t start = sh->string_len, i;
  for (i = 0u; i < len; ++i) {
    unsigned char c = (unsigned char)src[i];
    if (c < 0x20u && c != '\t' && c != '\n') continue;
    if (sh->string_len >= CAPY_STYLE_STRING_ARENA) break;
    sh->strings[sh->string_len++] = lower ? cs_lower((char)c) : (char)c;
  }
  *off_out = start;
  *len_out = sh->string_len - start;
  return (*len_out > 0u) || (len == 0u);
}

static int cs_parse_int(const char *s, size_t len, size_t *pos, int32_t *out) {
  size_t i = *pos;
  int32_t sign = 1, val = 0;
  int any = 0;
  while (i < len && cs_is_space(s[i])) i++;
  if (i < len && s[i] == '-') { sign = -1; i++; }
  else if (i < len && s[i] == '+') { i++; }
  while (i < len && s[i] >= '0' && s[i] <= '9') {
    if (val < 10000000) val = val * 10 + (s[i] - '0');
    i++;
    any = 1;
  }
  if (!any) { *pos = i; return 0; }
  *pos = i;
  *out = sign * val;
  return 1;
}

/* Parse decimal fixed-point * 100. */
static int cs_parse_fp100(const char *s, size_t len, size_t *pos,
                          int32_t *out) {
  size_t i = *pos;
  int32_t sign = 1, ip = 0, fp = 0, scale = 10;
  int any = 0;
  while (i < len && cs_is_space(s[i])) i++;
  if (i < len && s[i] == '-') { sign = -1; i++; }
  else if (i < len && s[i] == '+') { i++; }
  while (i < len && s[i] >= '0' && s[i] <= '9') {
    if (ip < 1000000) ip = ip * 10 + (s[i] - '0');
    i++;
    any = 1;
  }
  if (i < len && s[i] == '.') {
    i++;
    while (i < len && s[i] >= '0' && s[i] <= '9') {
      if (scale > 0) { fp += (s[i] - '0') * scale; scale /= 10; }
      i++;
      any = 1;
    }
  }
  if (!any) { *pos = i; return 0; }
  *pos = i;
  *out = sign * (ip * 100 + fp);
  return 1;
}

static const struct { const char *name; uint32_t argb; } k_colors[] = {
    {"black", 0xFF000000u}, {"white", 0xFFFFFFFFu}, {"red", 0xFFFF0000u},
    {"green", 0xFF008000u}, {"lime", 0xFF00FF00u}, {"blue", 0xFF0000FFu},
    {"navy", 0xFF000080u}, {"gray", 0xFF808080u}, {"grey", 0xFF808080u},
    {"silver", 0xFFC0C0C0u}, {"yellow", 0xFFFFFF00u}, {"orange", 0xFFFFA500u},
    {"purple", 0xFF800080u}, {"maroon", 0xFF800000u}, {"olive", 0xFF808000u},
    {"teal", 0xFF008080u}, {"aqua", 0xFF00FFFFu}, {"cyan", 0xFF00FFFFu},
    {"fuchsia", 0xFFFF00FFu}, {"magenta", 0xFFFF00FFu},
    {"transparent", 0x00000000u}, {"inherit", 0x00000000u},
    {"lightgray", 0xFFD3D3D3u}, {"lightgrey", 0xFFD3D3D3u},
    {"darkgray", 0xFFA9A9A9u}, {"darkgrey", 0xFFA9A9A9u},
    {"whitesmoke", 0xFFF5F5F5u}, {"skyblue", 0xFF87CEABu},
    {"steelblue", 0xFF4682B4u}, {"crimson", 0xFFDC143Cu},
    {"gold", 0xFFFFD700u}, {"coral", 0xFFFF7F50u},
    {"royalblue", 0xFF4169E1u}, {"slategray", 0xFF708090u},
};

int capy_style_parse_color(const char *s, size_t len, uint32_t *argb_out) {
  size_t i;
  cs_trim(&s, &len);
  if (!s || len == 0u || !argb_out) return 0;
  if (s[0] == '#') {
    if (len == 4u || len == 5u) {
      int r = cs_hex(s[1]), g = cs_hex(s[2]), b = cs_hex(s[3]);
      int a = (len == 5u) ? cs_hex(s[4]) : 15;
      if (r < 0 || g < 0 || b < 0 || a < 0) return 0;
      *argb_out = ((uint32_t)(a * 17) << 24) | ((uint32_t)(r * 17) << 16) |
                  ((uint32_t)(g * 17) << 8) | (uint32_t)(b * 17);
      return 1;
    }
    if (len == 7u || len == 9u) {
      uint32_t rgb = 0u, a = 255u;
      for (i = 1u; i < 7u; ++i) {
        int h = cs_hex(s[i]);
        if (h < 0) return 0;
        rgb = (rgb << 4) | (uint32_t)h;
      }
      if (len == 9u) {
        int h1 = cs_hex(s[7]), h2 = cs_hex(s[8]);
        if (h1 < 0 || h2 < 0) return 0;
        a = (uint32_t)((h1 << 4) | h2);
      }
      *argb_out = (a << 24) | rgb;
      return 1;
    }
    return 0;
  }
  if (len >= 5u && cs_lower(s[0]) == 'r' && cs_lower(s[1]) == 'g' &&
      cs_lower(s[2]) == 'b') {
    int is_a = (cs_lower(s[3]) == 'a');
    size_t p = is_a ? 4u : 3u;
    int32_t r = 0, g = 0, b = 0, a100 = 100;
    if (p >= len || s[p] != '(') return 0;
    p++;
    if (!cs_parse_int(s, len, &p, &r)) return 0;
    while (p < len && (cs_is_space(s[p]) || s[p] == ',')) p++;
    if (!cs_parse_int(s, len, &p, &g)) return 0;
    while (p < len && (cs_is_space(s[p]) || s[p] == ',')) p++;
    if (!cs_parse_int(s, len, &p, &b)) return 0;
    while (p < len && (cs_is_space(s[p]) || s[p] == ',' || s[p] == '/')) p++;
    if (p < len && ((s[p] >= '0' && s[p] <= '9') || s[p] == '.')) {
      (void)cs_parse_fp100(s, len, &p, &a100);
      if (p < len && s[p] == '%') a100 /= 100;
    }
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    if (a100 < 0) a100 = 0;
    if (a100 > 100) a100 = 100;
    *argb_out = ((uint32_t)((a100 * 255 + 50) / 100) << 24) |
                ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    return 1;
  }
  for (i = 0u; i < sizeof(k_colors) / sizeof(k_colors[0]); ++i) {
    if (cs_eq_ci(s, len, k_colors[i].name)) {
      if (cs_eq_ci(s, len, "inherit")) return 0;
      *argb_out = k_colors[i].argb;
      return 1;
    }
  }
  return 0;
}

static int cs_parse_len(const char *s, size_t len, uint32_t base_fs,
                        uint32_t vp_w, uint32_t vp_h, struct capy_len *out) {
  size_t p = 0u;
  int32_t v = 0;
  cs_trim(&s, &len);
  if (len == 0u) return 0;
  if (cs_eq_ci(s, len, "auto")) { out->unit = CAPY_LEN_AUTO; out->value = 0; return 1; }
  if (cs_eq_ci(s, len, "none")) { out->unit = CAPY_LEN_NONE; out->value = 0; return 1; }
  if (!cs_parse_fp100(s, len, &p, &v)) return 0;
  while (p < len && cs_is_space(s[p])) p++;
  if (p == len || cs_eq_ci(s + p, len - p, "px")) {
    out->unit = CAPY_LEN_PX;
    out->value = v;
    return 1;
  }
  if (cs_eq_ci(s + p, len - p, "%")) {
    out->unit = CAPY_LEN_PCT;
    out->value = v;
    return 1;
  }
  if (cs_eq_ci(s + p, len - p, "fr")) {
    out->unit = CAPY_LEN_FR;
    out->value = v > 0 ? v : 100;
    return 1;
  }
  if (cs_eq_ci(s + p, len - p, "em")) {
    out->unit = CAPY_LEN_PX;
    out->value = (v * (int32_t)(base_fs ? base_fs : 14u));
    return 1;
  }
  if (cs_eq_ci(s + p, len - p, "rem")) {
    out->unit = CAPY_LEN_PX;
    out->value = v * 14;
    return 1;
  }
  if (cs_eq_ci(s + p, len - p, "vw")) {
    out->unit = CAPY_LEN_PX;
    out->value = (v * (int32_t)vp_w) / 100;
    return 1;
  }
  if (cs_eq_ci(s + p, len - p, "vh")) {
    out->unit = CAPY_LEN_PX;
    out->value = (v * (int32_t)vp_h) / 100;
    return 1;
  }
  out->unit = CAPY_LEN_PX;
  out->value = v;
  return 1;
}

static int32_t cs_len_to_px(struct capy_len l) {
  return (l.unit == CAPY_LEN_PX) ? (l.value / 100) : 0;
}

/* ---- CSS3 selector matching -------------------------------------------- */

static int cs_match_attr(const struct capy_dom_doc *dom,
                         const struct capy_dom_node *nd,
                         const char *expr, size_t elen) {
  size_t i = 0u, ns, ne, vs, ve;
  char op = 0;
  cs_trim(&expr, &elen);
  ns = i;
  while (i < elen && cs_is_ident(expr[i])) i++;
  ne = i;
  if (ne == ns) return 0;
  while (i < elen && cs_is_space(expr[i])) i++;
  if (i == elen) {
    char name[48];
    size_t k, off, vl;
    if (ne - ns >= sizeof(name)) return 0;
    for (k = 0u; k < ne - ns; ++k) name[k] = cs_lower(expr[ns + k]);
    name[k] = '\0';
    return capy_dom_find_attr(dom, nd, name, &off, &vl);
  }
  if (expr[i] == '=') { op = '='; i++; }
  else if (i + 1u < elen && expr[i + 1u] == '=' &&
           (expr[i] == '^' || expr[i] == '*' || expr[i] == '$' || expr[i] == '~')) {
    op = expr[i];
    i += 2u;
  } else {
    return 0;
  }
  while (i < elen && cs_is_space(expr[i])) i++;
  if (i < elen && (expr[i] == '"' || expr[i] == '\'')) {
    char q = expr[i++];
    vs = i;
    while (i < elen && expr[i] != q) i++;
    ve = i;
  } else {
    vs = i;
    while (i < elen && !cs_is_space(expr[i])) i++;
    ve = i;
  }
  {
    char name[48];
    size_t k, off = 0u, vl = 0u;
    const char *val;
    size_t qlen = ve - vs;
    if (ne - ns >= sizeof(name)) return 0;
    for (k = 0u; k < ne - ns; ++k) name[k] = cs_lower(expr[ns + k]);
    name[k] = '\0';
    if (!capy_dom_find_attr(dom, nd, name, &off, &vl)) return 0;
    val = dom->strings + off;
    if (op == '=') return cs_eq_exact(val, vl, expr + vs, qlen);
    if (op == '^') return vl >= qlen && memcmp(val, expr + vs, qlen) == 0;
    if (op == '$') return vl >= qlen && memcmp(val + vl - qlen, expr + vs, qlen) == 0;
    if (op == '*') {
      size_t j;
      if (qlen == 0u) return 1;
      for (j = 0u; j + qlen <= vl; ++j) {
        if (memcmp(val + j, expr + vs, qlen) == 0) return 1;
      }
      return 0;
    }
    if (op == '~') {
      size_t p = 0u, st = 0u;
      for (;;) {
        int sp = (p >= vl) || cs_is_space(val[p]);
        if (sp) {
          if (p > st && cs_eq_exact(val + st, p - st, expr + vs, qlen)) return 1;
          st = p + 1u;
        }
        if (p >= vl) break;
        p++;
      }
      return 0;
    }
  }
  return 0;
}

static size_t cs_elem_index_in_parent(const struct capy_dom_doc *dom,
                                      size_t node_idx, size_t *total_out) {
  const struct capy_dom_node *nd = &dom->nodes[node_idx];
  size_t parent = nd->parent, c, pos = 0u, idx = 0u;
  if (parent == CAPY_DOM_NONE || parent >= dom->node_count) {
    if (total_out) *total_out = 1u;
    return 1u;
  }
  c = dom->nodes[parent].first_child;
  while (c != CAPY_DOM_NONE && c < dom->node_count) {
    if (dom->nodes[c].type == CAPY_DOM_ELEMENT) {
      pos++;
      if (c == node_idx) idx = pos;
    }
    c = dom->nodes[c].next_sibling;
  }
  if (total_out) *total_out = pos;
  return idx;
}

static int cs_match_compound(const struct capy_dom_doc *dom, size_t node_idx,
                             const char *s, size_t len) {
  const struct capy_dom_node *nd;
  size_t i = 0u;
  if (node_idx >= dom->node_count) return 0;
  nd = &dom->nodes[node_idx];
  if (nd->type != CAPY_DOM_ELEMENT) return 0;
  cs_trim(&s, &len);
  if (len == 0u) return 0;

  while (i < len) {
    char c = s[i];
    if (c == '*') {
      i++;
    } else if (c == '#') {
      size_t st = ++i, off = 0u, vl = 0u;
      while (i < len && cs_is_ident(s[i])) i++;
      if (i == st || !capy_dom_find_attr(dom, nd, "id", &off, &vl)) return 0;
      if (!cs_eq_exact(dom->strings + off, vl, s + st, i - st)) return 0;
    } else if (c == '.') {
      size_t st = ++i, off = 0u, vl = 0u, p = 0u, ws = 0u;
      const char *cls;
      int found = 0;
      while (i < len && cs_is_ident(s[i])) i++;
      if (i == st || !capy_dom_find_attr(dom, nd, "class", &off, &vl)) return 0;
      cls = dom->strings + off;
      for (;;) {
        int sp = (p >= vl) || cs_is_space(cls[p]);
        if (sp) {
          if (p > ws && cs_eq_exact(cls + ws, p - ws, s + st, i - st)) {
            found = 1;
            break;
          }
          ws = p + 1u;
        }
        if (p >= vl) break;
        p++;
      }
      if (!found) return 0;
    } else if (c == '[') {
      size_t st = ++i;
      while (i < len && s[i] != ']') i++;
      if (i >= len || !cs_match_attr(dom, nd, s + st, i - st)) return 0;
      i++;
    } else if (c == ':') {
      size_t st = ++i, ps = 0u, pe = 0u;
      if (i < len && s[i] == ':') { i++; st = i; }
      while (i < len && cs_is_ident(s[i])) i++;
      if (i < len && s[i] == '(') {
        int depth = 1;
        ps = ++i;
        while (i < len && depth > 0) {
          if (s[i] == '(') depth++;
          else if (s[i] == ')') depth--;
          if (depth > 0) i++;
        }
        pe = i;
        if (i < len && s[i] == ')') i++;
      }
      if (cs_eq_ci(s + st, (ps ? ps - 1u : i) - st, "first-child")) {
        size_t tot = 0u;
        if (cs_elem_index_in_parent(dom, node_idx, &tot) != 1u) return 0;
      } else if (cs_eq_ci(s + st, (ps ? ps - 1u : i) - st, "last-child")) {
        size_t tot = 0u;
        if (cs_elem_index_in_parent(dom, node_idx, &tot) != tot) return 0;
      } else if (cs_eq_ci(s + st, (ps ? ps - 1u : i) - st, "root")) {
        if (!cs_eq_ci(nd->name, strlen(nd->name), "html")) return 0;
      } else if (cs_eq_ci(s + st, (ps ? ps - 1u : i) - st, "not") && ps) {
        if (cs_match_compound(dom, node_idx, s + ps, pe - ps)) return 0;
      } else if (cs_eq_ci(s + st, (ps ? ps - 1u : i) - st, "nth-child") && ps) {
        size_t tot = 0u, idx = cs_elem_index_in_parent(dom, node_idx, &tot);
        const char *arg = s + ps;
        size_t alen = pe - ps;
        cs_trim(&arg, &alen);
        if (cs_eq_ci(arg, alen, "odd")) { if ((idx & 1u) == 0u) return 0; }
        else if (cs_eq_ci(arg, alen, "even")) { if ((idx & 1u) != 0u) return 0; }
        else {
          size_t ap = 0u;
          int32_t n = 0;
          if (!cs_parse_int(arg, alen, &ap, &n) || (size_t)n != idx) return 0;
        }
      } else {
        /* Dynamic pseudo-classes (:hover, :focus, :before, :after) don't match static. */
        return 0;
      }
    } else if (cs_is_ident(c)) {
      size_t st = i;
      while (i < len && cs_is_ident(s[i])) i++;
      if (!cs_eq_ci(s + st, i - st, nd->name)) return 0;
    } else {
      return 0;
    }
  }
  return 1;
}

static size_t cs_prev_elem_sibling(const struct capy_dom_doc *dom,
                                  size_t node_idx) {
  size_t parent = dom->nodes[node_idx].parent;
  size_t c, prev = CAPY_DOM_NONE;
  if (parent == CAPY_DOM_NONE || parent >= dom->node_count) return CAPY_DOM_NONE;
  c = dom->nodes[parent].first_child;
  while (c != CAPY_DOM_NONE && c < dom->node_count) {
    if (c == node_idx) return prev;
    if (dom->nodes[c].type == CAPY_DOM_ELEMENT) prev = c;
    c = dom->nodes[c].next_sibling;
  }
  return CAPY_DOM_NONE;
}

struct sel_part {
  const char *ptr;
  size_t len;
  char comb; /* 0 = rightmost, ' ' = desc, '>' = child, '+' = adj, '~' = sib */
};

static size_t cs_split_selector(const char *sel, size_t len,
                                struct sel_part *parts, size_t max_parts) {
  size_t n = 0u, i = 0u;
  char pending_comb = 0;
  cs_trim(&sel, &len);
  while (i < len && n < max_parts) {
    size_t st;
    int bracket = 0, paren = 0;
    while (i < len && cs_is_space(sel[i])) {
      if (pending_comb == 0 && n > 0u) pending_comb = ' ';
      i++;
    }
    if (i >= len) break;
    if (sel[i] == '>' || sel[i] == '+' || sel[i] == '~') {
      pending_comb = sel[i++];
      while (i < len && cs_is_space(sel[i])) i++;
      continue;
    }
    st = i;
    while (i < len) {
      char c = sel[i];
      if (c == '[') bracket++;
      else if (c == ']' && bracket > 0) bracket--;
      else if (c == '(') paren++;
      else if (c == ')' && paren > 0) paren--;
      else if (bracket == 0 && paren == 0 &&
               (cs_is_space(c) || c == '>' || c == '+' || c == '~'))
        break;
      i++;
    }
    if (i > st) {
      parts[n].ptr = sel + st;
      parts[n].len = i - st;
      parts[n].comb = (n == 0u) ? 0 : (pending_comb ? pending_comb : ' ');
      n++;
      pending_comb = 0;
    }
  }
  return n;
}

static int cs_match_parts(const struct capy_dom_doc *dom, size_t node_idx,
                          const struct sel_part *parts, int idx) {
  char comb;
  if (idx < 0) return 1;
  if (!cs_match_compound(dom, node_idx, parts[idx].ptr, parts[idx].len))
    return 0;
  if (idx == 0) return 1;
  comb = parts[idx].comb;
  if (comb == '>') {
    size_t p = dom->nodes[node_idx].parent;
    if (p == CAPY_DOM_NONE || dom->nodes[p].type != CAPY_DOM_ELEMENT) return 0;
    return cs_match_parts(dom, p, parts, idx - 1);
  }
  if (comb == ' ') {
    size_t p = dom->nodes[node_idx].parent;
    while (p != CAPY_DOM_NONE && p < dom->node_count) {
      if (dom->nodes[p].type == CAPY_DOM_ELEMENT &&
          cs_match_parts(dom, p, parts, idx - 1))
        return 1;
      p = dom->nodes[p].parent;
    }
    return 0;
  }
  if (comb == '+') {
    size_t prev = cs_prev_elem_sibling(dom, node_idx);
    if (prev == CAPY_DOM_NONE) return 0;
    return cs_match_parts(dom, prev, parts, idx - 1);
  }
  if (comb == '~') {
    size_t prev = cs_prev_elem_sibling(dom, node_idx);
    while (prev != CAPY_DOM_NONE) {
      if (cs_match_parts(dom, prev, parts, idx - 1)) return 1;
      prev = cs_prev_elem_sibling(dom, prev);
    }
    return 0;
  }
  return 0;
}

int capy_style_match_selector(const struct capy_dom_doc *dom, size_t node_idx,
                              const char *sel, size_t sel_len) {
  size_t st = 0u, i;
  if (!dom || !sel || sel_len == 0u || node_idx >= dom->node_count) return 0;
  if (dom->nodes[node_idx].type != CAPY_DOM_ELEMENT) return 0;
  for (i = 0u; i <= sel_len; ++i) {
    if (i == sel_len || sel[i] == ',') {
      struct sel_part parts[CAPY_STYLE_MAX_SEL_PARTS];
      size_t n = cs_split_selector(sel + st, i - st, parts,
                                   CAPY_STYLE_MAX_SEL_PARTS);
      if (n > 0u && cs_match_parts(dom, node_idx, parts, (int)n - 1)) return 1;
      st = i + 1u;
    }
  }
  return 0;
}

static void cs_query_walk(const struct capy_dom_doc *dom, size_t idx,
                          const char *sel, size_t sel_len, size_t *out,
                          size_t max_out, size_t *count, int skip_self) {
  size_t c;
  if (idx >= dom->node_count || *count >= max_out) return;
  if (!skip_self && dom->nodes[idx].type == CAPY_DOM_ELEMENT &&
      capy_style_match_selector(dom, idx, sel, sel_len)) {
    out[(*count)++] = idx;
    if (*count >= max_out) return;
  }
  c = dom->nodes[idx].first_child;
  while (c != CAPY_DOM_NONE && c < dom->node_count && *count < max_out) {
    cs_query_walk(dom, c, sel, sel_len, out, max_out, count, 0);
    c = dom->nodes[c].next_sibling;
  }
}

size_t capy_style_query_all(const struct capy_dom_doc *dom, size_t scope_root,
                            const char *sel, size_t sel_len, size_t *out_nodes,
                            size_t max_out) {
  size_t cnt = 0u;
  if (!dom || !sel || !out_nodes || max_out == 0u || dom->node_count == 0u)
    return 0u;
  if (scope_root == CAPY_DOM_NONE) scope_root = dom->root;
  cs_query_walk(dom, scope_root, sel, sel_len, out_nodes, max_out, &cnt, 1);
  return cnt;
}

size_t capy_style_query_one(const struct capy_dom_doc *dom, size_t scope_root,
                            const char *sel, size_t sel_len) {
  size_t hit = CAPY_DOM_NONE;
  if (capy_style_query_all(dom, scope_root, sel, sel_len, &hit, 1u) > 0u)
    return hit;
  return CAPY_DOM_NONE;
}

static uint32_t cs_calc_specificity(const char *sel, size_t len) {
  uint32_t ids = 0u, cls = 0u, tags = 0u;
  size_t i = 0u;
  while (i < len) {
    char c = sel[i];
    if (c == '#') { ids++; i++; while (i < len && cs_is_ident(sel[i])) i++; }
    else if (c == '.') { cls++; i++; while (i < len && cs_is_ident(sel[i])) i++; }
    else if (c == '[') { cls++; while (i < len && sel[i] != ']') i++; if (i < len) i++; }
    else if (c == ':') {
      cls++; i++; if (i < len && sel[i] == ':') i++;
      while (i < len && cs_is_ident(sel[i])) i++;
    } else if (cs_is_ident(c)) {
      tags++; while (i < len && cs_is_ident(sel[i])) i++;
    } else {
      i++;
    }
  }
  return ids * 10000u + cls * 100u + tags;
}

/* ---- @media evaluator -------------------------------------------------- */

static int cs_eval_media(const struct capy_style_sheet *sh, const char *q,
                         size_t qlen) {
  size_t i = 0u;
  cs_trim(&q, &qlen);
  if (qlen == 0u) return 1;
  while (i < qlen) {
    size_t st, en;
    if (q[i] == '(') {
      st = ++i;
      while (i < qlen && q[i] != ')') i++;
      en = i;
      if (i < qlen) i++;
      {
        const char *expr = q + st;
        size_t elen = en - st, col = 0u;
        while (col < elen && expr[col] != ':') col++;
        if (col < elen) {
          const char *k = expr, *v = expr + col + 1u;
          size_t kl = col, vl = elen - col - 1u;
          struct capy_len lv;
          cs_trim(&k, &kl);
          cs_trim(&v, &vl);
          if (cs_eq_ci(k, kl, "min-width") &&
              cs_parse_len(v, vl, 14u, sh->viewport_w, sh->viewport_h, &lv)) {
            if ((int32_t)sh->viewport_w < cs_len_to_px(lv)) return 0;
          } else if (cs_eq_ci(k, kl, "max-width") &&
                     cs_parse_len(v, vl, 14u, sh->viewport_w, sh->viewport_h, &lv)) {
            if ((int32_t)sh->viewport_w > cs_len_to_px(lv)) return 0;
          } else if (cs_eq_ci(k, kl, "prefers-color-scheme")) {
            int want_dark = cs_eq_ci(v, vl, "dark");
            if (want_dark != sh->prefers_dark) return 0;
          }
        }
      }
    } else if (cs_is_ident(q[i])) {
      st = i;
      while (i < qlen && cs_is_ident(q[i])) i++;
      if (cs_eq_ci(q + st, i - st, "print")) return 0;
    } else {
      i++;
    }
  }
  return 1;
}

/* ---- Stylesheet parser ------------------------------------------------- */

void capy_style_sheet_init(struct capy_style_sheet *sheet, uint32_t vp_w,
                           uint32_t vp_h, int prefers_dark) {
  if (!sheet) return;
  memset(sheet, 0, sizeof(*sheet));
  sheet->viewport_w = vp_w ? vp_w : 1024u;
  sheet->viewport_h = vp_h ? vp_h : 640u;
  sheet->prefers_dark = prefers_dark ? 1 : 0;
}

static void cs_set_var(struct capy_style_sheet *sh, const char *name,
                       size_t nlen, const char *val, size_t vlen) {
  size_t i, k;
  for (i = 0u; i < sh->var_count; ++i) {
    if (cs_eq_exact(sh->vars[i].name, strlen(sh->vars[i].name), name, nlen)) {
      for (k = 0u; k < vlen && k + 1u < sizeof(sh->vars[i].value); ++k)
        sh->vars[i].value[k] = val[k];
      sh->vars[i].value[k] = '\0';
      return;
    }
  }
  if (sh->var_count < CAPY_STYLE_MAX_VARS && nlen < sizeof(sh->vars[0].name)) {
    struct capy_style_var *v = &sh->vars[sh->var_count++];
    for (k = 0u; k < nlen; ++k) v->name[k] = name[k];
    v->name[k] = '\0';
    for (k = 0u; k < vlen && k + 1u < sizeof(v->value); ++k) v->value[k] = val[k];
    v->value[k] = '\0';
  }
}

static const char *cs_get_var(const struct capy_style_sheet *sh,
                              const char *name, size_t nlen) {
  size_t i;
  if (!sh) return NULL;
  for (i = 0u; i < sh->var_count; ++i) {
    if (cs_eq_exact(sh->vars[i].name, strlen(sh->vars[i].name), name, nlen))
      return sh->vars[i].value;
  }
  return NULL;
}

static size_t cs_skip_ws_cmt(const char *s, size_t len, size_t p) {
  while (p < len) {
    if (cs_is_space(s[p])) { p++; continue; }
    if (s[p] == '/' && p + 1u < len && s[p + 1u] == '*') {
      p += 2u;
      while (p + 1u < len && !(s[p] == '*' && s[p + 1u] == '/')) p++;
      p = (p + 1u < len) ? (p + 2u) : len;
      continue;
    }
    break;
  }
  return p;
}

static size_t cs_parse_decls(struct capy_style_sheet *sh, const char *s,
                             size_t len, size_t p, size_t *out_start,
                             size_t *out_count) {
  *out_start = sh->decl_count;
  while (p < len) {
    size_t ns, ne, vs, ve;
    int imp = 0;
    p = cs_skip_ws_cmt(s, len, p);
    if (p >= len) break;
    if (s[p] == '}') { p++; break; }
    ns = p;
    while (p < len && s[p] != ':' && s[p] != ';' && s[p] != '}') p++;
    ne = p;
    if (p >= len || s[p] != ':') {
      while (p < len && s[p] != ';' && s[p] != '}') p++;
      if (p < len && s[p] == ';') p++;
      continue;
    }
    p++; /* ':' */
    vs = p;
    {
      int paren = 0;
      while (p < len) {
        if (s[p] == '(') paren++;
        else if (s[p] == ')' && paren > 0) paren--;
        else if (paren == 0 && (s[p] == ';' || s[p] == '}')) break;
        p++;
      }
    }
    ve = p;
    {
      const char *np = s + ns, *vp = s + vs;
      size_t nl = ne - ns, vl = ve - vs;
      cs_trim(&np, &nl);
      cs_trim(&vp, &vl);
      if (vl >= 10u && cs_eq_ci(vp + vl - 10u, 10u, "!important")) {
        imp = 1;
        vl -= 10u;
        cs_trim(&vp, &vl);
      }
      if (nl >= 2u && np[0] == '-' && np[1] == '-' && vl > 0u) {
        cs_set_var(sh, np, nl, vp, vl);
      } else if (nl > 0u && vl > 0u && sh->decl_count < CAPY_STYLE_MAX_DECLS) {
        struct capy_style_decl *d = &sh->decls[sh->decl_count++];
        (void)cs_intern(sh, np, nl, 1, &d->prop_off, &d->prop_len);
        (void)cs_intern(sh, vp, vl, 0, &d->val_off, &d->val_len);
        d->important = imp;
      }
    }
    if (p < len && s[p] == ';') p++;
  }
  *out_count = sh->decl_count - *out_start;
  return p;
}

static size_t cs_parse_range(struct capy_style_sheet *sh, const char *s,
                             size_t len, size_t p) {
  while (p < len) {
    size_t st;
    p = cs_skip_ws_cmt(s, len, p);
    if (p >= len) break;
    if (s[p] == '}') { p++; break; }
    if (s[p] == '@') {
      size_t kw_s = ++p, kw_e, q_s, q_e;
      while (p < len && cs_is_ident(s[p])) p++;
      kw_e = p;
      q_s = p;
      while (p < len && s[p] != '{' && s[p] != ';') p++;
      q_e = p;
      if (p < len && s[p] == ';') { p++; continue; }
      if (p < len && s[p] == '{') {
        size_t body_s = ++p, body_e, depth = 1;
        while (p < len && depth > 0) {
          if (s[p] == '{') depth++;
          else if (s[p] == '}') depth--;
          if (depth > 0) p++;
        }
        body_e = p;
        if (p < len && s[p] == '}') p++;
        if (cs_eq_ci(s + kw_s, kw_e - kw_s, "media") &&
            cs_eval_media(sh, s + q_s, q_e - q_s)) {
          (void)cs_parse_range(sh, s, body_e, body_s);
        }
      }
      continue;
    }
    st = p;
    while (p < len && s[p] != '{' && s[p] != '}') p++;
    if (p >= len || s[p] != '{') {
      if (p < len) p++;
      continue;
    }
    {
      const char *sel_list = s + st;
      size_t sel_list_len = p - st;
      size_t ds = 0u, dc = 0u;
      p++; /* '{' */
      p = cs_parse_decls(sh, s, len, p, &ds, &dc);
      if (dc > 0u) {
        size_t a = 0u, i;
        for (i = 0u; i <= sel_list_len; ++i) {
          if (i == sel_list_len || sel_list[i] == ',') {
            const char *one = sel_list + a;
            size_t ol = i - a;
            cs_trim(&one, &ol);
            if (ol > 0u && sh->rule_count < CAPY_STYLE_MAX_RULES) {
              struct capy_style_rule *r = &sh->rules[sh->rule_count++];
              (void)cs_intern(sh, one, ol, 0, &r->sel_off, &r->sel_len);
              r->specificity = cs_calc_specificity(one, ol);
              r->decl_start = ds;
              r->decl_count = dc;
              r->order = (uint32_t)sh->rule_count;
            }
            a = i + 1u;
          }
        }
      }
    }
  }
  return p;
}

int capy_style_parse(struct capy_style_sheet *sheet, const char *css,
                     size_t css_len) {
  if (!sheet || !css || css_len == 0u) return 0;
  (void)cs_parse_range(sheet, css, css_len, 0u);
  return 1;
}

/* ---- Property application ---------------------------------------------- */

static size_t cs_split_tokens(const char *s, size_t len,
                              const char *tok_p[16], size_t tok_l[16]) {
  size_t cnt = 0u, i = 0u;
  while (i < len && cnt < 16u) {
    int paren = 0;
    size_t st;
    while (i < len && (cs_is_space(s[i]) || s[i] == ',')) i++;
    if (i >= len) break;
    st = i;
    while (i < len) {
      if (s[i] == '(') paren++;
      else if (s[i] == ')' && paren > 0) paren--;
      else if (paren == 0 && (cs_is_space(s[i]) || s[i] == ',')) break;
      i++;
    }
    if (i > st) { tok_p[cnt] = s + st; tok_l[cnt] = i - st; cnt++; }
  }
  return cnt;
}

static void cs_resolve_vars(const struct capy_style_sheet *sh, const char *in,
                            size_t ilen, char *out, size_t ocap,
                            size_t *olen_out) {
  size_t i = 0u, o = 0u;
  while (i < ilen && o + 1u < ocap) {
    if (i + 4u < ilen && in[i] == 'v' && in[i + 1u] == 'a' &&
        in[i + 2u] == 'r' && in[i + 3u] == '(') {
      size_t p = i + 4u, ns, ne, fs = 0u, fe = 0u;
      int has_fb = 0;
      const char *val;
      while (p < ilen && cs_is_space(in[p])) p++;
      ns = p;
      while (p < ilen && in[p] != ',' && in[p] != ')' && !cs_is_space(in[p])) p++;
      ne = p;
      while (p < ilen && in[p] != ',' && in[p] != ')') p++;
      if (p < ilen && in[p] == ',') {
        fs = ++p;
        while (p < ilen && in[p] != ')') p++;
        fe = p;
        has_fb = 1;
      }
      if (p < ilen && in[p] == ')') p++;
      val = cs_get_var(sh, in + ns, ne - ns);
      if (val && val[0]) {
        size_t k = 0u;
        while (val[k] && o + 1u < ocap) out[o++] = val[k++];
      } else if (has_fb) {
        const char *fp = in + fs;
        size_t fl = fe - fs, k;
        cs_trim(&fp, &fl);
        for (k = 0u; k < fl && o + 1u < ocap; ++k) out[o++] = fp[k];
      }
      i = p;
    } else {
      out[o++] = in[i++];
    }
  }
  out[o] = '\0';
  *olen_out = o;
}

static void cs_parse_box4(const char *val, size_t vlen, uint32_t fs,
                          uint32_t vw, uint32_t vh, int32_t out[4],
                          int out_auto[4]) {
  const char *tp[16];
  size_t tl[16], n = cs_split_tokens(val, vlen, tp, tl);
  int32_t v[4] = {0, 0, 0, 0};
  int au[4] = {0, 0, 0, 0};
  size_t i;
  for (i = 0u; i < n && i < 4u; ++i) {
    struct capy_len l;
    if (cs_parse_len(tp[i], tl[i], fs, vw, vh, &l)) {
      if (l.unit == CAPY_LEN_AUTO) au[i] = 1;
      else v[i] = cs_len_to_px(l);
    }
  }
  if (n == 1u) {
    for (i = 0u; i < 4u; ++i) { out[i] = v[0]; if (out_auto) out_auto[i] = au[0]; }
  } else if (n == 2u) {
    out[0] = out[2] = v[0]; out[1] = out[3] = v[1];
    if (out_auto) { out_auto[0] = out_auto[2] = au[0]; out_auto[1] = out_auto[3] = au[1]; }
  } else if (n == 3u) {
    out[0] = v[0]; out[1] = out[3] = v[1]; out[2] = v[2];
    if (out_auto) { out_auto[0] = au[0]; out_auto[1] = out_auto[3] = au[1]; out_auto[2] = au[2]; }
  } else if (n >= 4u) {
    for (i = 0u; i < 4u; ++i) { out[i] = v[i]; if (out_auto) out_auto[i] = au[i]; }
  }
}

static void cs_parse_gradient(const char *s, size_t len,
                              struct capy_style_computed *st) {
  size_t p = 0u, arg_s, arg_e;
  const char *tp[16];
  size_t tl[16], n, i;
  uint32_t cols[3] = {0u, 0u, 0u};
  int nc = 0;
  int32_t angle = 180;
  while (p < len && s[p] != '(') p++;
  if (p >= len) return;
  arg_s = ++p;
  arg_e = len;
  while (arg_e > arg_s && s[arg_e - 1u] != ')') arg_e--;
  if (arg_e > arg_s) arg_e--;
  n = cs_split_tokens(s + arg_s, arg_e - arg_s, tp, tl);
  for (i = 0u; i < n; ++i) {
    if (i == 0u && tl[i] > 3u && cs_eq_ci(tp[i] + tl[i] - 3u, 3u, "deg")) {
      size_t dp = 0u;
      (void)cs_parse_int(tp[i], tl[i], &dp, &angle);
      continue;
    }
    if (nc < 3 && capy_style_parse_color(tp[i], tl[i], &cols[nc])) {
      nc++;
    }
  }
  if (nc >= 2) {
    st->has_gradient = 1;
    st->grad_angle_deg = angle;
    st->grad_c0 = cols[0];
    st->grad_c1 = cols[1];
    st->grad_c2 = (nc >= 3) ? cols[2] : cols[1];
    st->grad_stops = nc;
  }
}

static void cs_apply_decl(const struct capy_style_sheet *sh,
                          struct capy_style_computed *st, const char *prop,
                          size_t plen, const char *raw_val, size_t rlen,
                          uint32_t vp_w, uint32_t vp_h) {
  char vbuf[256];
  const char *val = raw_val;
  size_t vlen = rlen;
  uint32_t col;
  struct capy_len lv;
  if (rlen >= 4u && cs_find_substr(raw_val, rlen, "var(") != NULL) {
    cs_resolve_vars(sh, raw_val, rlen, vbuf, sizeof(vbuf), &vlen);
    val = vbuf;
  }
  cs_trim(&val, &vlen);
  if (vlen == 0u) return;

  if (cs_eq_ci(prop, plen, "display")) {
    if (cs_eq_ci(val, vlen, "none")) st->display = CAPY_DISP_NONE;
    else if (cs_eq_ci(val, vlen, "block")) st->display = CAPY_DISP_BLOCK;
    else if (cs_eq_ci(val, vlen, "inline")) st->display = CAPY_DISP_INLINE;
    else if (cs_eq_ci(val, vlen, "inline-block")) st->display = CAPY_DISP_INLINE_BLOCK;
    else if (cs_eq_ci(val, vlen, "flex")) st->display = CAPY_DISP_FLEX;
    else if (cs_eq_ci(val, vlen, "inline-flex")) st->display = CAPY_DISP_INLINE_FLEX;
    else if (cs_eq_ci(val, vlen, "grid")) st->display = CAPY_DISP_GRID;
    else if (cs_eq_ci(val, vlen, "table")) st->display = CAPY_DISP_TABLE;
    else if (cs_eq_ci(val, vlen, "table-row")) st->display = CAPY_DISP_TABLE_ROW;
    else if (cs_eq_ci(val, vlen, "table-cell")) st->display = CAPY_DISP_TABLE_CELL;
    else if (cs_eq_ci(val, vlen, "list-item")) st->display = CAPY_DISP_LIST_ITEM;
  } else if (cs_eq_ci(prop, plen, "position")) {
    if (cs_eq_ci(val, vlen, "relative")) st->position = CAPY_POS_RELATIVE;
    else if (cs_eq_ci(val, vlen, "absolute")) st->position = CAPY_POS_ABSOLUTE;
    else if (cs_eq_ci(val, vlen, "fixed")) st->position = CAPY_POS_FIXED;
    else st->position = CAPY_POS_STATIC;
  } else if (cs_eq_ci(prop, plen, "box-sizing")) {
    st->border_box = cs_eq_ci(val, vlen, "border-box");
  } else if (cs_eq_ci(prop, plen, "visibility")) {
    st->visibility_hidden = cs_eq_ci(val, vlen, "hidden");
  } else if (cs_eq_ci(prop, plen, "overflow")) {
    st->overflow_hidden = cs_eq_ci(val, vlen, "hidden");
  } else if (cs_eq_ci(prop, plen, "color")) {
    if (capy_style_parse_color(val, vlen, &col)) st->color = col;
  } else if (cs_eq_ci(prop, plen, "background-color")) {
    if (capy_style_parse_color(val, vlen, &col)) { st->bg_color = col; st->has_gradient = 0; }
  } else if (cs_eq_ci(prop, plen, "background") ||
             cs_eq_ci(prop, plen, "background-image")) {
    const char *lg = cs_find_substr(val, vlen, "linear-gradient(");
    if (lg != NULL) {
      cs_parse_gradient(lg, vlen - (size_t)(lg - val), st);
    } else if (capy_style_parse_color(val, vlen, &col)) {
      st->bg_color = col;
      st->has_gradient = 0;
    } else if (cs_eq_ci(val, vlen, "none")) {
      st->bg_color = 0u;
      st->has_gradient = 0;
    }
  } else if (cs_eq_ci(prop, plen, "margin")) {
    cs_parse_box4(val, vlen, st->font_size, vp_w, vp_h, st->margin, st->margin_auto);
  } else if (cs_eq_ci(prop, plen, "margin-top") &&
             cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->margin[0] = cs_len_to_px(lv); st->margin_auto[0] = (lv.unit == CAPY_LEN_AUTO);
  } else if (cs_eq_ci(prop, plen, "margin-right") &&
             cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->margin[1] = cs_len_to_px(lv); st->margin_auto[1] = (lv.unit == CAPY_LEN_AUTO);
  } else if (cs_eq_ci(prop, plen, "margin-bottom") &&
             cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->margin[2] = cs_len_to_px(lv); st->margin_auto[2] = (lv.unit == CAPY_LEN_AUTO);
  } else if (cs_eq_ci(prop, plen, "margin-left") &&
             cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->margin[3] = cs_len_to_px(lv); st->margin_auto[3] = (lv.unit == CAPY_LEN_AUTO);
  } else if (cs_eq_ci(prop, plen, "padding")) {
    cs_parse_box4(val, vlen, st->font_size, vp_w, vp_h, st->padding, NULL);
  } else if (cs_eq_ci(prop, plen, "padding-top") &&
             cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->padding[0] = cs_len_to_px(lv);
  } else if (cs_eq_ci(prop, plen, "padding-right") &&
             cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->padding[1] = cs_len_to_px(lv);
  } else if (cs_eq_ci(prop, plen, "padding-bottom") &&
             cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->padding[2] = cs_len_to_px(lv);
  } else if (cs_eq_ci(prop, plen, "padding-left") &&
             cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->padding[3] = cs_len_to_px(lv);
  } else if (cs_eq_ci(prop, plen, "border") ||
             cs_eq_ci(prop, plen, "border-top") ||
             cs_eq_ci(prop, plen, "border-right") ||
             cs_eq_ci(prop, plen, "border-bottom") ||
             cs_eq_ci(prop, plen, "border-left")) {
    int side = -1;
    if (plen == 10u) side = 0;
    else if (plen == 12u) side = 1;
    else if (plen == 13u) side = 2;
    else if (plen == 11u) side = 3;
    if (cs_eq_ci(val, vlen, "none") || cs_eq_ci(val, vlen, "0")) {
      int k;
      for (k = 0; k < 4; ++k) if (side < 0 || side == k) st->border_w[k] = 0;
    } else {
      const char *tp[16];
      size_t tl[16], n = cs_split_tokens(val, vlen, tp, tl), i;
      int32_t bw = 1;
      uint32_t bc = 0xFFCBD5E1u;
      for (i = 0u; i < n; ++i) {
        if (cs_parse_len(tp[i], tl[i], st->font_size, vp_w, vp_h, &lv))
          bw = cs_len_to_px(lv);
        else if (capy_style_parse_color(tp[i], tl[i], &col))
          bc = col;
      }
      for (i = 0u; i < 4u; ++i) {
        if (side < 0 || side == (int)i) {
          st->border_w[i] = bw;
          st->border_color[i] = bc;
        }
      }
    }
  } else if (cs_eq_ci(prop, plen, "border-color")) {
    if (capy_style_parse_color(val, vlen, &col)) {
      int k; for (k = 0; k < 4; ++k) st->border_color[k] = col;
    }
  } else if (cs_eq_ci(prop, plen, "border-radius")) {
    if (cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
      int32_t r = cs_len_to_px(lv);
      st->border_radius = r > 0 ? r : 0;
    }
  } else if (cs_eq_ci(prop, plen, "box-shadow")) {
    if (cs_eq_ci(val, vlen, "none")) {
      st->has_shadow = 0;
    } else {
      const char *tp[16];
      size_t tl[16], n = cs_split_tokens(val, vlen, tp, tl), i;
      int li = 0;
      st->has_shadow = 1;
      st->shadow_x = 0; st->shadow_y = 4; st->shadow_blur = 10;
      st->shadow_color = 0x18000000u;
      for (i = 0u; i < n; ++i) {
        if (capy_style_parse_color(tp[i], tl[i], &col)) st->shadow_color = col;
        else if (cs_parse_len(tp[i], tl[i], st->font_size, vp_w, vp_h, &lv)) {
          if (li == 0) st->shadow_x = cs_len_to_px(lv);
          else if (li == 1) st->shadow_y = cs_len_to_px(lv);
          else if (li == 2) st->shadow_blur = cs_len_to_px(lv);
          li++;
        }
      }
    }
  } else if (cs_eq_ci(prop, plen, "opacity")) {
    size_t p = 0u;
    int32_t v = 100;
    if (cs_parse_fp100(val, vlen, &p, &v)) {
      if (v < 0) v = 0;
      if (v > 100) v = 100;
      st->opacity = (uint8_t)((v * 255 + 50) / 100);
    }
  } else if (cs_eq_ci(prop, plen, "width")) {
    (void)cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->width);
  } else if (cs_eq_ci(prop, plen, "height")) {
    (void)cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->height);
  } else if (cs_eq_ci(prop, plen, "min-width")) {
    (void)cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->min_width);
  } else if (cs_eq_ci(prop, plen, "max-width")) {
    (void)cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->max_width);
  } else if (cs_eq_ci(prop, plen, "min-height")) {
    (void)cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->min_height);
  } else if (cs_eq_ci(prop, plen, "top")) {
    (void)cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->top);
  } else if (cs_eq_ci(prop, plen, "right")) {
    (void)cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->right);
  } else if (cs_eq_ci(prop, plen, "bottom")) {
    (void)cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->bottom);
  } else if (cs_eq_ci(prop, plen, "left")) {
    (void)cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->left);
  } else if (cs_eq_ci(prop, plen, "flex-direction")) {
    st->flex_dir = (cs_eq_ci(val, vlen, "column") || cs_eq_ci(val, vlen, "column-reverse"))
                       ? CAPY_FLEX_COLUMN
                       : CAPY_FLEX_ROW;
  } else if (cs_eq_ci(prop, plen, "flex-wrap")) {
    st->flex_wrap = cs_eq_ci(val, vlen, "wrap");
  } else if (cs_eq_ci(prop, plen, "justify-content")) {
    if (cs_eq_ci(val, vlen, "center")) st->justify_content = CAPY_JUST_CENTER;
    else if (cs_eq_ci(val, vlen, "flex-end") || cs_eq_ci(val, vlen, "end") ||
             cs_eq_ci(val, vlen, "right"))
      st->justify_content = CAPY_JUST_END;
    else if (cs_eq_ci(val, vlen, "space-between")) st->justify_content = CAPY_JUST_SPACE_BETWEEN;
    else if (cs_eq_ci(val, vlen, "space-around")) st->justify_content = CAPY_JUST_SPACE_AROUND;
    else if (cs_eq_ci(val, vlen, "space-evenly")) st->justify_content = CAPY_JUST_SPACE_EVENLY;
    else st->justify_content = CAPY_JUST_START;
  } else if (cs_eq_ci(prop, plen, "align-items")) {
    if (cs_eq_ci(val, vlen, "center")) st->align_items = CAPY_ALIGN_CENTER;
    else if (cs_eq_ci(val, vlen, "flex-start") || cs_eq_ci(val, vlen, "start"))
      st->align_items = CAPY_ALIGN_START;
    else if (cs_eq_ci(val, vlen, "flex-end") || cs_eq_ci(val, vlen, "end"))
      st->align_items = CAPY_ALIGN_END;
    else st->align_items = CAPY_ALIGN_STRETCH;
  } else if (cs_eq_ci(prop, plen, "align-self")) {
    st->has_align_self = 1;
    if (cs_eq_ci(val, vlen, "center")) st->align_self = CAPY_ALIGN_CENTER;
    else if (cs_eq_ci(val, vlen, "flex-start") || cs_eq_ci(val, vlen, "start"))
      st->align_self = CAPY_ALIGN_START;
    else if (cs_eq_ci(val, vlen, "flex-end") || cs_eq_ci(val, vlen, "end"))
      st->align_self = CAPY_ALIGN_END;
    else st->align_self = CAPY_ALIGN_STRETCH;
  } else if (cs_eq_ci(prop, plen, "flex-grow")) {
    size_t p = 0u; (void)cs_parse_fp100(val, vlen, &p, &st->flex_grow);
  } else if (cs_eq_ci(prop, plen, "flex-shrink")) {
    size_t p = 0u; (void)cs_parse_fp100(val, vlen, &p, &st->flex_shrink);
  } else if (cs_eq_ci(prop, plen, "flex-basis")) {
    (void)cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->flex_basis);
  } else if (cs_eq_ci(prop, plen, "flex")) {
    const char *tp[16];
    size_t tl[16], n = cs_split_tokens(val, vlen, tp, tl), p = 0u;
    if (n == 1u && cs_eq_ci(tp[0], tl[0], "none")) {
      st->flex_grow = 0; st->flex_shrink = 0;
    } else if (n >= 1u && cs_parse_fp100(tp[0], tl[0], &p, &st->flex_grow)) {
      if (n >= 2u) { p = 0u; (void)cs_parse_fp100(tp[1], tl[1], &p, &st->flex_shrink); }
      if (n >= 3u) (void)cs_parse_len(tp[2], tl[2], st->font_size, vp_w, vp_h, &st->flex_basis);
      else { st->flex_basis.unit = CAPY_LEN_PX; st->flex_basis.value = 0; }
    }
  } else if (cs_eq_ci(prop, plen, "gap") || cs_eq_ci(prop, plen, "grid-gap")) {
    const char *tp[16];
    size_t tl[16], n = cs_split_tokens(val, vlen, tp, tl);
    if (n >= 1u && cs_parse_len(tp[0], tl[0], st->font_size, vp_w, vp_h, &lv)) {
      st->gap_y = st->gap_x = cs_len_to_px(lv);
    }
    if (n >= 2u && cs_parse_len(tp[1], tl[1], st->font_size, vp_w, vp_h, &lv)) {
      st->gap_x = cs_len_to_px(lv);
    }
  } else if (cs_eq_ci(prop, plen, "column-gap") &&
             cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->gap_x = cs_len_to_px(lv);
  } else if (cs_eq_ci(prop, plen, "row-gap") &&
             cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->gap_y = cs_len_to_px(lv);
  } else if (cs_eq_ci(prop, plen, "grid-template-columns")) {
    const char *tp[16];
    size_t tl[16], n = cs_split_tokens(val, vlen, tp, tl), i;
    st->grid_cols = 0u;
    for (i = 0u; i < n && st->grid_cols < CAPY_STYLE_MAX_GRID_COLS; ++i) {
      if (tl[i] > 8u && cs_eq_ci(tp[i], 7u, "repeat(")) {
        size_t p = 7u;
        int32_t rep = 1;
        if (cs_parse_int(tp[i], tl[i], &p, &rep) && rep > 0) {
          struct capy_len col_l = {CAPY_LEN_FR, 100};
          while (p < tl[i] && (cs_is_space(tp[i][p]) || tp[i][p] == ',')) p++;
          if (p < tl[i])
            (void)cs_parse_len(tp[i] + p, tl[i] - p - (tp[i][tl[i] - 1u] == ')' ? 1u : 0u),
                               st->font_size, vp_w, vp_h, &col_l);
          while (rep-- > 0 && st->grid_cols < CAPY_STYLE_MAX_GRID_COLS)
            st->grid_col_def[st->grid_cols++] = col_l;
        }
      } else if (cs_parse_len(tp[i], tl[i], st->font_size, vp_w, vp_h, &lv)) {
        st->grid_col_def[st->grid_cols++] = lv;
      }
    }
  } else if (cs_eq_ci(prop, plen, "font-size")) {
    if (cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
      int32_t fs = cs_len_to_px(lv);
      if (fs >= 8 && fs <= 72) st->font_size = (uint32_t)fs;
    } else if (cs_eq_ci(val, vlen, "small")) st->font_size = 12u;
    else if (cs_eq_ci(val, vlen, "large")) st->font_size = 18u;
    else if (cs_eq_ci(val, vlen, "x-large")) st->font_size = 24u;
  } else if (cs_eq_ci(prop, plen, "font-weight")) {
    size_t p = 0u;
    int32_t w = 400;
    if (cs_eq_ci(val, vlen, "bold") || cs_eq_ci(val, vlen, "bolder")) st->font_bold = 1;
    else if (cs_eq_ci(val, vlen, "normal") || cs_eq_ci(val, vlen, "lighter")) st->font_bold = 0;
    else if (cs_parse_int(val, vlen, &p, &w)) st->font_bold = (w >= 600);
  } else if (cs_eq_ci(prop, plen, "font-style")) {
    st->font_italic = cs_eq_ci(val, vlen, "italic") || cs_eq_ci(val, vlen, "oblique");
  } else if (cs_eq_ci(prop, plen, "font-family")) {
    st->font_mono = (cs_find_substr(val, vlen, "mono") != NULL ||
                     cs_find_substr(val, vlen, "Mono") != NULL);
  } else if (cs_eq_ci(prop, plen, "line-height")) {
    if (cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
      int32_t px = cs_len_to_px(lv);
      if (px >= 10 && px <= 96) st->line_height = (uint32_t)px;
    }
  } else if (cs_eq_ci(prop, plen, "text-align")) {
    if (cs_eq_ci(val, vlen, "center")) st->text_align = CAPY_TALIGN_CENTER;
    else if (cs_eq_ci(val, vlen, "right") || cs_eq_ci(val, vlen, "end"))
      st->text_align = CAPY_TALIGN_RIGHT;
    else st->text_align = CAPY_TALIGN_LEFT;
  } else if (cs_eq_ci(prop, plen, "text-decoration")) {
    if (cs_eq_ci(val, vlen, "none")) st->text_underline = 0;
    else if (cs_find_substr(val, vlen, "underline") != NULL) st->text_underline = 1;
  } else if (cs_eq_ci(prop, plen, "white-space")) {
    st->white_space_pre = cs_eq_ci(val, vlen, "pre") || cs_eq_ci(val, vlen, "pre-wrap");
  } else if (cs_eq_ci(prop, plen, "list-style") ||
             cs_eq_ci(prop, plen, "list-style-type")) {
    st->list_style_none = (cs_find_substr(val, vlen, "none") != NULL);
  } else if (cs_eq_ci(prop, plen, "z-index")) {
    size_t p = 0u;
    (void)cs_parse_int(val, vlen, &p, &st->z_index);
  }
}

void capy_style_apply_inline_str(const struct capy_style_sheet *sheet,
                                 struct capy_style_computed *st,
                                 const char *css_text, size_t len,
                                 uint32_t vp_w, uint32_t vp_h) {
  size_t p = 0u;
  if (!st || !css_text) return;
  while (p < len) {
    size_t ns, ne, vs, ve;
    int paren = 0;
    while (p < len && cs_is_space(css_text[p])) p++;
    if (p >= len) break;
    ns = p;
    while (p < len && css_text[p] != ':' && css_text[p] != ';') p++;
    ne = p;
    if (p >= len || css_text[p] != ':') {
      while (p < len && css_text[p] != ';') p++;
      if (p < len) p++;
      continue;
    }
    p++;
    vs = p;
    while (p < len) {
      if (css_text[p] == '(') paren++;
      else if (css_text[p] == ')' && paren > 0) paren--;
      else if (paren == 0 && css_text[p] == ';') break;
      p++;
    }
    ve = p;
    if (p < len && css_text[p] == ';') p++;
    {
      const char *np = css_text + ns, *vp = css_text + vs;
      size_t nl = ne - ns, vl = ve - vs;
      cs_trim(&np, &nl);
      cs_trim(&vp, &vl);
      if (vl >= 10u && cs_eq_ci(vp + vl - 10u, 10u, "!important")) {
        vl -= 10u;
        cs_trim(&vp, &vl);
      }
      if (nl > 0u && vl > 0u)
        cs_apply_decl(sheet, st, np, nl, vp, vl, vp_w, vp_h);
    }
  }
}

/* ---- UA defaults + tree cascade ---------------------------------------- */

static void cs_init_ua_defaults(const struct capy_dom_node *nd,
                                const struct capy_style_computed *parent,
                                struct capy_style_computed *st) {
  memset(st, 0, sizeof(*st));
  st->opacity = 255u;
  st->flex_shrink = 100;
  st->color = parent ? parent->color : 0xFF0F172Au;
  st->font_size = parent ? parent->font_size : 14u;
  st->font_bold = parent ? parent->font_bold : 0;
  st->font_italic = parent ? parent->font_italic : 0;
  st->font_mono = parent ? parent->font_mono : 0;
  st->text_align = parent ? parent->text_align : CAPY_TALIGN_LEFT;
  st->white_space_pre = parent ? parent->white_space_pre : 0;
  st->list_style_none = parent ? parent->list_style_none : 0;
  st->visibility_hidden = parent ? parent->visibility_hidden : 0;
  st->text_underline = parent ? parent->text_underline : 0;
  st->display = CAPY_DISP_BLOCK;
  if (!nd || nd->type != CAPY_DOM_ELEMENT) return;

  {
    const char *t = nd->name;
    if (strcmp(t, "head") == 0 || strcmp(t, "title") == 0 ||
        strcmp(t, "style") == 0 || strcmp(t, "script") == 0 ||
        strcmp(t, "meta") == 0 || strcmp(t, "link") == 0 ||
        strcmp(t, "template") == 0 || strcmp(t, "noscript") == 0) {
      st->display = CAPY_DISP_NONE;
    } else if (strcmp(t, "body") == 0) {
      st->margin[0] = st->margin[1] = st->margin[2] = st->margin[3] = 8;
    } else if (strcmp(t, "h1") == 0) {
      st->font_size = 26u; st->font_bold = 1; st->margin[0] = 10; st->margin[2] = 8;
    } else if (strcmp(t, "h2") == 0) {
      st->font_size = 20u; st->font_bold = 1; st->margin[0] = 10; st->margin[2] = 6;
    } else if (strcmp(t, "h3") == 0) {
      st->font_size = 16u; st->font_bold = 1; st->margin[0] = 8; st->margin[2] = 4;
    } else if (strcmp(t, "h4") == 0 || strcmp(t, "h5") == 0 || strcmp(t, "h6") == 0) {
      st->font_size = 14u; st->font_bold = 1; st->margin[0] = 6; st->margin[2] = 4;
    } else if (strcmp(t, "p") == 0) {
      st->margin[0] = 6; st->margin[2] = 6;
    } else if (strcmp(t, "ul") == 0 || strcmp(t, "ol") == 0) {
      st->margin[0] = 6; st->margin[2] = 6; st->padding[3] = 20;
    } else if (strcmp(t, "li") == 0) {
      st->display = CAPY_DISP_LIST_ITEM; st->margin[2] = 3;
    } else if (strcmp(t, "a") == 0) {
      st->display = CAPY_DISP_INLINE;
      st->color = 0xFF0969DAu;
      st->text_underline = 1;
    } else if (strcmp(t, "span") == 0 || strcmp(t, "label") == 0 ||
               strcmp(t, "small") == 0) {
      st->display = CAPY_DISP_INLINE;
      if (strcmp(t, "small") == 0) st->font_size = 12u;
    } else if (strcmp(t, "b") == 0 || strcmp(t, "strong") == 0) {
      st->display = CAPY_DISP_INLINE; st->font_bold = 1;
    } else if (strcmp(t, "i") == 0 || strcmp(t, "em") == 0) {
      st->display = CAPY_DISP_INLINE; st->font_italic = 1;
    } else if (strcmp(t, "code") == 0) {
      st->display = CAPY_DISP_INLINE; st->font_mono = 1;
    } else if (strcmp(t, "pre") == 0) {
      st->font_mono = 1; st->white_space_pre = 1;
      st->padding[0] = st->padding[1] = st->padding[2] = st->padding[3] = 8;
      st->bg_color = 0xFFF1F5F9u; st->border_radius = 6;
    } else if (strcmp(t, "img") == 0 || strcmp(t, "svg") == 0 ||
               strcmp(t, "input") == 0 || strcmp(t, "button") == 0 ||
               strcmp(t, "canvas") == 0 || strcmp(t, "video") == 0 ||
               strcmp(t, "textarea") == 0) {
      st->display = CAPY_DISP_INLINE_BLOCK;
      if (strcmp(t, "button") == 0) {
        st->bg_color = 0xFF0F766Eu; st->color = 0xFFFFFFFFu;
        st->padding[0] = st->padding[2] = 6;
        st->padding[1] = st->padding[3] = 14;
        st->border_radius = 6;
      }
    } else if (strcmp(t, "table") == 0) {
      st->display = CAPY_DISP_TABLE;
    } else if (strcmp(t, "tr") == 0) {
      st->display = CAPY_DISP_TABLE_ROW;
    } else if (strcmp(t, "td") == 0 || strcmp(t, "th") == 0) {
      st->display = CAPY_DISP_TABLE_CELL;
      st->padding[0] = st->padding[1] = st->padding[2] = st->padding[3] = 6;
      if (strcmp(t, "th") == 0) st->font_bold = 1;
    } else if (strcmp(t, "center") == 0) {
      st->text_align = CAPY_TALIGN_CENTER;
    }
  }
}

struct match_entry {
  size_t rule_idx;
  uint32_t spec;
  uint32_t order;
};

static void cs_walk_compute(const struct capy_dom_doc *dom,
                            const struct capy_style_sheet *sh,
                            struct capy_style_tree *out, size_t idx,
                            size_t parent_idx) {
  const struct capy_dom_node *nd = &dom->nodes[idx];
  const struct capy_style_computed *ps =
      (parent_idx != CAPY_DOM_NONE) ? &out->styles[parent_idx] : NULL;
  struct capy_style_computed *st = &out->styles[idx];
  size_t child;

  cs_init_ua_defaults(nd, ps, st);

  if (nd->type == CAPY_DOM_ELEMENT && sh) {
    struct match_entry hits[64];
    size_t nhits = 0u, ri, i, j;
    for (ri = 0u; ri < sh->rule_count && nhits < 64u; ++ri) {
      const struct capy_style_rule *r = &sh->rules[ri];
      if (capy_style_match_selector(dom, idx, sh->strings + r->sel_off,
                                    r->sel_len)) {
        hits[nhits].rule_idx = ri;
        hits[nhits].spec = r->specificity;
        hits[nhits].order = r->order;
        nhits++;
      }
    }
    /* Sort ascending by (specificity, order) via simple insertion sort. */
    for (i = 1u; i < nhits; ++i) {
      struct match_entry key = hits[i];
      j = i;
      while (j > 0u &&
             (hits[j - 1u].spec > key.spec ||
              (hits[j - 1u].spec == key.spec &&
               hits[j - 1u].order > key.order))) {
        hits[j] = hits[j - 1u];
        j--;
      }
      hits[j] = key;
    }
    /* Pass 1: normal declarations. */
    for (i = 0u; i < nhits; ++i) {
      const struct capy_style_rule *r = &sh->rules[hits[i].rule_idx];
      size_t di;
      for (di = 0u; di < r->decl_count; ++di) {
        const struct capy_style_decl *d = &sh->decls[r->decl_start + di];
        if (!d->important)
          cs_apply_decl(sh, st, sh->strings + d->prop_off, d->prop_len,
                        sh->strings + d->val_off, d->val_len,
                        sh->viewport_w, sh->viewport_h);
      }
    }
    /* Inline style="" overrides author rules (normal). */
    {
      size_t off = 0u, len = 0u;
      if (capy_dom_find_attr(dom, nd, "style", &off, &len)) {
        capy_style_apply_inline_str(sh, st, dom->strings + off, len,
                                    sh->viewport_w, sh->viewport_h);
      }
    }
    /* Pass 2: !important author declarations override non-important inline. */
    for (i = 0u; i < nhits; ++i) {
      const struct capy_style_rule *r = &sh->rules[hits[i].rule_idx];
      size_t di;
      for (di = 0u; di < r->decl_count; ++di) {
        const struct capy_style_decl *d = &sh->decls[r->decl_start + di];
        if (d->important)
          cs_apply_decl(sh, st, sh->strings + d->prop_off, d->prop_len,
                        sh->strings + d->val_off, d->val_len,
                        sh->viewport_w, sh->viewport_h);
      }
    }
  }

  child = nd->first_child;
  while (child != CAPY_DOM_NONE && child < dom->node_count) {
    cs_walk_compute(dom, sh, out, child, idx);
    child = dom->nodes[child].next_sibling;
  }
}

int capy_style_compute(const struct capy_dom_doc *dom,
                       const struct capy_style_sheet *sheet,
                       struct capy_style_tree *out) {
  if (!dom || !out) return -1;
  memset(out, 0, sizeof(*out));
  out->node_count = dom->node_count;
  if (dom->node_count > 0u) {
    cs_walk_compute(dom, sheet, out, dom->root, CAPY_DOM_NONE);
  }
  return 0;
}
