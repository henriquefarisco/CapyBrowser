/*
 * capy-browser-core: CSS3 selector matcher, combinators, attribute selectors,
 * pseudo-classes (:first-child, :last-child, :nth-child(An+B), :empty, :root,
 * :not(), :hover, :focus), and W3C specificity calculation.
 */
#include "css_style_internal.h"

#include <string.h>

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
      for (j = 0u; j + qlen <= vl; ++j)
        if (memcmp(val + j, expr + vs, qlen) == 0) return 1;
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

static int cs_match_nth(const char *arg, size_t alen, size_t idx) {
  size_t i = 0u;
  int32_t a = 0, b = 0, sign = 1, num = 0;
  int has_n = 0, has_num = 0;
  cs_trim(&arg, &alen);
  if (cs_eq_ci(arg, alen, "odd")) return (idx & 1u) != 0u;
  if (cs_eq_ci(arg, alen, "even")) return (idx & 1u) == 0u;
  if (i < alen && (arg[i] == '+' || arg[i] == '-')) {
    sign = (arg[i] == '-') ? -1 : 1;
    i++;
  }
  while (i < alen && arg[i] >= '0' && arg[i] <= '9') {
    num = num * 10 + (arg[i] - '0');
    has_num = 1;
    i++;
  }
  if (i < alen && (arg[i] == 'n' || arg[i] == 'N')) {
    has_n = 1;
    a = has_num ? (sign * num) : sign;
    i++;
    while (i < alen && cs_is_space(arg[i])) i++;
    if (i < alen && (arg[i] == '+' || arg[i] == '-')) {
      int bsign = (arg[i] == '-') ? -1 : 1;
      size_t bp;
      int32_t bv = 0;
      i++;
      bp = i;
      if (cs_parse_int(arg, alen, &bp, &bv)) b = bsign * bv;
    }
  } else {
    if (!has_num) return 0;
    return (size_t)(sign * num) == idx;
  }
  if (!has_n) return 0;
  if (a == 0) return b > 0 && (size_t)b == idx;
  {
    int32_t diff = (int32_t)idx - b;
    if (diff % a != 0) return 0;
    return (diff / a) >= 0;
  }
}

static int cs_is_empty_elem(const struct capy_dom_doc *dom,
                            const struct capy_dom_node *nd) {
  size_t c = nd->first_child;
  while (c != CAPY_DOM_NONE && c < dom->node_count) {
    const struct capy_dom_node *cn = &dom->nodes[c];
    if (cn->type == CAPY_DOM_ELEMENT) return 0;
    if (cn->type == CAPY_DOM_TEXT && cn->text_len > 0u) return 0;
    c = cn->next_sibling;
  }
  return 1;
}

static int cs_match_compound(const struct capy_dom_doc *dom, size_t node_idx,
                             const char *s, size_t len,
                             size_t hover_node, size_t focus_node) {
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
      size_t st = ++i, ps = 0u, pe = 0u, nlen;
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
      nlen = (ps ? ps - 1u : i) - st;
      if (cs_eq_ci(s + st, nlen, "first-child")) {
        size_t tot = 0u;
        if (cs_elem_index_in_parent(dom, node_idx, &tot) != 1u) return 0;
      } else if (cs_eq_ci(s + st, nlen, "last-child")) {
        size_t tot = 0u;
        if (cs_elem_index_in_parent(dom, node_idx, &tot) != tot) return 0;
      } else if (cs_eq_ci(s + st, nlen, "empty")) {
        if (!cs_is_empty_elem(dom, nd)) return 0;
      } else if (cs_eq_ci(s + st, nlen, "root")) {
        if (!cs_eq_ci(nd->name, strlen(nd->name), "html")) return 0;
      } else if (cs_eq_ci(s + st, nlen, "hover")) {
        if (hover_node == CAPY_DOM_NONE || node_idx != hover_node) return 0;
      } else if (cs_eq_ci(s + st, nlen, "focus") ||
                 cs_eq_ci(s + st, nlen, "active")) {
        if (focus_node == CAPY_DOM_NONE || node_idx != focus_node) return 0;
      } else if (cs_eq_ci(s + st, nlen, "not") && ps) {
        if (cs_match_compound(dom, node_idx, s + ps, pe - ps,
                              hover_node, focus_node))
          return 0;
      } else if (cs_eq_ci(s + st, nlen, "nth-child") && ps) {
        size_t tot = 0u, idx = cs_elem_index_in_parent(dom, node_idx, &tot);
        if (!cs_match_nth(s + ps, pe - ps, idx)) return 0;
      } else {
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
  char comb;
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
                          const struct sel_part *parts, int idx,
                          size_t hover_node, size_t focus_node) {
  char comb;
  if (idx < 0) return 1;
  if (!cs_match_compound(dom, node_idx, parts[idx].ptr, parts[idx].len,
                         hover_node, focus_node))
    return 0;
  if (idx == 0) return 1;
  comb = parts[idx].comb;
  if (comb == '>') {
    size_t p = dom->nodes[node_idx].parent;
    if (p == CAPY_DOM_NONE || dom->nodes[p].type != CAPY_DOM_ELEMENT) return 0;
    return cs_match_parts(dom, p, parts, idx - 1, hover_node, focus_node);
  }
  if (comb == ' ') {
    size_t p = dom->nodes[node_idx].parent;
    while (p != CAPY_DOM_NONE && p < dom->node_count) {
      if (dom->nodes[p].type == CAPY_DOM_ELEMENT &&
          cs_match_parts(dom, p, parts, idx - 1, hover_node, focus_node))
        return 1;
      p = dom->nodes[p].parent;
    }
    return 0;
  }
  if (comb == '+') {
    size_t prev = cs_prev_elem_sibling(dom, node_idx);
    if (prev == CAPY_DOM_NONE) return 0;
    return cs_match_parts(dom, prev, parts, idx - 1, hover_node, focus_node);
  }
  if (comb == '~') {
    size_t prev = cs_prev_elem_sibling(dom, node_idx);
    while (prev != CAPY_DOM_NONE) {
      if (cs_match_parts(dom, prev, parts, idx - 1, hover_node, focus_node))
        return 1;
      prev = cs_prev_elem_sibling(dom, prev);
    }
    return 0;
  }
  return 0;
}

int cs_match_selector_state(const struct capy_dom_doc *dom, size_t node_idx,
                            const char *sel, size_t sel_len,
                            size_t hover_node, size_t focus_node) {
  size_t st = 0u, i;
  if (!dom || !sel || sel_len == 0u || node_idx >= dom->node_count) return 0;
  if (dom->nodes[node_idx].type != CAPY_DOM_ELEMENT) return 0;
  for (i = 0u; i <= sel_len; ++i) {
    if (i == sel_len || sel[i] == ',') {
      struct sel_part parts[CAPY_STYLE_MAX_SEL_PARTS];
      size_t n = cs_split_selector(sel + st, i - st, parts,
                                   CAPY_STYLE_MAX_SEL_PARTS);
      if (n > 0u && cs_match_parts(dom, node_idx, parts, (int)n - 1,
                                   hover_node, focus_node))
        return 1;
      st = i + 1u;
    }
  }
  return 0;
}

int capy_style_match_selector(const struct capy_dom_doc *dom, size_t node_idx,
                              const char *sel, size_t sel_len) {
  return cs_match_selector_state(dom, node_idx, sel, sel_len,
                                 CAPY_DOM_NONE, CAPY_DOM_NONE);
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

uint32_t cs_calc_specificity(const char *sel, size_t len) {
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
