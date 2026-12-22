/*
 * CapyJS Canvas 2D backend APIs (split from capy_js_canvas.c <= 900 LOC).
 */
#include "capy_js_canvas_int.h"

#include <string.h>

void capy_js_canvas2d_init(struct capy_js_canvas *cv, size_t dom_node,
                           uint32_t w, uint32_t h) {
  size_t i, total;
  if (!cv) return;
  if (w == 0u) w = 320u;
  if (h == 0u) h = 200u;
  if (w > CAPY_JS_CANVAS_MAX_W) w = CAPY_JS_CANVAS_MAX_W;
  if (h > CAPY_JS_CANVAS_MAX_H) h = CAPY_JS_CANVAS_MAX_H;
  cv->in_use = 1;
  cv->dom_node = dom_node;
  cv->width = w;
  cv->height = h;
  cv->dirty = 1;
  cv->fill_color = 0xFF000000u;
  cv->stroke_color = 0xFF000000u;
  cv->line_width = 1.0;
  cv->tx = 0.0; cv->ty = 0.0;
  cv->sx = 1.0; cv->sy = 1.0;
  cv->rot = 0.0;
  cv->font_scale = 1;
  capy_js_copy_cstr(cv->fill_style_str, sizeof(cv->fill_style_str), "#000000", 7u);
  capy_js_copy_cstr(cv->stroke_style_str, sizeof(cv->stroke_style_str), "#000000", 7u);
  capy_js_copy_cstr(cv->font_str, sizeof(cv->font_str), "10px monospace", 14u);
  cv->path_count = 0u;
  cv->save_depth = 0u;
  total = (size_t)w * (size_t)h;
  for (i = 0u; i < total; ++i) cv->pixels[i] = 0u;
}

void capy_js_canvas2d_set_prop(struct capy_js_canvas *cv, const char *prop,
                               size_t prop_len, const char *sval, size_t slen,
                               double nval) {
  if (!cv || !prop) return;
  if (capy_cv_eq_ci(prop, prop_len, "fillStyle") && sval) {
    capy_js_copy_cstr(cv->fill_style_str, sizeof(cv->fill_style_str), sval, slen);
    cv->fill_color = capy_cv_parse_color(sval, slen, cv->fill_color);
  } else if (capy_cv_eq_ci(prop, prop_len, "strokeStyle") && sval) {
    capy_js_copy_cstr(cv->stroke_style_str, sizeof(cv->stroke_style_str), sval, slen);
    cv->stroke_color = capy_cv_parse_color(sval, slen, cv->stroke_color);
  } else if (capy_cv_eq_ci(prop, prop_len, "lineWidth")) {
    if (!capy_js_isnan(nval) && nval > 0.0)
      cv->line_width = nval > 32.0 ? 32.0 : nval;
  } else if (capy_cv_eq_ci(prop, prop_len, "font") && sval) {
    size_t i = 0u;
    capy_js_copy_cstr(cv->font_str, sizeof(cv->font_str), sval, slen);
    while (i < slen && !(sval[i] >= '0' && sval[i] <= '9')) i++;
    if (i < slen) {
      int ok = 0;
      int64_t px = capy_js_parse_int_str(sval + i, slen - i, 10, &ok);
      if (ok && px > 0) {
        int sc = (int)((px + 4) / 8);
        if (sc < 1) sc = 1;
        if (sc > 4) sc = 4;
        cv->font_scale = sc;
      }
    }
  }
}

double capy_js_canvas2d_measure_text(const struct capy_js_canvas *cv,
                                     const char *s, size_t len) {
  int32_t scale = (cv && cv->font_scale > 0) ? cv->font_scale : 1;
  (void)s;
  return (double)((int32_t)len * 6 * scale);
}

void capy_js_canvas2d_op(struct capy_js_canvas *cv, const char *m, size_t mlen,
                         const double *a, size_t n, const char *text,
                         size_t tlen) {
  if (!cv || !m) return;
  if (capy_cv_eq_ci(m, mlen, "fillRect") && n >= 4u) {
    double sx = cv->sx != 0.0 ? cv->sx : 1.0, sy = cv->sy != 0.0 ? cv->sy : 1.0;
    capy_cv_fill_rect_raw(cv, (int32_t)capy_js_round(a[0] * sx + cv->tx),
                     (int32_t)capy_js_round(a[1] * sy + cv->ty),
                     (int32_t)capy_js_round(a[2] * sx),
                     (int32_t)capy_js_round(a[3] * sy), cv->fill_color, 0);
    cv->dirty = 1;
  } else if (capy_cv_eq_ci(m, mlen, "clearRect") && n >= 4u) {
    capy_cv_fill_rect_raw(cv, (int32_t)capy_js_round(a[0] + cv->tx),
                     (int32_t)capy_js_round(a[1] + cv->ty),
                     (int32_t)capy_js_round(a[2]),
                     (int32_t)capy_js_round(a[3]), 0u, 1);
    cv->dirty = 1;
  } else if (capy_cv_eq_ci(m, mlen, "strokeRect") && n >= 4u) {
    int32_t x = (int32_t)capy_js_round(a[0] + cv->tx);
    int32_t y = (int32_t)capy_js_round(a[1] + cv->ty);
    int32_t w = (int32_t)capy_js_round(a[2]), h = (int32_t)capy_js_round(a[3]);
    int32_t lw = (int32_t)capy_js_round(cv->line_width);
    if (lw < 1) lw = 1;
    capy_cv_fill_rect_raw(cv, x, y, w, lw, cv->stroke_color, 0);
    capy_cv_fill_rect_raw(cv, x, y + h - lw, w, lw, cv->stroke_color, 0);
    capy_cv_fill_rect_raw(cv, x, y, lw, h, cv->stroke_color, 0);
    capy_cv_fill_rect_raw(cv, x + w - lw, y, lw, h, cv->stroke_color, 0);
    cv->dirty = 1;
  } else if (capy_cv_eq_ci(m, mlen, "beginPath")) {
    cv->path_count = 0u;
  } else if (capy_cv_eq_ci(m, mlen, "closePath")) {
    if (cv->path_count > 1u && cv->path_count < CAPY_JS_CANVAS_MAX_PATH) {
      size_t start = cv->path_count - 1u;
      while (start > 0u && !cv->path[start].is_move) start--;
      cv->path[cv->path_count].x = cv->path[start].x;
      cv->path[cv->path_count].y = cv->path[start].y;
      cv->path[cv->path_count].is_move = 0;
      cv->path_count++;
    }
  } else if (capy_cv_eq_ci(m, mlen, "moveTo") && n >= 2u) {
    capy_cv_path_add(cv, a[0], a[1], 1);
  } else if (capy_cv_eq_ci(m, mlen, "lineTo") && n >= 2u) {
    capy_cv_path_add(cv, a[0], a[1], cv->path_count == 0u);
  } else if (capy_cv_eq_ci(m, mlen, "rect") && n >= 4u) {
    capy_cv_path_add(cv, a[0], a[1], 1);
    capy_cv_path_add(cv, a[0] + a[2], a[1], 0);
    capy_cv_path_add(cv, a[0] + a[2], a[1] + a[3], 0);
    capy_cv_path_add(cv, a[0], a[1] + a[3], 0);
    capy_cv_path_add(cv, a[0], a[1], 0);
  } else if (capy_cv_eq_ci(m, mlen, "arc") && n >= 5u) {
    double span = a[4] - a[3];
    int ccw = (n >= 6u && a[5] != 0.0);
    int segs, s;
    if (a[2] < 0.0) return;
    if (ccw && span > 0.0) span -= 6.28318530717958647692;
    if (!ccw && span < 0.0) span += 6.28318530717958647692;
    segs = (int)(capy_js_fabs(span) * 6.0);
    if (segs < 8) segs = 8;
    if (segs > 32) segs = 32;
    for (s = 0; s <= segs; ++s) {
      double ang = a[3] + span * ((double)s / (double)segs);
      capy_cv_path_add(cv, a[0] + a[2] * capy_js_cos(ang),
                  a[1] + a[2] * capy_js_sin(ang),
                  s == 0 && cv->path_count == 0u);
    }
  } else if (capy_cv_eq_ci(m, mlen, "fill")) {
    capy_cv_fill_path(cv); cv->dirty = 1;
  } else if (capy_cv_eq_ci(m, mlen, "stroke")) {
    capy_cv_stroke_path(cv); cv->dirty = 1;
  } else if ((capy_cv_eq_ci(m, mlen, "fillText") || capy_cv_eq_ci(m, mlen, "strokeText")) &&
             text && n >= 2u) {
    uint32_t old = cv->fill_color;
    if (capy_cv_eq_ci(m, mlen, "strokeText")) cv->fill_color = cv->stroke_color;
    capy_cv_fill_text(cv, text, tlen, a[0], a[1]);
    cv->fill_color = old;
    cv->dirty = 1;
  } else if (capy_cv_eq_ci(m, mlen, "save")) {
    if (cv->save_depth < CAPY_JS_CANVAS_MAX_SAVE) {
      struct capy_js_canvas_state *st = &cv->save_stack[cv->save_depth++];
      st->fill_color = cv->fill_color; st->stroke_color = cv->stroke_color;
      st->line_width = cv->line_width; st->tx = cv->tx; st->ty = cv->ty;
      st->font_scale = cv->font_scale;
    }
  } else if (capy_cv_eq_ci(m, mlen, "restore")) {
    if (cv->save_depth > 0u) {
      struct capy_js_canvas_state *st = &cv->save_stack[--cv->save_depth];
      cv->fill_color = st->fill_color; cv->stroke_color = st->stroke_color;
      cv->line_width = st->line_width; cv->tx = st->tx; cv->ty = st->ty;
      cv->font_scale = st->font_scale;
    }
  } else if (capy_cv_eq_ci(m, mlen, "translate") && n >= 2u) {
    cv->tx += a[0]; cv->ty += a[1];
  } else if (capy_cv_eq_ci(m, mlen, "scale") && n >= 2u) {
    cv->sx = (cv->sx != 0.0 ? cv->sx : 1.0) * a[0];
    cv->sy = (cv->sy != 0.0 ? cv->sy : 1.0) * a[1];
  } else if (capy_cv_eq_ci(m, mlen, "rotate") && n >= 1u) {
    cv->rot += a[0];
  }
}

void capy_js_canvas2d_draw_pixels(struct capy_js_canvas *cv,
                                  const uint32_t *src, uint32_t sw, uint32_t sh,
                                  int32_t dx, int32_t dy, int32_t dw,
                                  int32_t dh) {
  int32_t y, x;
  if (!cv || !src || sw == 0u || sh == 0u || dw <= 0 || dh <= 0) return;
  for (y = 0; y < dh; ++y) {
    int32_t oy = dy + (int32_t)capy_js_round(cv->ty) + y;
    uint32_t sy;
    if (oy < 0 || (uint32_t)oy >= cv->height) continue;
    sy = (uint32_t)(((uint64_t)y * sh) / (uint64_t)dh);
    for (x = 0; x < dw; ++x) {
      int32_t ox = dx + (int32_t)capy_js_round(cv->tx) + x;
      uint32_t sx;
      if (ox < 0 || (uint32_t)ox >= cv->width) continue;
      sx = (uint32_t)(((uint64_t)x * sw) / (uint64_t)dw);
      capy_cv_blend_px(cv, ox, oy, src[(size_t)sy * sw + sx]);
    }
  }
  cv->dirty = 1;
}
