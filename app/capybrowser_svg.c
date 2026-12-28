/*
 * Portable C11 anti-aliased inline <svg> rasterizer.
 */
#include "capybrowser_svg.h"
#include "css_style.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define SVG_MAX_PTS 256u
#define SVG_MAX_DEPTH 16u

struct svg_pt {
  float x, y;
};

struct svg_ctx {
  struct capy_platform *plat;
  const struct capy_dom_doc *dom;
  uint32_t *out;
  uint32_t ow, oh;
  int32_t dx, dy, dw, dh;
  int32_t cx0, cy0, cx1, cy1;
  float vb_x, vb_y, vb_w, vb_h;
  float sx, sy;
  float tx, ty;
  float opacity;
  uint32_t cur_fill;
  int has_fill;
  uint32_t cur_stroke;
  int has_stroke;
  float stroke_w;
};

static int svg_eq_ci(const char *a, const char *b) {
  size_t i = 0u;
  if (!a || !b) return 0;
  while (a[i] && b[i]) {
    if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
    i++;
  }
  return a[i] == b[i];
}

static void svg_blend_px(uint32_t *out, uint32_t ow, uint32_t oh,
                         const struct svg_ctx *sc, int32_t px, int32_t py,
                         uint32_t argb, float cov) {
  uint32_t a, inv, d, r, g, b;
  if (cov <= 0.0f) return;
  if (px < sc->cx0 || px >= sc->cx1 || py < sc->cy0 || py >= sc->cy1 ||
      px < 0 || py < 0 || px >= (int32_t)ow || py >= (int32_t)oh)
    return;
  if (cov > 1.0f) cov = 1.0f;
  a = (uint32_t)(((float)((argb >> 24) & 0xFFu)) * cov * sc->opacity + 0.5f);
  if (a == 0u) return;
  if (a >= 255u) {
    out[(size_t)py * ow + (uint32_t)px] = 0xFF000000u | (argb & 0x00FFFFFFu);
    return;
  }
  d = out[(size_t)py * ow + (uint32_t)px];
  inv = 255u - a;
  r = ((((argb >> 16) & 0xFFu) * a) + (((d >> 16) & 0xFFu) * inv) + 127u) / 255u;
  g = ((((argb >> 8) & 0xFFu) * a) + (((d >> 8) & 0xFFu) * inv) + 127u) / 255u;
  b = (((argb & 0xFFu) * a) + ((d & 0xFFu) * inv) + 127u) / 255u;
  out[(size_t)py * ow + (uint32_t)px] = 0xFF000000u | (r << 16) | (g << 8) | b;
}

static int svg_get_attr(const struct capy_dom_doc *dom,
                        const struct capy_dom_node *nd,
                        const char *name, const char **out_s, size_t *out_len) {
  size_t off = 0u, len = 0u;
  if (!capy_dom_find_attr(dom, nd, name, &off, &len)) return 0;
  *out_s = capy_dom_string(dom, off);
  *out_len = len;
  return 1;
}

static float svg_parse_f(const char *s, size_t len, float def_val) {
  char buf[64];
  char *end = NULL;
  size_t n = len < 63u ? len : 63u;
  float v;
  if (!s || len == 0u) return def_val;
  memcpy(buf, s, n);
  buf[n] = '\0';
  v = strtof(buf, &end);
  return (end != buf) ? v : def_val;
}

static int svg_parse_color_val(const char *s, size_t len, uint32_t *out) {
  while (len > 0u && isspace((unsigned char)*s)) { s++; len--; }
  while (len > 0u && isspace((unsigned char)s[len - 1u])) len--;
  if (len == 0u) return 0;
  if (len == 4u && tolower((unsigned char)s[0]) == 'n' &&
      tolower((unsigned char)s[1]) == 'o' &&
      tolower((unsigned char)s[2]) == 'n' &&
      tolower((unsigned char)s[3]) == 'e')
    return 0;
  if (len >= 4u && s[0] == 'u' && s[1] == 'r' && s[2] == 'l') {
    *out = 0xFF3B82F6u;
    return 1;
  }
  return capy_style_parse_color(s, len, out);
}

static float svg_tx(const struct svg_ctx *sc, float x) {
  return (float)sc->dx + (x + sc->tx - sc->vb_x) * sc->sx;
}

static float svg_ty(const struct svg_ctx *sc, float y) {
  return (float)sc->dy + (y + sc->ty - sc->vb_y) * sc->sy;
}

static void svg_draw_line_aa(const struct svg_ctx *sc,
                             float x0, float y0, float x1, float y1,
                             float width, uint32_t argb) {
  float min_x, max_x, min_y, max_y, dx, dy, len2, hw;
  int32_t ix0, ix1, iy0, iy1, py, px;
  hw = (width < 1.0f ? 1.0f : width) * 0.5f;
  min_x = (x0 < x1 ? x0 : x1) - hw - 1.0f;
  max_x = (x0 > x1 ? x0 : x1) + hw + 1.0f;
  min_y = (y0 < y1 ? y0 : y1) - hw - 1.0f;
  max_y = (y0 > y1 ? y0 : y1) + hw + 1.0f;
  ix0 = (int32_t)floorf(min_x);
  ix1 = (int32_t)ceilf(max_x);
  iy0 = (int32_t)floorf(min_y);
  iy1 = (int32_t)ceilf(max_y);
  if (ix0 < sc->cx0) ix0 = sc->cx0;
  if (ix1 > sc->cx1) ix1 = sc->cx1;
  if (iy0 < sc->cy0) iy0 = sc->cy0;
  if (iy1 > sc->cy1) iy1 = sc->cy1;
  dx = x1 - x0;
  dy = y1 - y0;
  len2 = dx * dx + dy * dy;
  for (py = iy0; py < iy1; ++py) {
    float cy = (float)py + 0.5f;
    for (px = ix0; px < ix1; ++px) {
      float cx = (float)px + 0.5f, t = 0.0f, qx, qy, d, cov;
      if (len2 > 1e-6f) {
        t = ((cx - x0) * dx + (cy - y0) * dy) / len2;
        if (t < 0.0f) t = 0.0f;
        else if (t > 1.0f) t = 1.0f;
      }
      qx = x0 + t * dx - cx;
      qy = y0 + t * dy - cy;
      d = sqrtf(qx * qx + qy * qy);
      cov = hw + 0.5f - d;
      if (cov > 0.0f) svg_blend_px(sc->out, sc->ow, sc->oh, sc, px, py, argb, cov);
    }
  }
}

static void svg_fill_poly(const struct svg_ctx *sc, const struct svg_pt *pts,
                          size_t n, uint32_t argb) {
  float min_y, max_y;
  int32_t iy0, iy1, py;
  size_t i;
  if (n < 3u) return;
  min_y = max_y = pts[0].y;
  for (i = 1u; i < n; ++i) {
    if (pts[i].y < min_y) min_y = pts[i].y;
    if (pts[i].y > max_y) max_y = pts[i].y;
  }
  iy0 = (int32_t)floorf(min_y);
  iy1 = (int32_t)ceilf(max_y) + 1;
  if (iy0 < sc->cy0) iy0 = sc->cy0;
  if (iy1 > sc->cy1) iy1 = sc->cy1;
  for (py = iy0; py < iy1; ++py) {
    float xs[SVG_MAX_PTS];
    size_t nx = 0u;
    float sy = (float)py + 0.5f;
    for (i = 0u; i < n && nx < SVG_MAX_PTS; ++i) {
      struct svg_pt a = pts[i], b = pts[(i + 1u) % n];
      if ((a.y <= sy && b.y > sy) || (b.y <= sy && a.y > sy)) {
        float t = (sy - a.y) / (b.y - a.y);
        xs[nx++] = a.x + t * (b.x - a.x);
      }
    }
    /* Insertion sort intersections */
    for (i = 1u; i < nx; ++i) {
      float v = xs[i];
      size_t j = i;
      while (j > 0u && xs[j - 1u] > v) { xs[j] = xs[j - 1u]; j--; }
      xs[j] = v;
    }
    for (i = 0u; i + 1u < nx; i += 2u) {
      int32_t x0 = (int32_t)floorf(xs[i]);
      int32_t x1 = (int32_t)ceilf(xs[i + 1u]);
      int32_t px;
      if (x0 < sc->cx0) x0 = sc->cx0;
      if (x1 > sc->cx1) x1 = sc->cx1;
      for (px = x0; px < x1; ++px) {
        float c = 1.0f;
        float cx = (float)px + 0.5f;
        if (cx < xs[i] + 0.5f) c = cx - xs[i] + 0.5f;
        else if (cx > xs[i + 1u] - 0.5f) c = xs[i + 1u] - cx + 0.5f;
        if (c > 0.0f) svg_blend_px(sc->out, sc->ow, sc->oh, sc, px, py, argb, c);
      }
    }
  }
}

static void svg_fill_stroke_rect(const struct svg_ctx *sc,
                                 float rx, float ry, float rw, float rh,
                                 float rad, int fill_on, uint32_t fill_c,
                                 int stroke_on, uint32_t stroke_c, float sw) {
  float x0 = svg_tx(sc, rx), y0 = svg_ty(sc, ry);
  float w = rw * sc->sx, h = rh * sc->sy;
  float r = rad * (sc->sx < sc->sy ? sc->sx : sc->sy);
  float hw = (stroke_on && sw > 0.0f) ? sw * 0.5f : 0.0f;
  int32_t ix0, ix1, iy0, iy1, py, px;
  if (w <= 0.0f || h <= 0.0f) return;
  if (r > w * 0.5f) r = w * 0.5f;
  if (r > h * 0.5f) r = h * 0.5f;
  ix0 = (int32_t)floorf(x0 - hw - 1.0f);
  ix1 = (int32_t)ceilf(x0 + w + hw + 1.0f);
  iy0 = (int32_t)floorf(y0 - hw - 1.0f);
  iy1 = (int32_t)ceilf(y0 + h + hw + 1.0f);
  if (ix0 < sc->cx0) ix0 = sc->cx0;
  if (ix1 > sc->cx1) ix1 = sc->cx1;
  if (iy0 < sc->cy0) iy0 = sc->cy0;
  if (iy1 > sc->cy1) iy1 = sc->cy1;
  for (py = iy0; py < iy1; ++py) {
    float cy = (float)py + 0.5f - (y0 + h * 0.5f);
    for (px = ix0; px < ix1; ++px) {
      float cx = (float)px + 0.5f - (x0 + w * 0.5f);
      float qx = fabsf(cx) - (w * 0.5f - r);
      float qy = fabsf(cy) - (h * 0.5f - r);
      float ox = qx > 0.0f ? qx : 0.0f;
      float oy = qy > 0.0f ? qy : 0.0f;
      float inside = (qx > qy ? qx : qy);
      float sd = sqrtf(ox * ox + oy * oy) + (inside < 0.0f ? inside : 0.0f) - r;
      if (fill_on) {
        float cov = 0.5f - sd;
        if (cov > 0.0f) svg_blend_px(sc->out, sc->ow, sc->oh, sc, px, py, fill_c, cov);
      }
      if (stroke_on && hw > 0.0f) {
        float cov = hw + 0.5f - fabsf(sd);
        if (cov > 0.0f) svg_blend_px(sc->out, sc->ow, sc->oh, sc, px, py, stroke_c, cov);
      }
    }
  }
}

static void svg_fill_stroke_ellipse(const struct svg_ctx *sc,
                                    float ecx, float ecy, float erx, float ery,
                                    int fill_on, uint32_t fill_c,
                                    int stroke_on, uint32_t stroke_c, float sw) {
  float cx = svg_tx(sc, ecx), cy = svg_ty(sc, ecy);
  float rx = fabsf(erx * sc->sx), ry = fabsf(ery * sc->sy);
  float hw = (stroke_on && sw > 0.0f) ? sw * 0.5f : 0.0f;
  int32_t ix0, ix1, iy0, iy1, py, px;
  float avg_r;
  if (rx <= 0.1f || ry <= 0.1f) return;
  avg_r = (rx + ry) * 0.5f;
  ix0 = (int32_t)floorf(cx - rx - hw - 1.0f);
  ix1 = (int32_t)ceilf(cx + rx + hw + 1.0f);
  iy0 = (int32_t)floorf(cy - ry - hw - 1.0f);
  iy1 = (int32_t)ceilf(cy + ry + hw + 1.0f);
  if (ix0 < sc->cx0) ix0 = sc->cx0;
  if (ix1 > sc->cx1) ix1 = sc->cx1;
  if (iy0 < sc->cy0) iy0 = sc->cy0;
  if (iy1 > sc->cy1) iy1 = sc->cy1;
  for (py = iy0; py < iy1; ++py) {
    float dy = ((float)py + 0.5f - cy) / ry;
    for (px = ix0; px < ix1; ++px) {
      float dx = ((float)px + 0.5f - cx) / rx;
      float sd = (sqrtf(dx * dx + dy * dy) - 1.0f) * avg_r;
      if (fill_on) {
        float cov = 0.5f - sd;
        if (cov > 0.0f) svg_blend_px(sc->out, sc->ow, sc->oh, sc, px, py, fill_c, cov);
      }
      if (stroke_on && hw > 0.0f) {
        float cov = hw + 0.5f - fabsf(sd);
        if (cov > 0.0f) svg_blend_px(sc->out, sc->ow, sc->oh, sc, px, py, stroke_c, cov);
      }
    }
  }
}

static int svg_next_num(const char **p, const char *end, float *out) {
  const char *s = *p;
  char *e = NULL;
  while (s < end && (isspace((unsigned char)*s) || *s == ',')) s++;
  if (s >= end) return 0;
  if (!isdigit((unsigned char)*s) && *s != '-' && *s != '+' && *s != '.')
    return 0;
  *out = strtof(s, &e);
  if (e == s) return 0;
  *p = e;
  return 1;
}

static void svg_flush_subpath(const struct svg_ctx *sc,
                              const struct svg_pt *pts, size_t n, int closed,
                              int fill_on, uint32_t fill_c,
                              int stroke_on, uint32_t stroke_c, float sw) {
  size_t i;
  if (n == 0u) return;
  if (fill_on && n >= 3u) svg_fill_poly(sc, pts, n, fill_c);
  if (stroke_on && n >= 2u) {
    for (i = 0u; i + 1u < n; ++i)
      svg_draw_line_aa(sc, pts[i].x, pts[i].y, pts[i + 1u].x, pts[i + 1u].y,
                       sw, stroke_c);
    if (closed && n >= 3u)
      svg_draw_line_aa(sc, pts[n - 1u].x, pts[n - 1u].y, pts[0].x, pts[0].y,
                       sw, stroke_c);
  }
}

static void svg_draw_path(const struct svg_ctx *sc, const char *d, size_t dlen,
                          int fill_on, uint32_t fill_c,
                          int stroke_on, uint32_t stroke_c, float sw) {
  const char *p = d, *end = d + dlen;
  char cmd = 0;
  float cx = 0.0f, cy = 0.0f, sx = 0.0f, sy = 0.0f;
  struct svg_pt pts[SVG_MAX_PTS];
  size_t n = 0u;
  int closed = 0;

  while (p < end) {
    while (p < end && (isspace((unsigned char)*p) || *p == ',')) p++;
    if (p >= end) break;
    if (isalpha((unsigned char)*p)) {
      cmd = *p++;
    } else if (!cmd) {
      break;
    }
    if (cmd == 'Z' || cmd == 'z') {
      svg_flush_subpath(sc, pts, n, 1, fill_on, fill_c, stroke_on, stroke_c, sw);
      cx = sx; cy = sy; n = 0u; closed = 0;
      cmd = 0;
      continue;
    }
    if (cmd == 'M' || cmd == 'm') {
      float x, y;
      if (!svg_next_num(&p, end, &x) || !svg_next_num(&p, end, &y)) break;
      if (n > 0u) svg_flush_subpath(sc, pts, n, closed, fill_on, fill_c, stroke_on, stroke_c, sw);
      n = 0u; closed = 0;
      cx = (cmd == 'm') ? (cx + x) : x;
      cy = (cmd == 'm') ? (cy + y) : y;
      sx = cx; sy = cy;
      pts[n].x = svg_tx(sc, cx);
      pts[n].y = svg_ty(sc, cy);
      n++;
      cmd = (cmd == 'm') ? 'l' : 'L';
    } else if (cmd == 'L' || cmd == 'l') {
      float x, y;
      if (!svg_next_num(&p, end, &x) || !svg_next_num(&p, end, &y)) break;
      cx = (cmd == 'l') ? (cx + x) : x;
      cy = (cmd == 'l') ? (cy + y) : y;
      if (n < SVG_MAX_PTS) { pts[n].x = svg_tx(sc, cx); pts[n].y = svg_ty(sc, cy); n++; }
    } else if (cmd == 'H' || cmd == 'h') {
      float x;
      if (!svg_next_num(&p, end, &x)) break;
      cx = (cmd == 'h') ? (cx + x) : x;
      if (n < SVG_MAX_PTS) { pts[n].x = svg_tx(sc, cx); pts[n].y = svg_ty(sc, cy); n++; }
    } else if (cmd == 'V' || cmd == 'v') {
      float y;
      if (!svg_next_num(&p, end, &y)) break;
      cy = (cmd == 'v') ? (cy + y) : y;
      if (n < SVG_MAX_PTS) { pts[n].x = svg_tx(sc, cx); pts[n].y = svg_ty(sc, cy); n++; }
    } else if (cmd == 'Q' || cmd == 'q') {
      float x1, y1, x, y, t;
      int k;
      if (!svg_next_num(&p, end, &x1) || !svg_next_num(&p, end, &y1) ||
          !svg_next_num(&p, end, &x) || !svg_next_num(&p, end, &y)) break;
      if (cmd == 'q') { x1 += cx; y1 += cy; x += cx; y += cy; }
      for (k = 1; k <= 8 && n < SVG_MAX_PTS; ++k) {
        t = (float)k / 8.0f;
        float it = 1.0f - t;
        float px = it * it * cx + 2.0f * it * t * x1 + t * t * x;
        float py = it * it * cy + 2.0f * it * t * y1 + t * t * y;
        pts[n].x = svg_tx(sc, px); pts[n].y = svg_ty(sc, py); n++;
      }
      cx = x; cy = y;
    } else if (cmd == 'C' || cmd == 'c') {
      float x1, y1, x2, y2, x, y, t;
      int k;
      if (!svg_next_num(&p, end, &x1) || !svg_next_num(&p, end, &y1) ||
          !svg_next_num(&p, end, &x2) || !svg_next_num(&p, end, &y2) ||
          !svg_next_num(&p, end, &x) || !svg_next_num(&p, end, &y)) break;
      if (cmd == 'c') { x1 += cx; y1 += cy; x2 += cx; y2 += cy; x += cx; y += cy; }
      for (k = 1; k <= 10 && n < SVG_MAX_PTS; ++k) {
        t = (float)k / 10.0f;
        float it = 1.0f - t;
        float px = it*it*it*cx + 3*it*it*t*x1 + 3*it*t*t*x2 + t*t*t*x;
        float py = it*it*it*cy + 3*it*it*t*y1 + 3*it*t*t*y2 + t*t*t*y;
        pts[n].x = svg_tx(sc, px); pts[n].y = svg_ty(sc, py); n++;
      }
      cx = x; cy = y;
    } else {
      float skip;
      if (!svg_next_num(&p, end, &skip)) p++;
    }
  }
  if (n > 0u)
    svg_flush_subpath(sc, pts, n, closed, fill_on, fill_c, stroke_on, stroke_c, sw);
}

static void svg_apply_common_attrs(struct svg_ctx *sc,
                                   const struct capy_dom_node *nd) {
  const char *s = NULL;
  size_t len = 0u;
  if (svg_get_attr(sc->dom, nd, "fill", &s, &len)) {
    uint32_t c = 0u;
    if (svg_parse_color_val(s, len, &c)) { sc->cur_fill = c; sc->has_fill = 1; }
    else sc->has_fill = 0;
  }
  if (svg_get_attr(sc->dom, nd, "stroke", &s, &len)) {
    uint32_t c = 0u;
    if (svg_parse_color_val(s, len, &c)) { sc->cur_stroke = c; sc->has_stroke = 1; }
    else sc->has_stroke = 0;
  }
  if (svg_get_attr(sc->dom, nd, "stroke-width", &s, &len)) {
    sc->stroke_w = svg_parse_f(s, len, sc->stroke_w);
  }
  if (svg_get_attr(sc->dom, nd, "opacity", &s, &len)) {
    float op = svg_parse_f(s, len, 1.0f);
    if (op < 0.0f) op = 0.0f;
    if (op > 1.0f) op = 1.0f;
    sc->opacity *= op;
  }
  if (svg_get_attr(sc->dom, nd, "transform", &s, &len)) {
    const char *tr = strstr(s, "translate(");
    if (tr && (size_t)(tr - s) < len) {
      const char *p = tr + 10;
      const char *end = s + len;
      float tx = 0.0f, ty = 0.0f;
      if (svg_next_num(&p, end, &tx)) {
        (void)svg_next_num(&p, end, &ty);
        sc->tx += tx;
        sc->ty += ty;
      }
    }
  }
}

static void svg_walk(const struct svg_ctx *parent, size_t idx, uint32_t depth) {
  const struct capy_dom_node *nd;
  struct svg_ctx sc = *parent;
  const char *s = NULL;
  size_t len = 0u, ch;
  float scale_avg;
  if (depth >= SVG_MAX_DEPTH || idx == CAPY_DOM_NONE ||
      idx >= sc.dom->node_count)
    return;
  nd = &sc.dom->nodes[idx];
  if (nd->type != CAPY_DOM_ELEMENT) return;
  if (svg_eq_ci(nd->name, "defs") || svg_eq_ci(nd->name, "title") ||
      svg_eq_ci(nd->name, "desc"))
    return;
  svg_apply_common_attrs(&sc, nd);
  scale_avg = (sc.sx + sc.sy) * 0.5f;

  if (svg_eq_ci(nd->name, "rect")) {
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f, rx = 0.0f;
    if (svg_get_attr(sc.dom, nd, "x", &s, &len)) x = svg_parse_f(s, len, 0.0f);
    if (svg_get_attr(sc.dom, nd, "y", &s, &len)) y = svg_parse_f(s, len, 0.0f);
    if (svg_get_attr(sc.dom, nd, "width", &s, &len)) w = svg_parse_f(s, len, 0.0f);
    if (svg_get_attr(sc.dom, nd, "height", &s, &len)) h = svg_parse_f(s, len, 0.0f);
    if (svg_get_attr(sc.dom, nd, "rx", &s, &len)) rx = svg_parse_f(s, len, 0.0f);
    svg_fill_stroke_rect(&sc, x, y, w, h, rx, sc.has_fill, sc.cur_fill,
                         sc.has_stroke, sc.cur_stroke, sc.stroke_w * scale_avg);
  } else if (svg_eq_ci(nd->name, "circle")) {
    float cx = 0.0f, cy = 0.0f, r = 0.0f;
    if (svg_get_attr(sc.dom, nd, "cx", &s, &len)) cx = svg_parse_f(s, len, 0.0f);
    if (svg_get_attr(sc.dom, nd, "cy", &s, &len)) cy = svg_parse_f(s, len, 0.0f);
    if (svg_get_attr(sc.dom, nd, "r", &s, &len)) r = svg_parse_f(s, len, 0.0f);
    svg_fill_stroke_ellipse(&sc, cx, cy, r, r, sc.has_fill, sc.cur_fill,
                            sc.has_stroke, sc.cur_stroke, sc.stroke_w * scale_avg);
  } else if (svg_eq_ci(nd->name, "ellipse")) {
    float cx = 0.0f, cy = 0.0f, rx = 0.0f, ry = 0.0f;
    if (svg_get_attr(sc.dom, nd, "cx", &s, &len)) cx = svg_parse_f(s, len, 0.0f);
    if (svg_get_attr(sc.dom, nd, "cy", &s, &len)) cy = svg_parse_f(s, len, 0.0f);
    if (svg_get_attr(sc.dom, nd, "rx", &s, &len)) rx = svg_parse_f(s, len, 0.0f);
    if (svg_get_attr(sc.dom, nd, "ry", &s, &len)) ry = svg_parse_f(s, len, 0.0f);
    svg_fill_stroke_ellipse(&sc, cx, cy, rx, ry, sc.has_fill, sc.cur_fill,
                            sc.has_stroke, sc.cur_stroke, sc.stroke_w * scale_avg);
  } else if (svg_eq_ci(nd->name, "line")) {
    float x1 = 0.0f, y1 = 0.0f, x2 = 0.0f, y2 = 0.0f;
    if (svg_get_attr(sc.dom, nd, "x1", &s, &len)) x1 = svg_parse_f(s, len, 0.0f);
    if (svg_get_attr(sc.dom, nd, "y1", &s, &len)) y1 = svg_parse_f(s, len, 0.0f);
    if (svg_get_attr(sc.dom, nd, "x2", &s, &len)) x2 = svg_parse_f(s, len, 0.0f);
    if (svg_get_attr(sc.dom, nd, "y2", &s, &len)) y2 = svg_parse_f(s, len, 0.0f);
    if (sc.has_stroke)
      svg_draw_line_aa(&sc, svg_tx(&sc, x1), svg_ty(&sc, y1),
                       svg_tx(&sc, x2), svg_ty(&sc, y2),
                       sc.stroke_w * scale_avg, sc.cur_stroke);
  } else if (svg_eq_ci(nd->name, "polygon") || svg_eq_ci(nd->name, "polyline")) {
    if (svg_get_attr(sc.dom, nd, "points", &s, &len)) {
      struct svg_pt pts[SVG_MAX_PTS];
      size_t n = 0u;
      const char *p = s, *end = s + len;
      float px, py;
      while (n < SVG_MAX_PTS && svg_next_num(&p, end, &px) &&
             svg_next_num(&p, end, &py)) {
        pts[n].x = svg_tx(&sc, px);
        pts[n].y = svg_ty(&sc, py);
        n++;
      }
      svg_flush_subpath(&sc, pts, n, svg_eq_ci(nd->name, "polygon"),
                        sc.has_fill && svg_eq_ci(nd->name, "polygon"),
                        sc.cur_fill, sc.has_stroke, sc.cur_stroke,
                        sc.stroke_w * scale_avg);
    }
  } else if (svg_eq_ci(nd->name, "path")) {
    if (svg_get_attr(sc.dom, nd, "d", &s, &len)) {
      svg_draw_path(&sc, s, len, sc.has_fill, sc.cur_fill,
                    sc.has_stroke, sc.cur_stroke, sc.stroke_w * scale_avg);
    }
  } else if (svg_eq_ci(nd->name, "text") && sc.plat) {
    char tbuf[256];
    size_t tlen = capy_dom_get_text(sc.dom, idx, tbuf, sizeof(tbuf));
    if (tlen > 0u && sc.has_fill) {
      float x = 0.0f, y = 0.0f, fs = 12.0f;
      struct capy_font_draw_opts opts;
      if (svg_get_attr(sc.dom, nd, "x", &s, &len)) x = svg_parse_f(s, len, 0.0f);
      if (svg_get_attr(sc.dom, nd, "y", &s, &len)) y = svg_parse_f(s, len, 0.0f);
      if (svg_get_attr(sc.dom, nd, "font-size", &s, &len)) fs = svg_parse_f(s, len, 12.0f);
      memset(&opts, 0, sizeof(opts));
      opts.clip_x0 = sc.cx0; opts.clip_y0 = sc.cy0;
      opts.clip_x1 = sc.cx1; opts.clip_y1 = sc.cy1;
      opts.size_px = (uint32_t)(fs * scale_avg + 0.5f);
      if (opts.size_px < 6u) opts.size_px = 6u;
      opts.argb = sc.cur_fill;
      opts.opacity = (uint8_t)(sc.opacity * 255.0f + 0.5f);
      capy_plat_font_draw_utf8(sc.plat, sc.out, sc.ow, sc.oh,
                               (int32_t)svg_tx(&sc, x),
                               (int32_t)(svg_ty(&sc, y) - fs * scale_avg * 0.8f),
                               tbuf, tlen, &opts);
    }
    return;
  }

  for (ch = nd->first_child; ch != CAPY_DOM_NONE; ch = sc.dom->nodes[ch].next_sibling) {
    svg_walk(&sc, ch, depth + 1u);
  }
}

int capy_svg_draw_node(struct capy_platform *plat,
                       const struct capy_dom_doc *dom, size_t svg_node,
                       uint32_t *out, uint32_t ow, uint32_t oh,
                       int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                       int32_t cx0, int32_t cy0, int32_t cx1, int32_t cy1) {
  struct svg_ctx sc;
  const struct capy_dom_node *nd;
  const char *s = NULL;
  size_t len = 0u, ch;
  if (!dom || !out || svg_node == CAPY_DOM_NONE ||
      svg_node >= dom->node_count || dw <= 0 || dh <= 0)
    return -1;
  nd = &dom->nodes[svg_node];
  memset(&sc, 0, sizeof(sc));
  sc.plat = plat;
  sc.dom = dom;
  sc.out = out;
  sc.ow = ow;
  sc.oh = oh;
  sc.dx = dx; sc.dy = dy; sc.dw = dw; sc.dh = dh;
  sc.cx0 = cx0 < 0 ? 0 : cx0;
  sc.cy0 = cy0 < 0 ? 0 : cy0;
  sc.cx1 = cx1 > (int32_t)ow ? (int32_t)ow : cx1;
  sc.cy1 = cy1 > (int32_t)oh ? (int32_t)oh : cy1;
  sc.vb_x = 0.0f; sc.vb_y = 0.0f;
  sc.vb_w = (float)dw; sc.vb_h = (float)dh;
  if (svg_get_attr(dom, nd, "viewbox", &s, &len)) {
    const char *p = s, *end = s + len;
    float vx, vy, vw, vh;
    if (svg_next_num(&p, end, &vx) && svg_next_num(&p, end, &vy) &&
        svg_next_num(&p, end, &vw) && svg_next_num(&p, end, &vh) &&
        vw > 0.0f && vh > 0.0f) {
      sc.vb_x = vx; sc.vb_y = vy; sc.vb_w = vw; sc.vb_h = vh;
    }
  } else {
    float aw = 0.0f, ah = 0.0f;
    if (svg_get_attr(dom, nd, "width", &s, &len)) aw = svg_parse_f(s, len, 0.0f);
    if (svg_get_attr(dom, nd, "height", &s, &len)) ah = svg_parse_f(s, len, 0.0f);
    if (aw > 0.0f && ah > 0.0f) { sc.vb_w = aw; sc.vb_h = ah; }
  }
  sc.sx = (float)dw / sc.vb_w;
  sc.sy = (float)dh / sc.vb_h;
  sc.opacity = 1.0f;
  sc.cur_fill = 0xFF000000u;
  sc.has_fill = 1;
  sc.cur_stroke = 0u;
  sc.has_stroke = 0;
  sc.stroke_w = 1.0f;
  svg_apply_common_attrs(&sc, nd);
  for (ch = nd->first_child; ch != CAPY_DOM_NONE; ch = dom->nodes[ch].next_sibling) {
    svg_walk(&sc, ch, 1u);
  }
  return 0;
}
