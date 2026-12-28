/*
 * capy-browser-core (P08/P09, Etapa 16B): @import (cycle-safe hook),
 * @keyframes parser & monotonic-clock sampler, CSS transform/filter/animation
 * parsers, and ::before / ::after content() evaluation.
 * Pure freestanding C11, zero malloc.
 */
#include "css_style_int.h"

#include <string.h>

static void csa_copy(char *dst, size_t cap, const char *src, size_t len) {
  size_t i = 0u;
  if (!dst || cap == 0u) return;
  while (i < len && i + 1u < cap) { dst[i] = src[i]; i++; }
  dst[i] = '\0';
}

static int csa_seen_import(const struct capy_style_sheet *sh, const char *url) {
  size_t i;
  for (i = 0u; i < sh->imported_count; ++i) {
    if (strcmp(sh->imported_urls[i], url) == 0) return 1;
  }
  return 0;
}

static void csa_resolve_rel(const char *base, const char *rel, size_t rlen,
                            char *out, size_t cap) {
  size_t i = 0u, blen = 0u, last_slash = 0u;
  int has_scheme = 0, has_slash = 0;
  if (cap == 0u) return;
  out[0] = '\0';
  for (i = 0u; i < rlen; ++i) {
    if (rel[i] == ':' && i > 0u) { has_scheme = 1; break; }
    if (rel[i] == '/' || rel[i] == '?' || rel[i] == '#') break;
  }
  if (has_scheme || !base || !base[0]) {
    csa_copy(out, cap, rel, rlen);
    return;
  }
  blen = strlen(base);
  if (rlen > 0u && rel[0] == '/') {
    size_t k = 0u, slashes = 0u;
    while (k < blen && slashes < 3u) {
      if (base[k] == '/') slashes++;
      if (slashes < 3u) k++;
    }
    if (slashes == 3u) blen = k;
    else blen = strlen(base);
    csa_copy(out, cap, base, blen);
    i = strlen(out);
    if (i < cap) csa_copy(out + i, cap - i, rel, rlen);
    return;
  }
  for (i = 0u; i < blen; ++i) {
    if (base[i] == '?' || base[i] == '#') break;
    if (base[i] == '/') { last_slash = i; has_slash = 1; }
  }
  if (has_slash) blen = last_slash + 1u;
  while (rlen >= 2u && rel[0] == '.' && rel[1] == '/') {
    rel += 2u; rlen -= 2u;
  }
  while (rlen >= 3u && rel[0] == '.' && rel[1] == '.' && rel[2] == '/') {
    size_t j = blen;
    if (j > 0u && out[0] == '\0' && base[j - 1u] == '/') j--;
    while (j > 0u && base[j - 1u] != '/') j--;
    if (j > 0u) blen = j;
    rel += 3u; rlen -= 3u;
  }
  csa_copy(out, cap, base, blen);
  i = strlen(out);
  if (i < cap) csa_copy(out + i, cap - i, rel, rlen);
}

void capy_cs_handle_import(struct capy_style_sheet *sh, const char *query,
                           size_t qlen, const char *base_url,
                           capy_style_import_fn import_fn, void *import_ctx) {
  const char *p = query, *up = NULL, *mq = NULL;
  size_t len = qlen, ulen = 0u, mqlen = 0u, i = 0u;
  char resolved[CAPY_STYLE_IMPORT_URL_MAX];
  char base_copy[CAPY_STYLE_IMPORT_URL_MAX];
  const char *ext_css = NULL;
  size_t ext_len = 0u;

  if (!sh || !import_fn || sh->import_depth >= CAPY_STYLE_MAX_IMPORT_DEPTH ||
      sh->imported_count >= CAPY_STYLE_MAX_IMPORTS)
    return;
  cs_trim(&p, &len);
  if (len == 0u) return;
  if (len >= 4u && cs_eq_ci(p, 4u, "url(")) {
    size_t e = 4u;
    if (!capy_cs_extract_url(p, len, &up, &ulen)) return;
    while (e < len && p[e] != ')') e++;
    if (e < len) e++;
    mq = p + e;
    mqlen = len - e;
  } else if (p[0] == '"' || p[0] == '\'') {
    char q = p[0];
    i = 1u;
    while (i < len && p[i] != q) i++;
    if (i <= 1u || i >= len) return;
    up = p + 1u;
    ulen = i - 1u;
    mq = p + i + 1u;
    mqlen = len - (i + 1u);
  } else {
    return;
  }
  cs_trim(&mq, &mqlen);
  if (mqlen > 0u && !capy_cs_eval_media(sh, mq, mqlen)) return;

  if (base_url && base_url[0]) {
    csa_copy(base_copy, sizeof(base_copy), base_url, strlen(base_url));
    if (sh->imported_count == 0u && !csa_seen_import(sh, base_copy) &&
        sh->imported_count < CAPY_STYLE_MAX_IMPORTS) {
      csa_copy(sh->imported_urls[sh->imported_count++],
               CAPY_STYLE_IMPORT_URL_MAX, base_copy, strlen(base_copy));
    }
  }
  csa_resolve_rel(base_url, up, ulen, resolved, sizeof(resolved));
  if (resolved[0] == '\0' || csa_seen_import(sh, resolved)) return;
  if (sh->imported_count >= CAPY_STYLE_MAX_IMPORTS) return;
  csa_copy(sh->imported_urls[sh->imported_count++], CAPY_STYLE_IMPORT_URL_MAX,
           resolved, strlen(resolved));

  if (import_fn(import_ctx, resolved, strlen(resolved), &ext_css, &ext_len) == 0 &&
      ext_css && ext_len > 0u) {
    sh->import_depth++;
    (void)capy_style_parse_ex(sh, ext_css, ext_len, resolved, import_fn, import_ctx);
    sh->import_depth--;
  }
}

void capy_cs_parse_keyframes(struct capy_style_sheet *sh, const char *name,
                             size_t nlen, const char *body, size_t blen) {
  size_t p = 0u;
  size_t kf_idx;
  cs_trim(&name, &nlen);
  if (!sh || nlen == 0u || sh->keyframe_count >= CAPY_STYLE_MAX_KEYFRAMES) return;
  kf_idx = sh->keyframe_count++;
  csa_copy(sh->keyframes[kf_idx].name, sizeof(sh->keyframes[kf_idx].name), name, nlen);
  sh->keyframes[kf_idx].stop_count = 0u;

  while (p < blen && sh->keyframes[kf_idx].stop_count < CAPY_STYLE_MAX_KF_STOPS) {
    size_t sel_s, sel_e, ds = 0u, dc = 0u;
    int32_t pct_fp = -1;
    while (p < blen && cs_is_space(body[p])) p++;
    if (p >= blen) break;
    sel_s = p;
    while (p < blen && body[p] != '{') p++;
    sel_e = p;
    if (p >= blen) break;
    p++; /* '{' */
    p = capy_cs_parse_decls_pub(sh, body, blen, p, &ds, &dc);
    {
      const char *sp = body + sel_s;
      size_t sl = sel_e - sel_s;
      cs_trim(&sp, &sl);
      if (cs_eq_ci(sp, sl, "from")) pct_fp = 0;
      else if (cs_eq_ci(sp, sl, "to")) pct_fp = 1000;
      else {
        size_t np = 0u;
        int32_t raw = 0;
        if (cs_parse_fp100(sp, sl, &np, &raw)) {
          pct_fp = raw / 10; /* 0..1000 */
          if (pct_fp < 0) pct_fp = 0;
          if (pct_fp > 1000) pct_fp = 1000;
        }
      }
      if (pct_fp >= 0 && dc > 0u) {
        size_t si = sh->keyframes[kf_idx].stop_count++;
        sh->keyframes[kf_idx].stops[si].pct_x10 = (uint16_t)pct_fp;
        sh->keyframes[kf_idx].stops[si].decl_start = ds;
        sh->keyframes[kf_idx].stops[si].decl_count = dc;
      }
    }
  }
  /* Insertion sort stops ascending by pct_x10. */
  for (size_t i = 1u; i < sh->keyframes[kf_idx].stop_count; ++i) {
    size_t j = i;
    while (j > 0u &&
           sh->keyframes[kf_idx].stops[j - 1u].pct_x10 >
               sh->keyframes[kf_idx].stops[j].pct_x10) {
      size_t ds = sh->keyframes[kf_idx].stops[j].decl_start;
      size_t dc = sh->keyframes[kf_idx].stops[j].decl_count;
      uint16_t px = sh->keyframes[kf_idx].stops[j].pct_x10;
      sh->keyframes[kf_idx].stops[j] = sh->keyframes[kf_idx].stops[j - 1u];
      sh->keyframes[kf_idx].stops[j - 1u].pct_x10 = px;
      sh->keyframes[kf_idx].stops[j - 1u].decl_start = ds;
      sh->keyframes[kf_idx].stops[j - 1u].decl_count = dc;
      j--;
    }
  }
}

static int32_t csa_parse_angle_deg(const char *s, size_t len) {
  size_t p = 0u;
  int32_t fp = 0;
  cs_trim(&s, &len);
  if (!cs_parse_fp100(s, len, &p, &fp)) return 0;
  while (p < len && cs_is_space(s[p])) p++;
  if (cs_eq_ci(s + p, len - p, "turn")) return (fp * 360) / 100;
  if (cs_eq_ci(s + p, len - p, "rad")) return (int32_t)(((int64_t)fp * 57295) / 100000);
  return fp / 100;
}

void capy_cs_parse_transform(const char *val, size_t vlen,
                             struct capy_style_computed *st) {
  size_t i = 0u;
  if (cs_eq_ci(val, vlen, "none")) {
    st->has_transform = 0;
    st->tx_px = st->ty_px = st->rotate_deg = 0;
    st->scale_x_pct = st->scale_y_pct = 100;
    return;
  }
  st->has_transform = 1;
  st->scale_x_pct = 100;
  st->scale_y_pct = 100;
  st->tx_px = 0; st->ty_px = 0; st->rotate_deg = 0;
  while (i < vlen) {
    size_t fn_s, fn_e, arg_s, arg_e;
    while (i < vlen && cs_is_space(val[i])) i++;
    fn_s = i;
    while (i < vlen && val[i] != '(' && !cs_is_space(val[i])) i++;
    fn_e = i;
    while (i < vlen && val[i] != '(') i++;
    if (i >= vlen) break;
    arg_s = ++i;
    while (i < vlen && val[i] != ')') i++;
    arg_e = i;
    if (i < vlen) i++;
    {
      const char *fn = val + fn_s, *arg = val + arg_s;
      size_t fl = fn_e - fn_s, al = arg_e - arg_s;
      const char *tp[16];
      size_t tl[16], n = capy_cs_split_tokens(arg, al, tp, tl);
      if (cs_eq_ci(fn, fl, "translate") && n >= 1u) {
        struct capy_len lx, ly;
        if (capy_cs_parse_len(tp[0], tl[0], st->font_size, 1280u, 720u, &lx))
          st->tx_px += capy_cs_len_to_px(lx);
        if (n >= 2u && capy_cs_parse_len(tp[1], tl[1], st->font_size, 1280u, 720u, &ly))
          st->ty_px += capy_cs_len_to_px(ly);
      } else if (cs_eq_ci(fn, fl, "translatex") && n >= 1u) {
        struct capy_len lx;
        if (capy_cs_parse_len(tp[0], tl[0], st->font_size, 1280u, 720u, &lx))
          st->tx_px += capy_cs_len_to_px(lx);
      } else if (cs_eq_ci(fn, fl, "translatey") && n >= 1u) {
        struct capy_len ly;
        if (capy_cs_parse_len(tp[0], tl[0], st->font_size, 1280u, 720u, &ly))
          st->ty_px += capy_cs_len_to_px(ly);
      } else if (cs_eq_ci(fn, fl, "scale") && n >= 1u) {
        size_t p0 = 0u;
        int32_t sx = 100, sy = 100;
        if (cs_parse_fp100(tp[0], tl[0], &p0, &sx)) {
          sy = sx;
          if (n >= 2u) { p0 = 0u; (void)cs_parse_fp100(tp[1], tl[1], &p0, &sy); }
          st->scale_x_pct = sx;
          st->scale_y_pct = sy;
        }
      } else if (cs_eq_ci(fn, fl, "scalex") && n >= 1u) {
        size_t p0 = 0u;
        int32_t sx = 100;
        if (cs_parse_fp100(tp[0], tl[0], &p0, &sx)) st->scale_x_pct = sx;
      } else if (cs_eq_ci(fn, fl, "scaley") && n >= 1u) {
        size_t p0 = 0u;
        int32_t sy = 100;
        if (cs_parse_fp100(tp[0], tl[0], &p0, &sy)) st->scale_y_pct = sy;
      } else if (cs_eq_ci(fn, fl, "rotate") && n >= 1u) {
        st->rotate_deg += csa_parse_angle_deg(tp[0], tl[0]);
      }
    }
  }
}

void capy_cs_parse_filter(const char *val, size_t vlen,
                          struct capy_style_computed *st) {
  size_t i = 0u;
  if (cs_eq_ci(val, vlen, "none")) {
    st->has_filter = 0;
    st->filter_blur_px = 0u;
    st->filter_brightness_pct = 100u;
    st->filter_opacity_pct = 100u;
    st->filter_grayscale_pct = 0u;
    return;
  }
  st->has_filter = 1;
  st->filter_blur_px = 0u;
  st->filter_brightness_pct = 100u;
  st->filter_opacity_pct = 100u;
  st->filter_grayscale_pct = 0u;
  while (i < vlen) {
    size_t fn_s, fn_e, arg_s, arg_e;
    while (i < vlen && cs_is_space(val[i])) i++;
    fn_s = i;
    while (i < vlen && val[i] != '(' && !cs_is_space(val[i])) i++;
    fn_e = i;
    while (i < vlen && val[i] != '(') i++;
    if (i >= vlen) break;
    arg_s = ++i;
    while (i < vlen && val[i] != ')') i++;
    arg_e = i;
    if (i < vlen) i++;
    {
      const char *fn = val + fn_s, *arg = val + arg_s;
      size_t fl = fn_e - fn_s, al = arg_e - arg_s, p0 = 0u;
      int32_t fp = 0;
      cs_trim(&arg, &al);
      if (cs_eq_ci(fn, fl, "blur")) {
        struct capy_len lv;
        if (capy_cs_parse_len(arg, al, st->font_size, 1280u, 720u, &lv)) {
          int32_t px = capy_cs_len_to_px(lv);
          st->filter_blur_px = px > 0 ? (uint32_t)px : 0u;
        }
      } else if (cs_parse_fp100(arg, al, &p0, &fp)) {
        int is_pct = (p0 < al && arg[p0] == '%');
        int32_t pct = is_pct ? (fp / 100) : fp;
        if (pct < 0) pct = 0;
        if (pct > 1000) pct = 1000;
        if (cs_eq_ci(fn, fl, "brightness")) st->filter_brightness_pct = (uint16_t)pct;
        else if (cs_eq_ci(fn, fl, "opacity"))
          st->filter_opacity_pct = (uint16_t)(pct > 100 ? 100 : pct);
        else if (cs_eq_ci(fn, fl, "grayscale"))
          st->filter_grayscale_pct = (uint16_t)(pct > 100 ? 100 : pct);
      }
    }
  }
}

static uint32_t csa_parse_time_ms(const char *s, size_t len) {
  size_t p = 0u;
  int32_t fp = 0;
  cs_trim(&s, &len);
  if (!cs_parse_fp100(s, len, &p, &fp) || fp <= 0) return 0u;
  while (p < len && cs_is_space(s[p])) p++;
  if (cs_eq_ci(s + p, len - p, "ms")) return (uint32_t)(fp / 100);
  return (uint32_t)(fp * 10); /* seconds * 1000 / 100 */
}

void capy_cs_parse_animation(const char *prop, size_t plen, const char *val,
                             size_t vlen, struct capy_style_computed *st) {
  if (cs_eq_ci(prop, plen, "animation-name")) {
    csa_copy(st->anim_name, sizeof(st->anim_name), val, vlen);
    st->anim_has_spec = st->anim_name[0] ? 1u : 0u;
  } else if (cs_eq_ci(prop, plen, "animation-duration")) {
    st->anim_duration_ms = csa_parse_time_ms(val, vlen);
  } else if (cs_eq_ci(prop, plen, "animation-delay")) {
    st->anim_delay_ms = csa_parse_time_ms(val, vlen);
  } else if (cs_eq_ci(prop, plen, "animation-iteration-count")) {
    if (cs_eq_ci(val, vlen, "infinite")) st->anim_infinite = 1;
    else {
      size_t p = 0u;
      int32_t n = 1;
      if (cs_parse_int(val, vlen, &p, &n) && n > 0) {
        st->anim_infinite = 0;
        st->anim_iterations = (uint32_t)n;
      }
    }
  } else if (cs_eq_ci(prop, plen, "animation")) {
    const char *tp[16];
    size_t tl[16], n = capy_cs_split_tokens(val, vlen, tp, tl), i;
    int got_dur = 0;
    st->anim_name[0] = '\0';
    st->anim_duration_ms = 0u;
    st->anim_delay_ms = 0u;
    st->anim_infinite = 0;
    st->anim_iterations = 1u;
    for (i = 0u; i < n; ++i) {
      if (cs_eq_ci(tp[i], tl[i], "none")) { st->anim_has_spec = 0u; return; }
      if (cs_eq_ci(tp[i], tl[i], "infinite")) { st->anim_infinite = 1; continue; }
      if (cs_eq_ci(tp[i], tl[i], "linear") || cs_eq_ci(tp[i], tl[i], "ease") ||
          cs_eq_ci(tp[i], tl[i], "ease-in") || cs_eq_ci(tp[i], tl[i], "ease-out") ||
          cs_eq_ci(tp[i], tl[i], "ease-in-out") || cs_eq_ci(tp[i], tl[i], "forwards") ||
          cs_eq_ci(tp[i], tl[i], "alternate") || cs_eq_ci(tp[i], tl[i], "both")) {
        continue;
      }
      if ((tl[i] > 2u && cs_eq_ci(tp[i] + tl[i] - 2u, 2u, "ms")) ||
          (tl[i] > 1u && cs_lower(tp[i][tl[i] - 1u]) == 's' &&
           tp[i][0] >= '0' && tp[i][0] <= '9')) {
        uint32_t ms = csa_parse_time_ms(tp[i], tl[i]);
        if (!got_dur) { st->anim_duration_ms = ms; got_dur = 1; }
        else st->anim_delay_ms = ms;
        continue;
      }
      if (tp[i][0] >= '0' && tp[i][0] <= '9') {
        size_t p = 0u;
        int32_t it = 1;
        if (cs_parse_int(tp[i], tl[i], &p, &it) && it > 0)
          st->anim_iterations = (uint32_t)it;
        continue;
      }
      if (!st->anim_name[0]) csa_copy(st->anim_name, sizeof(st->anim_name), tp[i], tl[i]);
    }
    st->anim_has_spec = st->anim_name[0] ? 1u : 0u;
  }
}

int capy_cs_eval_content(const struct capy_dom_doc *dom,
                         const struct capy_dom_node *nd,
                         const char *val, size_t vlen,
                         char *out, size_t cap, size_t *out_len) {
  size_t o = 0u, i = 0u;
  if (!out || cap == 0u || !out_len) return 0;
  out[0] = '\0';
  *out_len = 0u;
  cs_trim(&val, &vlen);
  if (vlen == 0u || cs_eq_ci(val, vlen, "none") || cs_eq_ci(val, vlen, "normal"))
    return 0;
  while (i < vlen && o + 1u < cap) {
    while (i < vlen && cs_is_space(val[i])) i++;
    if (i >= vlen) break;
    if (val[i] == '"' || val[i] == '\'') {
      char q = val[i++];
      while (i < vlen && val[i] != q && o + 1u < cap) {
        if (val[i] == '\\' && i + 1u < vlen) {
          i++;
          if (val[i] == 'n') out[o++] = '\n';
          else if (val[i] == 't') out[o++] = '\t';
          else out[o++] = val[i];
          i++;
        } else {
          out[o++] = val[i++];
        }
      }
      if (i < vlen && val[i] == q) i++;
    } else if (i + 5u <= vlen && cs_eq_ci(val + i, 5u, "attr(")) {
      size_t as, ae, aoff = 0u, alen = 0u;
      char aname[48];
      i += 5u;
      as = i;
      while (i < vlen && val[i] != ')') i++;
      ae = i;
      if (i < vlen) i++;
      {
        const char *ap = val + as;
        size_t nl = ae - as;
        cs_trim(&ap, &nl);
        csa_copy(aname, sizeof(aname), ap, nl);
        if (dom && nd && capy_dom_find_attr(dom, nd, aname, &aoff, &alen)) {
          size_t k;
          for (k = 0u; k < alen && o + 1u < cap; ++k)
            out[o++] = dom->strings[aoff + k];
        }
      }
    } else {
      break;
    }
  }
  out[o] = '\0';
  *out_len = o;
  return 1;
}

static uint32_t csa_lerp_argb(uint32_t a, uint32_t b, int32_t t1000) {
  uint32_t out = 0u;
  int s;
  for (s = 0; s < 32; s += 8) {
    int32_t ca = (int32_t)((a >> s) & 0xFFu);
    int32_t cb = (int32_t)((b >> s) & 0xFFu);
    int32_t cv = ca + ((cb - ca) * t1000) / 1000;
    if (cv < 0) cv = 0;
    if (cv > 255) cv = 255;
    out |= ((uint32_t)cv) << s;
  }
  return out;
}

static int32_t csa_lerp_i32(int32_t a, int32_t b, int32_t t1000) {
  return a + (int32_t)(((int64_t)(b - a) * t1000) / 1000);
}

static void csa_apply_kf_stop(const struct capy_style_sheet *sh,
                              size_t dstart, size_t dcount,
                              struct capy_style_computed *dst) {
  size_t i;
  for (i = 0u; i < dcount; ++i) {
    const struct capy_style_decl *d = &sh->decls[dstart + i];
    capy_cs_apply_decl_basic(sh, NULL, dst, sh->strings + d->prop_off, d->prop_len,
                             sh->strings + d->val_off, d->val_len,
                             sh->viewport_w, sh->viewport_h);
  }
}

int capy_style_sample_animation(const struct capy_style_sheet *sheet,
                                struct capy_style_computed *st,
                                uint64_t now_ms, int reduce_motion) {
  size_t ki, si, s0 = 0u, s1 = 0u;
  uint32_t dur, pct_x10 = 1000u;
  int32_t t1000 = 0;
  struct capy_style_computed a, b;

  if (!sheet || !st || !st->anim_has_spec || st->anim_name[0] == '\0') return 0;
  for (ki = 0u; ki < sheet->keyframe_count; ++ki) {
    if (strcmp(sheet->keyframes[ki].name, st->anim_name) == 0) break;
  }
  if (ki >= sheet->keyframe_count || sheet->keyframes[ki].stop_count == 0u) return 0;

  if (reduce_motion || st->anim_duration_ms == 0u) {
    pct_x10 = 1000u;
  } else if (now_ms < st->anim_delay_ms) {
    pct_x10 = 0u;
  } else {
    uint64_t elapsed = now_ms - st->anim_delay_ms;
    dur = st->anim_duration_ms;
    if (st->anim_infinite) {
      pct_x10 = (uint32_t)(((elapsed % dur) * 1000u) / dur);
    } else {
      uint64_t iters = st->anim_iterations ? st->anim_iterations : 1u;
      uint64_t total = (uint64_t)dur * iters;
      if (elapsed >= total) pct_x10 = 1000u;
      else pct_x10 = (uint32_t)(((elapsed % dur) * 1000u) / dur);
    }
  }

  s0 = 0u;
  s1 = sheet->keyframes[ki].stop_count - 1u;
  for (si = 0u; si < sheet->keyframes[ki].stop_count; ++si) {
    if (sheet->keyframes[ki].stops[si].pct_x10 <= pct_x10) s0 = si;
    if (sheet->keyframes[ki].stops[si].pct_x10 >= pct_x10) { s1 = si; break; }
  }
  a = *st;
  b = *st;
  csa_apply_kf_stop(sheet, sheet->keyframes[ki].stops[s0].decl_start,
                    sheet->keyframes[ki].stops[s0].decl_count, &a);
  csa_apply_kf_stop(sheet, sheet->keyframes[ki].stops[s1].decl_start,
                    sheet->keyframes[ki].stops[s1].decl_count, &b);
  if (s0 != s1 && sheet->keyframes[ki].stops[s1].pct_x10 >
                      sheet->keyframes[ki].stops[s0].pct_x10) {
    t1000 = (int32_t)(((pct_x10 - sheet->keyframes[ki].stops[s0].pct_x10) * 1000u) /
                      (sheet->keyframes[ki].stops[s1].pct_x10 -
                       sheet->keyframes[ki].stops[s0].pct_x10));
  } else {
    t1000 = 0;
  }

  st->opacity = (uint8_t)csa_lerp_i32(a.opacity, b.opacity, t1000);
  st->color = csa_lerp_argb(a.color, b.color, t1000);
  st->bg_color = csa_lerp_argb(a.bg_color, b.bg_color, t1000);
  st->border_radius = csa_lerp_i32(a.border_radius, b.border_radius, t1000);
  if (a.width.unit == CAPY_LEN_PX && b.width.unit == CAPY_LEN_PX) {
    st->width.unit = CAPY_LEN_PX;
    st->width.value = csa_lerp_i32(a.width.value, b.width.value, t1000);
  }
  if (a.height.unit == CAPY_LEN_PX && b.height.unit == CAPY_LEN_PX) {
    st->height.unit = CAPY_LEN_PX;
    st->height.value = csa_lerp_i32(a.height.value, b.height.value, t1000);
  }
  if (a.left.unit == CAPY_LEN_PX && b.left.unit == CAPY_LEN_PX) {
    st->left.unit = CAPY_LEN_PX;
    st->left.value = csa_lerp_i32(a.left.value, b.left.value, t1000);
  }
  if (a.top.unit == CAPY_LEN_PX && b.top.unit == CAPY_LEN_PX) {
    st->top.unit = CAPY_LEN_PX;
    st->top.value = csa_lerp_i32(a.top.value, b.top.value, t1000);
  }
  if (a.has_transform || b.has_transform) {
    int32_t asx = a.has_transform ? a.scale_x_pct : 100;
    int32_t asy = a.has_transform ? a.scale_y_pct : 100;
    int32_t bsx = b.has_transform ? b.scale_x_pct : 100;
    int32_t bsy = b.has_transform ? b.scale_y_pct : 100;
    st->has_transform = 1;
    st->tx_px = csa_lerp_i32(a.tx_px, b.tx_px, t1000);
    st->ty_px = csa_lerp_i32(a.ty_px, b.ty_px, t1000);
    st->scale_x_pct = csa_lerp_i32(asx, bsx, t1000);
    st->scale_y_pct = csa_lerp_i32(asy, bsy, t1000);
    st->rotate_deg = csa_lerp_i32(a.rotate_deg, b.rotate_deg, t1000);
  }
  if (a.has_filter || b.has_filter) {
    int32_t ab = a.has_filter ? (int32_t)a.filter_brightness_pct : 100;
    int32_t bb = b.has_filter ? (int32_t)b.filter_brightness_pct : 100;
    int32_t ao = a.has_filter ? (int32_t)a.filter_opacity_pct : 100;
    int32_t bo = b.has_filter ? (int32_t)b.filter_opacity_pct : 100;
    st->has_filter = 1;
    st->filter_blur_px = (uint32_t)csa_lerp_i32((int32_t)a.filter_blur_px,
                                                (int32_t)b.filter_blur_px, t1000);
    st->filter_brightness_pct = (uint16_t)csa_lerp_i32(ab, bb, t1000);
    st->filter_opacity_pct = (uint16_t)csa_lerp_i32(ao, bo, t1000);
    st->filter_grayscale_pct = (uint16_t)csa_lerp_i32((int32_t)a.filter_grayscale_pct,
                                                      (int32_t)b.filter_grayscale_pct, t1000);
  }
  return 1;
}

int capy_style_sample_tree(const struct capy_style_sheet *sheet,
                           struct capy_style_tree *tree,
                           uint64_t now_ms, int reduce_motion) {
  size_t i;
  int any = 0;
  if (!sheet || !tree) return 0;
  for (i = 0u; i < tree->node_count; ++i) {
    if (tree->styles[i].anim_has_spec)
      any |= capy_style_sample_animation(sheet, &tree->styles[i], now_ms, reduce_motion);
  }
  return any;
}

const struct capy_style_pseudo *capy_style_find_pseudo(
    const struct capy_style_tree *tree, size_t owner_node, int is_after) {
  size_t i;
  if (!tree) return NULL;
  for (i = 0u; i < tree->pseudo_count; ++i) {
    if (tree->pseudos[i].owner_node == owner_node &&
        (int)tree->pseudos[i].is_after == (is_after ? 1 : 0))
      return &tree->pseudos[i];
  }
  return NULL;
}
