/*
 * capy-browser-core: CSS3 selector matcher, combinators, attribute selectors,
 * pseudo-classes (:first-child, :last-child, :nth-child(An+B), :empty, :root,
 * :not(), :hover, :focus), and W3C specificity calculation.
 */
#include "css_style_internal.h"

#include <string.h>

static size_t cs_elem_type_index_in_parent(const struct capy_dom_doc *dom,
                                           size_t node_idx) {
  const struct capy_dom_node *nd = &dom->nodes[node_idx];
  size_t parent = nd->parent, c, pos = 0u;
  if (parent == CAPY_DOM_NONE || parent >= dom->node_count) return 1u;
  c = dom->nodes[parent].first_child;
  while (c != CAPY_DOM_NONE && c < dom->node_count) {
    if (dom->nodes[c].type == CAPY_DOM_ELEMENT &&
        strcmp(dom->nodes[c].name, nd->name) == 0) {
      pos++;
      if (c == node_idx) return pos;
    }
    c = dom->nodes[c].next_sibling;
  }
  return 0u;
}

static int cs_match_compound_d(const struct capy_dom_doc *dom, size_t node_idx,
                               const char *s, size_t len,
                               size_t hover_node, size_t focus_node,
                               int depth, int *has_budget);

static int cs_match_compound(const struct capy_dom_doc *dom, size_t node_idx,
                             const char *s, size_t len,
                             size_t hover_node, size_t focus_node) {
  int budget = 256;
  return cs_match_compound_d(dom, node_idx, s, len, hover_node, focus_node,
                             0, &budget);
}

static size_t cs_next_elem_sibling(const struct capy_dom_doc *dom,
                                   size_t node_idx) {
  size_t c = dom->nodes[node_idx].next_sibling;
  while (c != CAPY_DOM_NONE && c < dom->node_count) {
    if (dom->nodes[c].type == CAPY_DOM_ELEMENT) return c;
    c = dom->nodes[c].next_sibling;
  }
  return CAPY_DOM_NONE;
}

static int cs_match_has_desc(const struct capy_dom_doc *dom, size_t root,
                             const char *sel, size_t slen,
                             size_t hover_node, size_t focus_node,
                             int depth, int *budget) {
  size_t c = dom->nodes[root].first_child;
  while (c != CAPY_DOM_NONE && c < dom->node_count && *budget > 0) {
    if (dom->nodes[c].type == CAPY_DOM_ELEMENT) {
      (*budget)--;
      if (cs_match_compound_d(dom, c, sel, slen, hover_node, focus_node,
                              depth + 1, budget))
        return 1;
      if (cs_match_has_desc(dom, c, sel, slen, hover_node, focus_node,
                            depth, budget))
        return 1;
    }
    c = dom->nodes[c].next_sibling;
  }
  return 0;
}

static int cs_match_has_list(const struct capy_dom_doc *dom, size_t node_idx,
                             const char *list, size_t len,
                             size_t hover_node, size_t focus_node,
                             int depth, int *budget) {
  size_t a = 0u, i;
  int paren = 0, bracket = 0;
  if (depth >= 4 || !budget || *budget <= 0) return 0;
  for (i = 0u; i <= len; ++i) {
    if (i < len) {
      if (list[i] == '(') paren++;
      else if (list[i] == ')' && paren > 0) paren--;
      else if (list[i] == '[') bracket++;
      else if (list[i] == ']' && bracket > 0) bracket--;
    }
    if (i == len || (list[i] == ',' && paren == 0 && bracket == 0)) {
      const char *part = list + a;
      size_t plen = i - a;
      cs_trim(&part, &plen);
      if (plen > 0u) {
        if (part[0] == '>') {
          size_t c = dom->nodes[node_idx].first_child;
          part++; plen--; cs_trim(&part, &plen);
          while (c != CAPY_DOM_NONE && c < dom->node_count && *budget > 0) {
            if (dom->nodes[c].type == CAPY_DOM_ELEMENT) {
              (*budget)--;
              if (cs_match_compound_d(dom, c, part, plen, hover_node,
                                      focus_node, depth + 1, budget))
                return 1;
            }
            c = dom->nodes[c].next_sibling;
          }
        } else if (part[0] == '+') {
          size_t nx = cs_next_elem_sibling(dom, node_idx);
          part++; plen--; cs_trim(&part, &plen);
          if (nx != CAPY_DOM_NONE && *budget > 0) {
            (*budget)--;
            if (cs_match_compound_d(dom, nx, part, plen, hover_node,
                                    focus_node, depth + 1, budget))
              return 1;
          }
        } else if (part[0] == '~') {
          size_t nx = cs_next_elem_sibling(dom, node_idx);
          part++; plen--; cs_trim(&part, &plen);
          while (nx != CAPY_DOM_NONE && *budget > 0) {
            (*budget)--;
            if (cs_match_compound_d(dom, nx, part, plen, hover_node,
                                    focus_node, depth + 1, budget))
              return 1;
            nx = cs_next_elem_sibling(dom, nx);
          }
        } else {
          if (cs_match_has_desc(dom, node_idx, part, plen, hover_node,
                                focus_node, depth, budget))
            return 1;
        }
      }
      a = i + 1u;
    }
  }
  return 0;
}

static int cs_match_selector_list(const struct capy_dom_doc *dom,
                                  size_t node_idx, const char *list,
                                  size_t len, size_t hover_node,
                                  size_t focus_node, int depth, int *budget) {
  size_t a = 0u, i;
  int paren = 0, bracket = 0;
  for (i = 0u; i <= len; ++i) {
    if (i < len) {
      if (list[i] == '(') paren++;
      else if (list[i] == ')' && paren > 0) paren--;
      else if (list[i] == '[') bracket++;
      else if (list[i] == ']' && bracket > 0) bracket--;
    }
    if (i == len || (list[i] == ',' && paren == 0 && bracket == 0)) {
      if (i > a && cs_match_compound_d(dom, node_idx, list + a, i - a,
                                       hover_node, focus_node, depth, budget)) {
        return 1;
      }
      a = i + 1u;
    }
  }
  return 0;
}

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

static int cs_match_compound_d(const struct capy_dom_doc *dom, size_t node_idx,
                               const char *s, size_t len,
                               size_t hover_node, size_t focus_node,
                               int depth, int *has_budget) {
  const struct capy_dom_node *nd;
  size_t i = 0u;
  if (depth > 4 || node_idx >= dom->node_count) return 0;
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
        if (cs_match_compound_d(dom, node_idx, s + ps, pe - ps,
                                hover_node, focus_node, depth + 1, has_budget))
          return 0;
      } else if (cs_eq_ci(s + st, nlen, "has") && ps) {
        int local_budget = has_budget ? *has_budget : 256;
        if (local_budget > 256) local_budget = 256;
        if (!cs_match_has_list(dom, node_idx, s + ps, pe - ps,
                               hover_node, focus_node, depth, &local_budget))
          return 0;
        if (has_budget) *has_budget = local_budget;
      } else if (cs_eq_ci(s + st, nlen, "nth-child") && ps) {
        size_t tot = 0u, idx = cs_elem_index_in_parent(dom, node_idx, &tot);
        if (!cs_match_nth(s + ps, pe - ps, idx)) return 0;
      } else if (cs_eq_ci(s + st, nlen, "nth-of-type") && ps) {
        size_t idx = cs_elem_type_index_in_parent(dom, node_idx);
        if (!cs_match_nth(s + ps, pe - ps, idx)) return 0;
      } else if ((cs_eq_ci(s + st, nlen, "is") ||
                  cs_eq_ci(s + st, nlen, "where")) && ps) {
        if (!cs_match_selector_list(dom, node_idx, s + ps, pe - ps,
                                    hover_node, focus_node, depth + 1,
                                    has_budget)) {
          return 0;
        }
      } else if (cs_eq_ci(s + st, nlen, "checked")) {
        size_t off = 0u, vl = 0u;
        if (!capy_dom_find_attr(dom, nd, "checked", &off, &vl)) return 0;
      } else if (cs_eq_ci(s + st, nlen, "disabled")) {
        size_t off = 0u, vl = 0u;
        if (!capy_dom_find_attr(dom, nd, "disabled", &off, &vl)) return 0;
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

int cs_extract_pseudo_elem(const char *sel, size_t len, size_t *base_len) {
  size_t l = len;
  while (l > 0u && cs_is_space(sel[l - 1u])) l--;
  if (l >= 8u && cs_eq_ci(sel + l - 8u, 8u, "::before")) {
    if (base_len) *base_len = l - 8u;
    return 1;
  }
  if (l >= 7u && cs_eq_ci(sel + l - 7u, 7u, ":before")) {
    if (base_len) *base_len = l - 7u;
    return 1;
  }
  if (l >= 7u && cs_eq_ci(sel + l - 7u, 7u, "::after")) {
    if (base_len) *base_len = l - 7u;
    return 2;
  }
  if (l >= 6u && cs_eq_ci(sel + l - 6u, 6u, ":after")) {
    if (base_len) *base_len = l - 6u;
    return 2;
  }
  if (base_len) *base_len = len;
  return 0;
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
      size_t ps, pe, nlen;
      int dbl = 0;
      i++;
      if (i < len && sel[i] == ':') { dbl = 1; i++; }
      ps = i;
      while (i < len && cs_is_ident(sel[i])) i++;
      nlen = i - ps;
      if (i < len && sel[i] == '(') {
        int d = 1;
        size_t as = ++i;
        while (i < len && d > 0) {
          if (sel[i] == '(') d++;
          else if (sel[i] == ')') d--;
          if (d > 0) i++;
        }
        pe = i;
        if (i < len && sel[i] == ')') i++;
        if (cs_eq_ci(sel + ps, nlen, "has") || cs_eq_ci(sel + ps, nlen, "is") ||
            cs_eq_ci(sel + ps, nlen, "not")) {
          uint32_t best = 0u, a = as, k;
          for (k = as; k <= pe; ++k) {
            if (k == pe || sel[k] == ',') {
              uint32_t sub = cs_calc_specificity(sel + a, k - a);
              if (sub > best) best = sub;
              a = k + 1u;
            }
          }
          ids += best / 10000u;
          cls += (best / 100u) % 100u;
          tags += best % 100u;
        } else if (!cs_eq_ci(sel + ps, nlen, "where")) {
          cls++;
        }
      } else {
        if (dbl) tags++;
        else cls++;
      }
    } else if (cs_is_ident(c)) {
      tags++; while (i < len && cs_is_ident(sel[i])) i++;
    } else {
      i++;
    }
  }
  return ids * 10000u + cls * 100u + tags;
}

static size_t cs_fmt_u32(uint32_t v, char *out, size_t cap) {
  char rev[16];
  size_t n = 0u, i = 0u;
  if (!out || cap < 2u) return 0u;
  if (v == 0u) { out[0] = '0'; out[1] = '\0'; return 1u; }
  while (v > 0u && n < sizeof(rev)) {
    rev[n++] = (char)('0' + (v % 10u));
    v /= 10u;
  }
  while (n > 0u && i + 1u < cap) out[i++] = rev[--n];
  out[i] = '\0';
  return i;
}

static void cs_fmt_i32_px(int32_t v, char *out, size_t cap) {
  size_t p = 0u;
  uint32_t mag;
  if (!out || cap < 4u) return;
  if (v < 0) {
    out[p++] = '-';
    mag = (uint32_t)(-(v + 1)) + 1u;
  } else {
    mag = (uint32_t)v;
  }
  p += cs_fmt_u32(mag, out + p, cap - p);
  if (p + 2u < cap) { out[p++] = 'p'; out[p++] = 'x'; }
  out[p] = '\0';
}

static void cs_fmt_argb(uint32_t argb, char *out, size_t cap) {
  uint32_t a = (argb >> 24) & 0xffu;
  uint32_t r = (argb >> 16) & 0xffu;
  uint32_t g = (argb >> 8) & 0xffu;
  uint32_t b = argb & 0xffu;
  size_t p = 0u;
  const char *pfx = (a < 255u) ? "rgba(" : "rgb(";
  if (!out || cap < 24u) return;
  while (pfx[p] && p + 1u < cap) { out[p] = pfx[p]; p++; }
  p += cs_fmt_u32(r, out + p, cap - p);
  if (p + 2u < cap) { out[p++] = ','; out[p++] = ' '; }
  p += cs_fmt_u32(g, out + p, cap - p);
  if (p + 2u < cap) { out[p++] = ','; out[p++] = ' '; }
  p += cs_fmt_u32(b, out + p, cap - p);
  if (a < 255u) {
    uint32_t frac = (a * 100u + 127u) / 255u;
    if (p + 2u < cap) { out[p++] = ','; out[p++] = ' '; }
    if (frac >= 100u) {
      if (p + 1u < cap) out[p++] = '1';
    } else if (frac == 0u) {
      if (p + 1u < cap) out[p++] = '0';
    } else if (p + 4u < cap) {
      out[p++] = '0'; out[p++] = '.';
      out[p++] = (char)('0' + (frac / 10u));
      if (frac % 10u) out[p++] = (char)('0' + (frac % 10u));
    }
  }
  if (p + 1u < cap) out[p++] = ')';
  out[p] = '\0';
}

static void cs_emit_pair(capy_style_emit_fn emit, void *ctx,
                         const char *kebab, const char *camel,
                         const char *val) {
  emit(ctx, kebab, val);
  if (camel) emit(ctx, camel, val);
}

void capy_style_emit_computed(const struct capy_style_computed *st,
                              capy_style_emit_fn emit, void *ctx) {
  static const char *const k_disp[] = {
      "block", "inline", "inline-block", "flex", "inline-flex",
      "grid", "table", "table-row", "table-cell", "list-item", "none"};
  static const char *const k_pos[] = {
      "static", "relative", "absolute", "fixed", "sticky"};
  static const char *const k_talign[] = {"left", "center", "right"};
  char buf[40];
  uint32_t di, pi, ai;
  if (!st || !emit) return;
  di = (uint32_t)st->display;
  pi = (uint32_t)st->position;
  ai = (uint32_t)st->text_align;
  emit(ctx, "display", di < 11u ? k_disp[di] : "block");
  emit(ctx, "position", pi < 5u ? k_pos[pi] : "static");
  emit(ctx, "visibility", st->visibility_hidden ? "hidden" : "visible");
  emit(ctx, "overflow", st->overflow_hidden ? "hidden" : "visible");
  cs_emit_pair(emit, ctx, "white-space", "whiteSpace",
               st->white_space_wrap ? "pre-wrap"
                   : (st->white_space_pre ? "pre"
                   : (st->white_space_nowrap ? "nowrap" : "normal")));
  if (st->opacity >= 255u) {
    emit(ctx, "opacity", "1");
  } else if (st->opacity == 0u) {
    emit(ctx, "opacity", "0");
  } else {
    uint32_t frac = ((uint32_t)st->opacity * 100u + 127u) / 255u;
    size_t p = 0u;
    buf[p++] = '0'; buf[p++] = '.';
    buf[p++] = (char)('0' + (frac / 10u));
    if (frac % 10u) buf[p++] = (char)('0' + (frac % 10u));
    buf[p] = '\0';
    emit(ctx, "opacity", buf);
  }
  cs_fmt_argb(st->color, buf, sizeof(buf));
  emit(ctx, "color", buf);
  cs_fmt_argb(st->bg_color, buf, sizeof(buf));
  cs_emit_pair(emit, ctx, "background-color", "backgroundColor", buf);
  cs_fmt_i32_px((int32_t)st->font_size, buf, sizeof(buf));
  cs_emit_pair(emit, ctx, "font-size", "fontSize", buf);
  cs_emit_pair(emit, ctx, "font-weight", "fontWeight", st->font_bold ? "700" : "400");
  cs_emit_pair(emit, ctx, "font-style", "fontStyle", st->font_italic ? "italic" : "normal");
  cs_emit_pair(emit, ctx, "text-align", "textAlign", ai < 3u ? k_talign[ai] : "left");
  if (st->z_index == 0) {
    cs_emit_pair(emit, ctx, "z-index", "zIndex", "auto");
  } else {
    size_t p = 0u;
    uint32_t mag = st->z_index < 0 ? (uint32_t)(-(st->z_index + 1)) + 1u : (uint32_t)st->z_index;
    if (st->z_index < 0) buf[p++] = '-';
    (void)cs_fmt_u32(mag, buf + p, sizeof(buf) - p);
    cs_emit_pair(emit, ctx, "z-index", "zIndex", buf);
  }
  cs_fmt_i32_px(st->margin[0], buf, sizeof(buf));
  cs_emit_pair(emit, ctx, "margin-top", "marginTop", buf);
  cs_fmt_i32_px(st->margin[1], buf, sizeof(buf));
  cs_emit_pair(emit, ctx, "margin-right", "marginRight", buf);
  cs_fmt_i32_px(st->margin[2], buf, sizeof(buf));
  cs_emit_pair(emit, ctx, "margin-bottom", "marginBottom", buf);
  cs_fmt_i32_px(st->margin[3], buf, sizeof(buf));
  cs_emit_pair(emit, ctx, "margin-left", "marginLeft", buf);
  cs_fmt_i32_px(st->padding[0], buf, sizeof(buf));
  cs_emit_pair(emit, ctx, "padding-top", "paddingTop", buf);
  cs_fmt_i32_px(st->padding[1], buf, sizeof(buf));
  cs_emit_pair(emit, ctx, "padding-right", "paddingRight", buf);
  cs_fmt_i32_px(st->padding[2], buf, sizeof(buf));
  cs_emit_pair(emit, ctx, "padding-bottom", "paddingBottom", buf);
  cs_fmt_i32_px(st->padding[3], buf, sizeof(buf));
  cs_emit_pair(emit, ctx, "padding-left", "paddingLeft", buf);
  if (st->has_transform) {
    emit(ctx, "transform", "matrix(...)");
  }
  if (st->has_filter) {
    emit(ctx, "filter", st->filter_blur_px > 0u ? "blur()" : "active");
  }
  if (st->anim_has_spec && st->anim_name[0]) {
    cs_emit_pair(emit, ctx, "animation-name", "animationName", st->anim_name);
  }
}
