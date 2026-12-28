/*
 * capy-browser-core: CSS3 stylesheet parser, cascade, custom variables,
 * @media evaluator, UA stylesheet, and full selector matcher.
 */
#include "css_style_int.h"

#include <string.h>

char cs_lower(char c) {
  return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

int cs_is_space(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

int cs_is_ident(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '-' || c == '_';
}

int cs_eq_ci(const char *a, size_t alen, const char *lit) {
  size_t i;
  for (i = 0u; i < alen; ++i) {
    if (lit[i] == '\0' || cs_lower(a[i]) != cs_lower(lit[i])) return 0;
  }
  return lit[alen] == '\0';
}

int cs_eq_exact(const char *a, size_t alen, const char *b, size_t blen) {
  return alen == blen && (alen == 0u || memcmp(a, b, alen) == 0);
}

const char *cs_find_substr(const char *hay, size_t hlen,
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

void cs_trim(const char **p, size_t *n) {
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

int cs_parse_int(const char *s, size_t len, size_t *pos, int32_t *out) {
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
int cs_parse_fp100(const char *s, size_t len, size_t *pos, int32_t *out) {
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

static int cs_parse_calc_term(const char *s, size_t len, size_t *pos,
                              uint32_t base_fs, uint32_t vp_w, uint32_t vp_h,
                              int32_t *out_fp100) {
  int32_t v = 0;
  size_t p = *pos, us, ue;
  while (p < len && cs_is_space(s[p])) p++;
  if (p < len && s[p] == '(') {
    int32_t lhs = 0;
    p++;
    if (!cs_parse_calc_term(s, len, &p, base_fs, vp_w, vp_h, &lhs)) return 0;
    while (p < len) {
      char op;
      int32_t rhs = 0;
      while (p < len && cs_is_space(s[p])) p++;
      if (p >= len || s[p] == ')') { if (p < len) p++; break; }
      op = s[p++];
      if (!cs_parse_calc_term(s, len, &p, base_fs, vp_w, vp_h, &rhs)) break;
      if (op == '+') lhs += rhs;
      else if (op == '-') lhs -= rhs;
      else if (op == '*') lhs = (int32_t)(((int64_t)lhs * rhs) / 100);
      else if (op == '/' && rhs != 0) lhs = (int32_t)(((int64_t)lhs * 100) / rhs);
    }
    *pos = p;
    *out_fp100 = lhs;
    return 1;
  }
  if (!cs_parse_fp100(s, len, &p, &v)) return 0;
  us = p;
  while (p < len && ((s[p] >= 'a' && s[p] <= 'z') ||
                     (s[p] >= 'A' && s[p] <= 'Z') || s[p] == '%'))
    p++;
  ue = p;
  if (ue > us) {
    if (cs_eq_ci(s + us, ue - us, "%")) v = (int32_t)(((int64_t)v * (int32_t)vp_w) / 100);
    else if (cs_eq_ci(s + us, ue - us, "em")) v = v * (int32_t)(base_fs ? base_fs : 14u);
    else if (cs_eq_ci(s + us, ue - us, "rem")) v = v * 14;
    else if (cs_eq_ci(s + us, ue - us, "vw")) v = (v * (int32_t)vp_w) / 100;
    else if (cs_eq_ci(s + us, ue - us, "vh")) v = (v * (int32_t)vp_h) / 100;
  }
  *pos = p;
  *out_fp100 = v;
  return 1;
}

int capy_cs_parse_len(const char *s, size_t len, uint32_t base_fs,
                        uint32_t vp_w, uint32_t vp_h, struct capy_len *out) {
  size_t p = 0u;
  int32_t v = 0;
  cs_trim(&s, &len);
  if (len == 0u) return 0;
  if (cs_eq_ci(s, len, "auto")) { out->unit = CAPY_LEN_AUTO; out->value = 0; return 1; }
  if (cs_eq_ci(s, len, "none")) { out->unit = CAPY_LEN_NONE; out->value = 0; return 1; }
  if (len >= 6u && cs_eq_ci(s, 5u, "calc(")) {
    size_t cp = 4u;
    if (cs_parse_calc_term(s, len, &cp, base_fs, vp_w, vp_h, &v)) {
      out->unit = CAPY_LEN_PX;
      out->value = v;
      return 1;
    }
    return 0;
  }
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

int32_t capy_cs_len_to_px(struct capy_len l) {
  return (l.unit == CAPY_LEN_PX) ? (l.value / 100) : 0;
}

/* Selector matching, querySelector, and specificity live in css_style_match.c. */

/* ---- @media evaluator -------------------------------------------------- */

int capy_cs_eval_media(const struct capy_style_sheet *sh, const char *q,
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
              capy_cs_parse_len(v, vl, 14u, sh->viewport_w, sh->viewport_h, &lv)) {
            if ((int32_t)sh->viewport_w < capy_cs_len_to_px(lv)) return 0;
          } else if (cs_eq_ci(k, kl, "max-width") &&
                     capy_cs_parse_len(v, vl, 14u, sh->viewport_w, sh->viewport_h, &lv)) {
            if ((int32_t)sh->viewport_w > capy_cs_len_to_px(lv)) return 0;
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
  sheet->hover_node = CAPY_DOM_NONE;
  sheet->focus_node = CAPY_DOM_NONE;
}

static int cs_eval_supports(const char *q, size_t qlen) {
  const char *lp = NULL, *col = NULL;
  size_t i, pn_len;
  cs_trim(&q, &qlen);
  for (i = 0u; i < qlen; ++i) {
    if (q[i] == '(') { lp = q + i + 1u; break; }
  }
  if (!lp) return 0;
  {
    size_t rem = qlen - (size_t)(lp - q);
    size_t rp = rem;
    for (i = 0u; i < rem; ++i) {
      if (lp[i] == ')') { rp = i; break; }
      if (lp[i] == ':' && !col) col = lp + i;
    }
    if (!col || col <= lp || (size_t)(col - lp) >= rp) return 0;
    pn_len = (size_t)(col - lp);
    cs_trim(&lp, &pn_len);
    if (pn_len >= 2u && lp[0] == '-' && lp[1] == '-') return 1;
    return cs_eq_ci(lp, pn_len, "display") || cs_eq_ci(lp, pn_len, "color") ||
           cs_eq_ci(lp, pn_len, "background") ||
           cs_eq_ci(lp, pn_len, "background-color") ||
           cs_eq_ci(lp, pn_len, "gap") || cs_eq_ci(lp, pn_len, "opacity") ||
           cs_eq_ci(lp, pn_len, "grid-template-columns") ||
           cs_eq_ci(lp, pn_len, "flex-direction") ||
           cs_eq_ci(lp, pn_len, "position") ||
           cs_eq_ci(lp, pn_len, "border-radius");
  }
}

void capy_cs_set_scoped_var(struct capy_style_tree *tree, const char *name,
                              size_t nlen, const char *val, size_t vlen) {
  if (!tree || nlen == 0u || nlen >= sizeof(tree->scoped_vars[0].name)) return;
  if (vlen >= sizeof(tree->scoped_vars[0].value)) {
    vlen = sizeof(tree->scoped_vars[0].value) - 1u;
  }
  if (tree->scoped_var_count >= CAPY_STYLE_MAX_VARS) return;
  {
    struct capy_style_scoped_var *sv = &tree->scoped_vars[tree->scoped_var_count++];
    memcpy(sv->name, name, nlen);
    sv->name[nlen] = '\0';
    memcpy(sv->value, val, vlen);
    sv->value[vlen] = '\0';
  }
}

static const char *cs_get_var(const struct capy_style_sheet *sh,
                              const char *name, size_t nlen);

static const char *cs_lookup_var(const struct capy_style_sheet *sh,
                                 const struct capy_style_tree *tree,
                                 const char *name, size_t nlen) {
  if (tree && tree->scoped_var_count > 0u) {
    size_t i = tree->scoped_var_count;
    while (i > 0u) {
      const struct capy_style_scoped_var *sv = &tree->scoped_vars[--i];
      if (cs_eq_exact(sv->name, strlen(sv->name), name, nlen)) return sv->value;
    }
  }
  return cs_get_var(sh, name, nlen);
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

size_t capy_cs_parse_decls_pub(struct capy_style_sheet *sh, const char *s,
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
        if (sh->decl_count < CAPY_STYLE_MAX_DECLS) {
          struct capy_style_decl *d = &sh->decls[sh->decl_count++];
          (void)cs_intern(sh, np, nl, 0, &d->prop_off, &d->prop_len);
          (void)cs_intern(sh, vp, vl, 0, &d->val_off, &d->val_len);
          d->important = imp;
        }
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
                             size_t len, size_t p, const char *base_url,
                             capy_style_import_fn import_fn, void *import_ctx) {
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
      if (p < len && s[p] == ';') {
        if (cs_eq_ci(s + kw_s, kw_e - kw_s, "import"))
          capy_cs_handle_import(sh, s + q_s, q_e - q_s, base_url, import_fn, import_ctx);
        p++;
        continue;
      }
      if (p < len && s[p] == '{') {
        size_t body_s = ++p, body_e, depth = 1;
        while (p < len && depth > 0) {
          if (s[p] == '{') depth++;
          else if (s[p] == '}') depth--;
          if (depth > 0) p++;
        }
        body_e = p;
        if (p < len && s[p] == '}') p++;
        if (cs_eq_ci(s + kw_s, kw_e - kw_s, "keyframes")) {
          capy_cs_parse_keyframes(sh, s + q_s, q_e - q_s, s + body_s, body_e - body_s);
        } else if ((cs_eq_ci(s + kw_s, kw_e - kw_s, "media") &&
             capy_cs_eval_media(sh, s + q_s, q_e - q_s)) ||
            cs_eq_ci(s + kw_s, kw_e - kw_s, "layer") ||
            (cs_eq_ci(s + kw_s, kw_e - kw_s, "supports") &&
             cs_eval_supports(s + q_s, q_e - q_s))) {
          (void)cs_parse_range(sh, s, body_e, body_s, base_url, import_fn, import_ctx);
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
      p = capy_cs_parse_decls_pub(sh, s, len, p, &ds, &dc);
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

int capy_style_parse_ex(struct capy_style_sheet *sheet, const char *css,
                        size_t css_len, const char *base_url,
                        capy_style_import_fn import_fn, void *import_ctx) {
  if (!sheet || !css || css_len == 0u) return 0;
  (void)cs_parse_range(sheet, css, css_len, 0u, base_url, import_fn, import_ctx);
  return 1;
}

int capy_style_parse(struct capy_style_sheet *sheet, const char *css,
                     size_t css_len) {
  return capy_style_parse_ex(sheet, css, css_len, NULL, NULL, NULL);
}

/* ---- Property application ---------------------------------------------- */

size_t capy_cs_split_tokens(const char *s, size_t len,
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

void capy_cs_resolve_vars_ex(const struct capy_style_sheet *sh,
                               const struct capy_style_tree *tree,
                               struct capy_style_computed *st,
                               const char *in, size_t ilen, char *out,
                               size_t ocap, size_t *olen_out,
                               const char *visited[12], size_t vdepth) {
  size_t i = 0u, o = 0u;
  while (i < ilen && o + 1u < ocap) {
    if (i + 4u < ilen && in[i] == 'v' && in[i + 1u] == 'a' &&
        in[i + 2u] == 'r' && in[i + 3u] == '(') {
      size_t p = i + 4u, ns, ne, fs = 0u, fe = 0u;
      int has_fb = 0, cycle = 0, paren = 1;
      const char *val;
      while (p < ilen && cs_is_space(in[p])) p++;
      ns = p;
      while (p < ilen && in[p] != ',' && in[p] != ')' && !cs_is_space(in[p])) p++;
      ne = p;
      while (p < ilen && paren > 0 && in[p] != ',') {
        if (in[p] == '(') paren++;
        else if (in[p] == ')') { paren--; if (paren == 0) break; }
        p++;
      }
      if (p < ilen && paren == 1 && in[p] == ',') {
        fs = ++p;
        while (p < ilen && paren > 0) {
          if (in[p] == '(') paren++;
          else if (in[p] == ')') { paren--; if (paren == 0) break; }
          p++;
        }
        fe = p;
        has_fb = 1;
      }
      if (p < ilen && in[p] == ')') p++;
      for (size_t vi = 0u; vi < vdepth; ++vi) {
        if (visited[vi] && cs_eq_exact(visited[vi], strlen(visited[vi]),
                                       in + ns, ne - ns)) {
          cycle = 1;
          if (st) st->var_cycle_hit = 1u;
          break;
        }
      }
      if (!cycle && vdepth < 12u) {
        char nbuf[40];
        size_t nlen = ne - ns;
        val = cs_lookup_var(sh, tree, in + ns, nlen);
        if (val && val[0]) {
          if (nlen < sizeof(nbuf)) {
            uint8_t prev_cyc = st ? st->var_cycle_hit : 0u;
            size_t sub_len = 0u;
            memcpy(nbuf, in + ns, nlen);
            nbuf[nlen] = '\0';
            visited[vdepth] = nbuf;
            if (cs_find_substr(val, strlen(val), "var(") != NULL) {
              capy_cs_resolve_vars_ex(sh, tree, st, val, strlen(val),
                                 out + o, ocap - o, &sub_len, visited, vdepth + 1u);
            } else {
              size_t k = 0u;
              while (val[k] && o + sub_len + 1u < ocap) {
                out[o + sub_len] = val[k++];
                sub_len++;
              }
            }
            visited[vdepth] = NULL;
            if (sub_len > 0u && !(st && st->var_cycle_hit && !prev_cyc)) {
              o += sub_len;
              i = p;
              continue;
            }
          }
        }
      }
      if (has_fb) {
        const char *fp = in + fs;
        size_t fl = fe - fs;
        size_t sub_len = 0u;
        cs_trim(&fp, &fl);
        capy_cs_resolve_vars_ex(sh, tree, st, fp, fl, out + o, ocap - o,
                           &sub_len, visited, vdepth);
        o += sub_len;
      }
      i = p;
    } else {
      out[o++] = in[i++];
    }
  }
  out[o] = '\0';
  *olen_out = o;
}

void capy_cs_parse_box4(const char *val, size_t vlen, uint32_t fs,
                          uint32_t vw, uint32_t vh, int32_t out[4],
                          int out_auto[4]) {
  const char *tp[16];
  size_t tl[16], n = capy_cs_split_tokens(val, vlen, tp, tl);
  int32_t v[4] = {0, 0, 0, 0};
  int au[4] = {0, 0, 0, 0};
  size_t i;
  for (i = 0u; i < n && i < 4u; ++i) {
    struct capy_len l;
    if (capy_cs_parse_len(tp[i], tl[i], fs, vw, vh, &l)) {
      if (l.unit == CAPY_LEN_AUTO) au[i] = 1;
      else v[i] = capy_cs_len_to_px(l);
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

void capy_cs_parse_gradient(const char *s, size_t len,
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
  n = capy_cs_split_tokens(s + arg_s, arg_e - arg_s, tp, tl);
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

uint16_t capy_cs_intern_bg_url(struct capy_style_tree *tree, const char *u,
                                 size_t ulen) {
  size_t i, n;
  if (!tree || !u || ulen == 0u) return 0u;
  n = ulen < CAPY_STYLE_BG_URL_MAX - 1u ? ulen : CAPY_STYLE_BG_URL_MAX - 1u;
  for (i = 0u; i < tree->bg_url_count; ++i) {
    if (strlen(tree->bg_urls[i]) == n && memcmp(tree->bg_urls[i], u, n) == 0)
      return (uint16_t)(i + 1u);
  }
  if (tree->bg_url_count >= CAPY_STYLE_MAX_BG_URLS) return 0u;
  i = tree->bg_url_count++;
  memcpy(tree->bg_urls[i], u, n);
  tree->bg_urls[i][n] = '\0';
  return (uint16_t)(i + 1u);
}

int capy_cs_extract_url(const char *val, size_t vlen, const char **out_p,
                          size_t *out_len) {
  const char *u = cs_find_substr(val, vlen, "url(");
  size_t rem, s = 4u, e;
  if (!u) return 0;
  rem = vlen - (size_t)(u - val);
  while (s < rem && (cs_is_space(u[s]) || u[s] == '"' || u[s] == '\'')) s++;
  e = s;
  while (e < rem && u[e] != ')' && u[e] != '"' && u[e] != '\'') e++;
  while (e > s && cs_is_space(u[e - 1u])) e--;
  if (e <= s) return 0;
  *out_p = u + s;
  *out_len = e - s;
  return 1;
}
