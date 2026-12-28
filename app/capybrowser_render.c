/*
 * Portable CSS3 pixel display-list rasterizer + CapyCodecs image decode bridge.
 */
#include "capybrowser_render.h"
#include "capybrowser_svg.h"
#include "capy_image.h"
#include "display_list.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct gfx_clip {
  int32_t x0, y0, x1, y1;
};

static void *cc_alloc(size_t sz, void *ud) { (void)ud; return malloc(sz); }
static void cc_free(void *p, void *ud) { (void)ud; free(p); }
static int cc_inflate(uint8_t *dst, size_t *dst_len, const uint8_t *src,
                      size_t src_len, void *ud) {
  (void)ud;
  return capy_plat_inflate(dst, dst_len, src, src_len);
}

int capy_render_decode_image(const uint8_t *bytes, size_t len,
                             uint32_t **out_px, uint32_t *out_w, uint32_t *out_h) {
  struct capy_image_allocator al = {cc_alloc, cc_free, NULL};
  struct capy_image_inflater inf = {cc_inflate, NULL};
  struct capy_image_limits lim;
  struct capy_image_rgba32 img;
  if (!bytes || len == 0u || !out_px || !out_w || !out_h) return -1;
  *out_px = NULL; *out_w = 0u; *out_h = 0u;
  capy_image_default_limits(&lim);
  memset(&img, 0, sizeof(img));
  if (capy_image_decode_memory(bytes, len, &al, &inf, &lim, &img) != CAPY_IMAGE_OK)
    return -1;
  if (!img.pixels || img.width == 0u || img.height == 0u) {
    capy_image_rgba32_free(&img);
    return -1;
  }
  *out_px = img.pixels;
  *out_w = img.width;
  *out_h = img.height;
  return 0;
}

static uint32_t lerp_argb(uint32_t c0, uint32_t c1, uint32_t t256) {
  uint32_t inv = 256u - t256;
  uint32_t a = ((((c0 >> 24) & 0xFFu) * inv + ((c1 >> 24) & 0xFFu) * t256) >> 8) & 0xFFu;
  uint32_t r = ((((c0 >> 16) & 0xFFu) * inv + ((c1 >> 16) & 0xFFu) * t256) >> 8) & 0xFFu;
  uint32_t g = ((((c0 >> 8) & 0xFFu) * inv + ((c1 >> 8) & 0xFFu) * t256) >> 8) & 0xFFu;
  uint32_t b = (((c0 & 0xFFu) * inv + (c1 & 0xFFu) * t256) >> 8) & 0xFFu;
  return (a << 24) | (r << 16) | (g << 8) | b;
}

static uint32_t eval_grad(uint32_t c0, uint32_t c1, uint32_t c2, int stops,
                          int32_t angle_deg, int32_t x, int32_t y,
                          int32_t w, int32_t h) {
  int32_t a = angle_deg % 360;
  uint32_t t;
  if (a < 0) a += 360;
  if (w <= 0) w = 1;
  if (h <= 0) h = 1;
  if (a >= 70 && a <= 110) t = (uint32_t)(((int64_t)x * 256) / w);
  else if (a >= 115 && a <= 155)
    t = (uint32_t)((((int64_t)x * 128) / w) + (((int64_t)y * 128) / h));
  else if (a >= 250 && a <= 290) t = (uint32_t)(((int64_t)(w - x) * 256) / w);
  else t = (uint32_t)(((int64_t)y * 256) / h);
  if (t > 256u) t = 256u;
  if (stops >= 3) {
    if (t < 128u) return lerp_argb(c0, c1, t * 2u);
    return lerp_argb(c1, c2, (t - 128u) * 2u);
  }
  return lerp_argb(c0, c1, t);
}

static void blend_px(uint32_t *line, int32_t px, uint32_t argb, uint32_t a) {
  if (a == 0u) return;
  if (a >= 255u) {
    line[px] = 0xFF000000u | (argb & 0x00FFFFFFu);
    return;
  }
  {
    uint32_t d = line[px], inv = 256u - a;
    uint32_t rb = (((d & 0x00FF00FFu) * inv + (argb & 0x00FF00FFu) * a) >> 8) & 0x00FF00FFu;
    uint32_t g = ((((d >> 8) & 0xFFu) * inv + ((argb >> 8) & 0xFFu) * a) >> 8) & 0xFFu;
    line[px] = 0xFF000000u | rb | (g << 8);
  }
}

static int32_t rrect_cov(int32_t lx, int32_t ly, int32_t w, int32_t h, int32_t r) {
  float cx, cy, qx, qy, ox, oy, inside, sd, cov;
  if (r <= 0) return 255;
  if (r > w / 2) r = w / 2;
  if (r > h / 2) r = h / 2;
  cx = (float)lx + 0.5f - (float)w * 0.5f;
  cy = (float)ly + 0.5f - (float)h * 0.5f;
  qx = fabsf(cx) - ((float)w * 0.5f - (float)r);
  qy = fabsf(cy) - ((float)h * 0.5f - (float)r);
  ox = qx > 0.0f ? qx : 0.0f;
  oy = qy > 0.0f ? qy : 0.0f;
  inside = qx > qy ? qx : qy;
  sd = sqrtf(ox * ox + oy * oy) + (inside < 0.0f ? inside : 0.0f) - (float)r;
  cov = 0.5f - sd;
  if (cov <= 0.0f) return 0;
  if (cov >= 1.0f) return 255;
  return (int32_t)(cov * 255.0f + 0.5f);
}

void capy_gfx_fill_rrect(uint32_t *out, uint32_t ow, uint32_t oh,
                         int32_t cx0, int32_t cy0, int32_t cx1, int32_t cy1,
                         int32_t x, int32_t y, int32_t w, int32_t h,
                         int32_t r, uint32_t argb, uint8_t opacity) {
  int32_t y0, y1, x0, x1, py, px;
  uint32_t base_a = (((argb >> 24) & 0xFFu) * opacity + 127u) / 255u;
  if (w <= 0 || h <= 0 || base_a == 0u) return;
  if (cx0 < 0) cx0 = 0;
  if (cy0 < 0) cy0 = 0;
  if (cx1 > (int32_t)ow) cx1 = (int32_t)ow;
  if (cy1 > (int32_t)oh) cy1 = (int32_t)oh;
  y0 = y < cy0 ? cy0 : y;
  y1 = y + h; if (y1 > cy1) y1 = cy1;
  x0 = x < cx0 ? cx0 : x;
  x1 = x + w; if (x1 > cx1) x1 = cx1;
  if (x1 <= x0 || y1 <= y0) return;
  if (r > w / 2) r = w / 2;
  if (r > h / 2) r = h / 2;
  if (r < 0) r = 0;
  for (py = y0; py < y1; ++py) {
    uint32_t *line = out + (size_t)py * ow;
    int32_t ly = py - y;
    int near_y = (r > 0 && (ly <= r || ly >= h - r - 1));
    if (!near_y && base_a >= 255u) {
      uint32_t solid = 0xFF000000u | (argb & 0x00FFFFFFu);
      for (px = x0; px < x1; ++px) line[px] = solid;
      continue;
    }
    for (px = x0; px < x1; ++px) {
      int32_t lx = px - x;
      uint32_t cov = near_y ? (uint32_t)rrect_cov(lx, ly, w, h, r) : 255u;
      if (cov == 0u) continue;
      blend_px(line, px, argb, (base_a * cov + 127u) / 255u);
    }
  }
}

void capy_gfx_stroke_rrect(uint32_t *out, uint32_t ow, uint32_t oh,
                           int32_t cx0, int32_t cy0, int32_t cx1, int32_t cy1,
                           int32_t x, int32_t y, int32_t w, int32_t h,
                           int32_t r, int32_t bw, uint32_t argb, uint8_t opacity) {
  int32_t y0, y1, x0, x1, py, px;
  uint32_t base_a = (((argb >> 24) & 0xFFu) * opacity + 127u) / 255u;
  if (bw <= 0 || w <= 0 || h <= 0 || base_a == 0u) return;
  if (cx0 < 0) cx0 = 0;
  if (cy0 < 0) cy0 = 0;
  if (cx1 > (int32_t)ow) cx1 = (int32_t)ow;
  if (cy1 > (int32_t)oh) cy1 = (int32_t)oh;
  y0 = y < cy0 ? cy0 : y;
  y1 = y + h; if (y1 > cy1) y1 = cy1;
  x0 = x < cx0 ? cx0 : x;
  x1 = x + w; if (x1 > cx1) x1 = cx1;
  if (x1 <= x0 || y1 <= y0) return;
  for (py = y0; py < y1; ++py) {
    uint32_t *line = out + (size_t)py * ow;
    int32_t ly = py - y;
    for (px = x0; px < x1; ++px) {
      int32_t lx = px - x;
      int32_t on_edge = (lx < bw || lx >= w - bw || ly < bw || ly >= h - bw);
      int32_t outer = (r > 0) ? rrect_cov(lx, ly, w, h, r) : 255;
      int32_t inner = 255;
      uint32_t cov;
      if (outer == 0) continue;
      if (!on_edge && r > 0) {
        int32_t ir = r - bw;
        if (ir > 0 && lx >= bw && lx < w - bw && ly >= bw && ly < h - bw) {
          inner = rrect_cov(lx - bw, ly - bw, w - 2 * bw, h - 2 * bw, ir);
          if (inner >= 255) continue;
        } else {
          continue;
        }
      }
      cov = on_edge ? (uint32_t)outer : (uint32_t)(outer > inner ? outer - inner : 0);
      blend_px(line, px, argb, (base_a * cov + 127u) / 255u);
    }
  }
}

void capy_gfx_draw_shadow(uint32_t *out, uint32_t ow, uint32_t oh,
                          int32_t cx0, int32_t cy0, int32_t cx1, int32_t cy1,
                          int32_t x, int32_t y, int32_t w, int32_t h,
                          int32_t r, int32_t sx, int32_t sy, int32_t blur,
                          uint32_t color) {
  int32_t steps = 5, i;
  uint32_t base_a = (color >> 24) & 0xFFu;
  if (base_a == 0u) return;
  if (blur < 2) blur = 2;
  if (blur > 24) blur = 24;
  for (i = steps; i >= 1; --i) {
    int32_t exp = (blur * i) / (steps * 2);
    uint32_t sa = (base_a * (uint32_t)(steps + 1 - i)) / (uint32_t)(steps * 3);
    capy_gfx_fill_rrect(out, ow, oh, cx0, cy0, cx1, cy1,
                        x + sx - exp, y + sy - exp, w + exp * 2, h + exp * 2,
                        r + exp, (sa << 24) | (color & 0x00FFFFFFu), 255u);
  }
}

void capy_gfx_draw_line(uint32_t *out, uint32_t ow, uint32_t oh,
                        float x0, float y0, float x1, float y1,
                        float width, uint32_t argb) {
  float hw = (width < 0.7f ? 0.7f : width) * 0.5f;
  int32_t ix0 = (int32_t)floorf((x0 < x1 ? x0 : x1) - hw - 1.0f);
  int32_t ix1 = (int32_t)ceilf((x0 > x1 ? x0 : x1) + hw + 1.0f);
  int32_t iy0 = (int32_t)floorf((y0 < y1 ? y0 : y1) - hw - 1.0f);
  int32_t iy1 = (int32_t)ceilf((y0 > y1 ? y0 : y1) + hw + 1.0f);
  float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
  uint32_t base_a = (argb >> 24) & 0xFFu;
  int32_t py, px;
  if (ix0 < 0) ix0 = 0;
  if (iy0 < 0) iy0 = 0;
  if (ix1 > (int32_t)ow) ix1 = (int32_t)ow;
  if (iy1 > (int32_t)oh) iy1 = (int32_t)oh;
  for (py = iy0; py < iy1; ++py) {
    uint32_t *line = out + (size_t)py * ow;
    float cy = (float)py + 0.5f;
    for (px = ix0; px < ix1; ++px) {
      float cx = (float)px + 0.5f, t = 0.0f, qx, qy, cov;
      if (len2 > 1e-6f) {
        t = ((cx - x0) * dx + (cy - y0) * dy) / len2;
        if (t < 0.0f) t = 0.0f; else if (t > 1.0f) t = 1.0f;
      }
      qx = x0 + t * dx - cx;
      qy = y0 + t * dy - cy;
      cov = hw + 0.5f - sqrtf(qx * qx + qy * qy);
      if (cov > 0.0f) {
        if (cov > 1.0f) cov = 1.0f;
        blend_px(line, px, argb, (uint32_t)((float)base_a * cov + 0.5f));
      }
    }
  }
}

void capy_gfx_draw_circle_stroke(uint32_t *out, uint32_t ow, uint32_t oh,
                                 float cx, float cy, float r,
                                 float width, uint32_t argb) {
  float hw = (width < 0.8f ? 0.8f : width) * 0.5f;
  int32_t ix0 = (int32_t)floorf(cx - r - hw - 1.0f);
  int32_t ix1 = (int32_t)ceilf(cx + r + hw + 1.0f);
  int32_t iy0 = (int32_t)floorf(cy - r - hw - 1.0f);
  int32_t iy1 = (int32_t)ceilf(cy + r + hw + 1.0f);
  uint32_t base_a = (argb >> 24) & 0xFFu;
  int32_t py, px;
  if (ix0 < 0) ix0 = 0;
  if (iy0 < 0) iy0 = 0;
  if (ix1 > (int32_t)ow) ix1 = (int32_t)ow;
  if (iy1 > (int32_t)oh) iy1 = (int32_t)oh;
  for (py = iy0; py < iy1; ++py) {
    uint32_t *line = out + (size_t)py * ow;
    float dy = (float)py + 0.5f - cy;
    for (px = ix0; px < ix1; ++px) {
      float dx = (float)px + 0.5f - cx;
      float d = fabsf(sqrtf(dx * dx + dy * dy) - r);
      float cov = hw + 0.5f - d;
      if (cov > 0.0f) {
        if (cov > 1.0f) cov = 1.0f;
        blend_px(line, px, argb, (uint32_t)((float)base_a * cov + 0.5f));
      }
    }
  }
}

static void fill_gradient(uint32_t *out, uint32_t ow, uint32_t oh,
                          const struct gfx_clip *cl, int32_t x, int32_t y,
                          int32_t w, int32_t h, int32_t r,
                          uint32_t c0, uint32_t c1, uint32_t c2,
                          int stops, int32_t angle, uint8_t opacity) {
  int32_t y0, y1, x0, x1, py, px;
  if (w <= 0 || h <= 0 || opacity == 0u) return;
  (void)oh;
  y0 = y < cl->y0 ? cl->y0 : y;
  y1 = y + h; if (y1 > cl->y1) y1 = cl->y1;
  x0 = x < cl->x0 ? cl->x0 : x;
  x1 = x + w; if (x1 > cl->x1) x1 = cl->x1;
  if (x1 <= x0 || y1 <= y0) return;
  for (py = y0; py < y1; ++py) {
    uint32_t *line = out + (size_t)py * ow;
    int32_t ly = py - y;
    for (px = x0; px < x1; ++px) {
      int32_t lx = px - x;
      uint32_t cov = (r > 0) ? (uint32_t)rrect_cov(lx, ly, w, h, r) : 255u;
      uint32_t c, a;
      if (cov == 0u) continue;
      c = eval_grad(c0, c1, c2, stops, angle, lx, ly, w, h);
      a = ((((c >> 24) & 0xFFu) * opacity + 127u) / 255u) * cov / 255u;
      blend_px(line, px, c, a);
    }
  }
}

static void blit_bilinear(uint32_t *out, uint32_t ow, uint32_t oh,
                          const struct gfx_clip *cl, int32_t dx, int32_t dy,
                          int32_t dw, int32_t dh, int32_t r,
                          const uint32_t *src, uint32_t sw, uint32_t sh,
                          uint8_t opacity, uint8_t size_mode) {
  int32_t y, x, sx0_i = 0, sy0_i = 0, sw_i = (int32_t)sw, sh_i = (int32_t)sh;
  if (!src || dw <= 0 || dh <= 0 || sw == 0u || sh == 0u) return;
  if (size_mode == 1u) {
    if ((int64_t)sw * dh > (int64_t)sh * dw) {
      sw_i = (int32_t)(((int64_t)sh * dw) / dh);
      sx0_i = ((int32_t)sw - sw_i) / 2;
    } else {
      sh_i = (int32_t)(((int64_t)sw * dh) / dw);
      sy0_i = ((int32_t)sh - sh_i) / 2;
    }
  } else if (size_mode == 2u) {
    int32_t nw = dw, nh = dh;
    if ((int64_t)sw * dh > (int64_t)sh * dw) nh = (int32_t)(((int64_t)dw * sh) / sw);
    else nw = (int32_t)(((int64_t)dh * sw) / sh);
    dx += (dw - nw) / 2;
    dy += (dh - nh) / 2;
    dw = nw; dh = nh;
  }
  if (sw_i <= 0 || sh_i <= 0 || dw <= 0 || dh <= 0) return;
  for (y = 0; y < dh; ++y) {
    int32_t oy = dy + y;
    uint32_t sy_fp, sy0, sy1, fy, *line;
    if (oy < cl->y0 || oy >= cl->y1 || oy < 0 || oy >= (int32_t)oh) continue;
    line = out + (size_t)oy * ow;
    sy_fp = (uint32_t)(((uint64_t)sy0_i << 8) +
                       ((uint64_t)y * (uint64_t)(sh_i > 1 ? sh_i - 1 : 0) << 8) /
                           (uint64_t)dh);
    sy0 = sy_fp >> 8; if (sy0 >= sh) sy0 = sh - 1u;
    sy1 = (sy0 + 1u < sh) ? sy0 + 1u : sy0;
    fy = sy_fp & 0xFFu;
    for (x = 0; x < dw; ++x) {
      int32_t ox = dx + x;
      uint32_t sx_fp, sx0, sx1, fx, col, cov, a;
      if (ox < cl->x0 || ox >= cl->x1 || ox < 0 || ox >= (int32_t)ow) continue;
      cov = (r > 0) ? (uint32_t)rrect_cov(x, y, dw, dh, r) : 255u;
      if (cov == 0u) continue;
      sx_fp = (uint32_t)(((uint64_t)sx0_i << 8) +
                         ((uint64_t)x * (uint64_t)(sw_i > 1 ? sw_i - 1 : 0) << 8) /
                             (uint64_t)dw);
      sx0 = sx_fp >> 8; if (sx0 >= sw) sx0 = sw - 1u;
      sx1 = (sx0 + 1u < sw) ? sx0 + 1u : sx0;
      fx = sx_fp & 0xFFu;
      col = lerp_argb(
          lerp_argb(src[(size_t)sy0 * sw + sx0], src[(size_t)sy0 * sw + sx1], fx),
          lerp_argb(src[(size_t)sy1 * sw + sx0], src[(size_t)sy1 * sw + sx1], fx),
          fy);
      a = ((((col >> 24) & 0xFFu) * opacity + 127u) / 255u) * cov / 255u;
      blend_px(line, ox, col, a);
    }
  }
}

static uint8_t eff_opacity(const struct capy_dl_px_node *nd) {
  uint32_t op = nd->opacity;
  if (nd->has_filter && nd->filter_opacity_pct < 100u)
    op = (op * (uint32_t)nd->filter_opacity_pct) / 100u;
  return op > 255u ? 255u : (uint8_t)op;
}

static uint32_t filter_color(uint32_t argb, const struct capy_dl_px_node *nd) {
  uint32_t a, r, g, b;
  if (!nd->has_filter) return argb;
  a = (argb >> 24) & 0xFFu; r = (argb >> 16) & 0xFFu;
  g = (argb >> 8) & 0xFFu; b = argb & 0xFFu;
  if (nd->filter_grayscale_pct > 0u) {
    uint32_t pct = nd->filter_grayscale_pct > 100u ? 100u : nd->filter_grayscale_pct;
    uint32_t lum = (r * 299u + g * 587u + b * 114u) / 1000u;
    r = (r * (100u - pct) + lum * pct) / 100u;
    g = (g * (100u - pct) + lum * pct) / 100u;
    b = (b * (100u - pct) + lum * pct) / 100u;
  }
  if (nd->filter_brightness_pct != 100u && nd->filter_brightness_pct > 0u) {
    uint32_t br = nd->filter_brightness_pct;
    r = (r * br) / 100u; if (r > 255u) r = 255u;
    g = (g * br) / 100u; if (g > 255u) g = 255u;
    b = (b * br) / 100u; if (b > 255u) b = 255u;
  }
  return (a << 24) | (r << 16) | (g << 8) | b;
}

static int find_ci(const char *hay, size_t hlen, const char *needle, size_t nlen,
                   size_t start) {
  size_t i, j;
  if (nlen == 0u || hlen < nlen) return -1;
  for (i = start; i + nlen <= hlen; ++i) {
    for (j = 0u; j < nlen; ++j) {
      if (tolower((unsigned char)hay[i + j]) != tolower((unsigned char)needle[j]))
        break;
    }
    if (j == nlen) return (int)i;
  }
  return -1;
}

static void draw_node(const struct capy_dom_doc *dom,
                      const struct capy_dl_px *dl,
                      const struct capy_dl_px_node *nd,
                      uint32_t *out, uint32_t ow, uint32_t oh,
                      int32_t scroll_y, const struct capy_render_opts *opts,
                      int *find_idx) {
  int32_t x = nd->x + (nd->has_transform ? nd->tx_px : 0);
  int32_t y = (nd->is_fixed ? nd->y : (nd->y - scroll_y)) +
              (nd->has_transform ? nd->ty_px : 0);
  uint8_t op = eff_opacity(nd);
  struct gfx_clip cl = {0, 0, (int32_t)ow, (int32_t)oh};
  struct capy_platform *plat = opts ? opts->plat : NULL;
  if (nd->is_sticky && !nd->is_fixed && y < nd->sticky_top) y = nd->sticky_top;
  if (op == 0u) return;
  if (nd->kind == CAPY_DL_PX_TEXT && opts && opts->find_len > 0u && nd->text_len > 0u) {
    const char *ts = dl->strings + nd->text_off;
    size_t pos = 0u;
    int hit;
    while ((hit = find_ci(ts, nd->text_len, opts->find_query, opts->find_len, pos)) >= 0) {
      int cur = (*find_idx)++;
      if (opts->out_find_active_y && cur == opts->find_active_idx)
        *opts->out_find_active_y = nd->y;
      if (y + nd->h >= -40 && y <= (int32_t)oh + 40) {
        uint32_t fs = nd->font_size ? nd->font_size : 14u;
        int32_t mx = x + (int32_t)capy_plat_font_measure_px(plat, ts, (size_t)hit, fs, nd->font_bold, 0);
        int32_t mw = (int32_t)capy_plat_font_measure_px(plat, ts + hit, opts->find_len, fs, nd->font_bold, 0);
        uint32_t hc = (cur == opts->find_active_idx) ? 0xFFF97316u : 0xFFFDE047u;
        capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                            mx - 1, y, mw + 2, (int32_t)fs + 4, 3, hc, 200u);
      }
      pos = (size_t)hit + opts->find_len;
    }
  }
  if (y + nd->h < -40 || y > (int32_t)oh + 40) return;
  if (nd->has_clip) {
    int32_t cy = nd->is_fixed ? nd->clip_y : (nd->clip_y - scroll_y);
    if (nd->clip_x > cl.x0) cl.x0 = nd->clip_x;
    if (cy > cl.y0) cl.y0 = cy;
    if (nd->clip_x + nd->clip_w < cl.x1) cl.x1 = nd->clip_x + nd->clip_w;
    if (cy + nd->clip_h < cl.y1) cl.y1 = cy + nd->clip_h;
    if (cl.x1 <= cl.x0 || cl.y1 <= cl.y0) return;
  }

  switch (nd->kind) {
  case CAPY_DL_PX_RECT:
    if (nd->has_shadow)
      capy_gfx_draw_shadow(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                           x, y, nd->w, nd->h, nd->radius,
                           nd->shadow_x, nd->shadow_y, nd->shadow_blur,
                           filter_color(nd->shadow_color, nd));
    if (nd->has_gradient)
      fill_gradient(out, ow, oh, &cl, x, y, nd->w, nd->h, nd->radius,
                    filter_color(nd->grad_c0, nd), filter_color(nd->grad_c1, nd),
                    filter_color(nd->grad_c2, nd), nd->grad_stops,
                    nd->grad_angle_deg, op);
    else if (((nd->color >> 24) & 0xFFu) > 0u)
      capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                          x, y, nd->w, nd->h, nd->radius,
                          filter_color(nd->color, nd), op);
    if (opts && opts->resolve_image && nd->bg_image_len > 0u) {
      const uint32_t *ipx = NULL;
      uint32_t iw = 0u, ih = 0u;
      if (opts->resolve_image(opts->image_ctx, dl->strings + nd->bg_image_off,
                              nd->bg_image_len, &ipx, &iw, &ih) == 1 && ipx)
        blit_bilinear(out, ow, oh, &cl, x, y, nd->w, nd->h, nd->radius,
                      ipx, iw, ih, op, nd->bg_image_size);
    }
    {
      uint32_t bc = filter_color(nd->border_color, nd);
      if (nd->border_w[0] > 0 && nd->border_w[0] == nd->border_w[1] &&
          nd->border_w[0] == nd->border_w[2] && nd->border_w[0] == nd->border_w[3]) {
        capy_gfx_stroke_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                              x, y, nd->w, nd->h, nd->radius, nd->border_w[0], bc, op);
      } else {
        if (nd->border_w[0] > 0)
          capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                              x, y, nd->w, nd->border_w[0], 0, bc, op);
        if (nd->border_w[2] > 0)
          capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                              x, y + nd->h - nd->border_w[2], nd->w, nd->border_w[2], 0, bc, op);
        if (nd->border_w[3] > 0)
          capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                              x, y, nd->border_w[3], nd->h, 0, bc, op);
        if (nd->border_w[1] > 0)
          capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                              x + nd->w - nd->border_w[1], y, nd->border_w[1], nd->h, 0, bc, op);
      }
    }
    if (opts && opts->resolve_iframe && dom &&
        nd->dom_node != CAPY_DOM_NONE && nd->dom_node < dom->node_count &&
        dom->nodes[nd->dom_node].type == CAPY_DOM_ELEMENT &&
        strcmp(dom->nodes[nd->dom_node].name, "iframe") == 0) {
      (void)opts->resolve_iframe(opts->iframe_ctx, nd->dom_node,
                                 out, ow, oh, x, y, nd->w, nd->h,
                                 cl.x0, cl.y0, cl.x1, cl.y1);
    }
    break;

  case CAPY_DL_PX_TEXT:
    if (nd->text_len > 0u && plat) {
      struct capy_font_draw_opts fo;
      int32_t adv;
      uint32_t tc = filter_color(nd->color, nd);
      memset(&fo, 0, sizeof(fo));
      fo.clip_x0 = cl.x0; fo.clip_y0 = cl.y0; fo.clip_x1 = cl.x1; fo.clip_y1 = cl.y1;
      fo.size_px = nd->font_size ? nd->font_size : 14u;
      fo.bold = nd->font_bold;
      fo.italic = nd->font_italic;
      fo.argb = tc;
      fo.opacity = op;
      adv = capy_plat_font_draw_utf8(plat, out, ow, oh, x, y,
                                     dl->strings + nd->text_off, nd->text_len, &fo);
      if (nd->underline && adv > 0) {
        int32_t uy = y + (int32_t)capy_plat_font_ascent_px(plat, fo.size_px) + 2;
        capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                            x, uy, adv, 1, 0, 0xFF000000u | (tc & 0x00FFFFFFu), op);
      }
    }
    break;

  case CAPY_DL_PX_SVG:
    if (dom && nd->dom_node != CAPY_DOM_NONE)
      (void)capy_svg_draw_node(plat, dom, nd->dom_node, out, ow, oh,
                               x, y, nd->w, nd->h, cl.x0, cl.y0, cl.x1, cl.y1);
    break;

  case CAPY_DL_PX_IMAGE: {
    int drew = 0;
    if (opts && opts->resolve_image && nd->url_len > 0u) {
      const uint32_t *ipx = NULL;
      uint32_t iw = 0u, ih = 0u;
      if (opts->resolve_image(opts->image_ctx, dl->strings + nd->url_off,
                              nd->url_len, &ipx, &iw, &ih) == 1 && ipx) {
        blit_bilinear(out, ow, oh, &cl, x, y, nd->w, nd->h, nd->radius,
                      ipx, iw, ih, op, 0u);
        drew = 1;
      }
    }
    if (!drew) {
      capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                          x, y, nd->w, nd->h, nd->radius, 0xFFE2E8F0u, 255u);
      capy_gfx_stroke_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                            x, y, nd->w, nd->h, nd->radius, 1, 0xFF94A3B8u, 255u);
      if (plat && nd->label_len > 0u) {
        struct capy_font_draw_opts fo;
        memset(&fo, 0, sizeof(fo));
        fo.clip_x0 = cl.x0; fo.clip_y0 = cl.y0;
        fo.clip_x1 = (x + nd->w - 4 < cl.x1) ? x + nd->w - 4 : cl.x1;
        fo.clip_y1 = cl.y1;
        fo.size_px = 12u; fo.argb = 0xFF475569u; fo.opacity = 255u;
        capy_plat_font_draw_utf8(plat, out, ow, oh, x + 6, y + 6,
                                 dl->strings + nd->label_off, nd->label_len, &fo);
      }
    }
    break;
  }

  case CAPY_DL_PX_VIDEO: {
    int32_t bar_h = (nd->h >= 40) ? 36 : 0, ch = nd->h - bar_h;
    int drew = 0, playing = 0;
    uint32_t fidx = 0u, fcnt = 0u, cur_s = 0u, dur_s = 0u;
    if (opts && opts->resolve_video) {
      const uint32_t *vpx = NULL;
      uint32_t vw = 0u, vh = 0u;
      if (opts->resolve_video(opts->video_ctx,
                              nd->url_len ? (dl->strings + nd->url_off) : "",
                              nd->url_len, nd->dom_node, nd->media_flags,
                              &vpx, &vw, &vh, &playing, &fidx, &fcnt,
                              &cur_s, &dur_s) == 1 && vpx && vw > 0u && vh > 0u) {
        blit_bilinear(out, ow, oh, &cl, x, y, nd->w, ch, nd->radius,
                      vpx, vw, vh, 255u, 2u);
        drew = 1;
      }
    }
    if (!drew && opts && opts->resolve_image && nd->poster_len > 0u) {
      const uint32_t *ipx = NULL;
      uint32_t iw = 0u, ih = 0u;
      if (opts->resolve_image(opts->image_ctx, dl->strings + nd->poster_off,
                              nd->poster_len, &ipx, &iw, &ih) == 1 && ipx) {
        blit_bilinear(out, ow, oh, &cl, x, y, nd->w, ch, nd->radius,
                      ipx, iw, ih, 255u, 1u);
        drew = 1;
      }
    }
    if (!drew) {
      capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                          x, y, nd->w, ch, nd->radius, 0xFF0F172Au, 255u);
      if (plat) {
        struct capy_font_draw_opts fo;
        memset(&fo, 0, sizeof(fo));
        fo.clip_x0 = cl.x0; fo.clip_y0 = cl.y0; fo.clip_x1 = cl.x1; fo.clip_y1 = cl.y1;
        fo.size_px = 13u; fo.argb = 0xFFCBD5E1u; fo.opacity = 255u;
        capy_plat_font_draw_utf8(plat, out, ow, oh, x + nd->w / 2 - 48,
                                 y + ch / 2 - 8, "No video frame", 14u, &fo);
      }
    }
    if (bar_h > 0) {
      int32_t by = y + ch, track_x = x + 78, track_w = nd->w - 190;
      int32_t v_lh = plat ? (int32_t)capy_plat_font_line_height_px(plat, 11u) : 14;
      int32_t v_ty = by + (bar_h - v_lh) / 2;
      char tbuf[32];
      capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                          x, by, nd->w, bar_h, 0, 0xE60B0F17u, 255u);
      capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                          x, by, nd->w, 1, 0, 0x30FFFFFFu, 255u);
      capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                          x + 8, by + 6, 58, 24, 12,
                          playing ? 0xFF16A34Au : 0xFF0F766Eu, 255u);
      if (plat) {
        struct capy_font_draw_opts fo;
        const char *lbl = playing ? "PAUSE" : "PLAY";
        int32_t lw = (int32_t)capy_plat_font_measure_px(plat, lbl, strlen(lbl), 11u, 1, 0);
        memset(&fo, 0, sizeof(fo));
        fo.clip_x0 = cl.x0; fo.clip_y0 = cl.y0; fo.clip_x1 = cl.x1; fo.clip_y1 = cl.y1;
        fo.size_px = 11u; fo.bold = 1; fo.argb = 0xFFFFFFFFu; fo.opacity = 255u;
        capy_plat_font_draw_utf8(plat, out, ow, oh,
                                 x + 8 + (58 - lw) / 2, v_ty,
                                 lbl, strlen(lbl), &fo);
      }
      if (track_w > 20) {
        int32_t prog = 0;
        capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                            track_x, by + 15, track_w, 5, 3, 0xFF334155u, 255u);
        if (fcnt > 1u)
          prog = (int32_t)(((int64_t)track_w * (fidx % fcnt)) / (fcnt - 1u));
        else if (fcnt == 1u)
          prog = track_w;
        if (prog > 0) {
          capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                              track_x, by + 15, prog, 5, 3, 0xFF14B8A6u, 255u);
        }
        if (fcnt > 0u) {
          capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                              track_x + prog - 5, by + 12, 10, 10, 5,
                              0xFFFFFFFFu, 255u);
        }
      }
      if (plat && nd->w >= 180) {
        struct capy_font_draw_opts fo;
        unsigned cm = (unsigned)((cur_s / 60u) % 100u);
        unsigned cs = (unsigned)(cur_s % 60u);
        unsigned dm = (unsigned)((dur_s / 60u) % 100u);
        unsigned ds = (unsigned)(dur_s % 60u);
        snprintf(tbuf, sizeof(tbuf), "%02u:%02u/%02u:%02u", cm, cs, dm, ds);
        memset(&fo, 0, sizeof(fo));
        fo.clip_x0 = cl.x0; fo.clip_y0 = cl.y0; fo.clip_x1 = cl.x1; fo.clip_y1 = cl.y1;
        fo.size_px = 11u; fo.argb = 0xFFE2E8F0u; fo.opacity = 255u;
        capy_plat_font_draw_utf8(plat, out, ow, oh, x + nd->w - 102, v_ty,
                                 tbuf, strlen(tbuf), &fo);
      }
    }
    break;
  }

  case CAPY_DL_PX_INPUT: {
    int focused = (opts && opts->focused_input_node == nd->dom_node &&
                   nd->dom_node != CAPY_DOM_NONE);
    int is_pw = (nd->media_flags & CAPY_DL_INPUT_PASSWORD) != 0u;
    const char *txt = NULL;
    size_t tlen = 0u;
    uint32_t tc = 0xFF0F172Au;
    uint32_t fs = nd->font_size ? nd->font_size : 14u;
    capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                        x, y, nd->w, nd->h, nd->radius,
                        nd->color ? nd->color : 0xFFFFFFFFu, 255u);
    capy_gfx_stroke_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                          x, y, nd->w, nd->h, nd->radius, focused ? 2 : 1,
                          focused ? 0xFF2563EBu : (nd->border_color ? nd->border_color : 0xFFCBD5E1u),
                          255u);
    if (focused && opts->focused_input_text) {
      txt = opts->focused_input_text; tlen = opts->focused_input_len;
    } else if (nd->text_len > 0u) {
      txt = dl->strings + nd->text_off; tlen = nd->text_len;
    } else if (nd->label_len > 0u) {
      txt = dl->strings + nd->label_off; tlen = nd->label_len;
      tc = 0xFF64748Bu; is_pw = 0;
    }
    if (plat && txt && tlen > 0u) {
      int32_t lh = (int32_t)capy_plat_font_line_height_px(plat, fs);
      struct capy_font_draw_opts fo;
      memset(&fo, 0, sizeof(fo));
      fo.clip_x0 = cl.x0; fo.clip_y0 = cl.y0;
      fo.clip_x1 = (x + nd->w - 8 < cl.x1) ? x + nd->w - 8 : cl.x1;
      fo.clip_y1 = cl.y1;
      fo.size_px = fs; fo.argb = tc; fo.opacity = 255u; fo.mask_password = is_pw;
      capy_plat_font_draw_utf8(plat, out, ow, oh, x + 10, y + (nd->h - lh) / 2,
                               txt, tlen, &fo);
    }
    if ((nd->media_flags & (CAPY_DL_INPUT_CHECKBOX | CAPY_DL_INPUT_RADIO)) &&
        (nd->media_flags & CAPY_DL_INPUT_CHECKED)) {
      int32_t sz = (nd->h < nd->w ? nd->h : nd->w) - 8;
      if (sz > 4)
        capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                            x + (nd->w - sz) / 2, y + (nd->h - sz) / 2, sz, sz,
                            (nd->media_flags & CAPY_DL_INPUT_RADIO) ? sz / 2 : 2,
                            0xFF2563EBu, 255u);
    }
    if (focused && plat) {
      int32_t cx = x + 10;
      if (opts->focused_input_text && opts->focused_input_cursor > 0u)
        cx += (int32_t)capy_plat_font_measure_px(plat, opts->focused_input_text,
                                                 opts->focused_input_cursor, fs, 0, 0);
      if (cx < x + nd->w - 4)
        capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                            cx, y + 6, 2, nd->h - 12, 0, 0xFF2563EBu, 255u);
    }
    break;
  }

  case CAPY_DL_PX_BUTTON: {
    const char *lbl = nd->text_len ? (dl->strings + nd->text_off) : "";
    uint32_t bg = nd->color, fg = nd->fg_color;
    uint32_t fs = nd->font_size ? nd->font_size : 14u;
    if (bg && (bg >> 24) > 0u)
      capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                          x, y, nd->w, nd->h, nd->radius, bg, op ? op : 255u);
    if (nd->border_color && (nd->border_color >> 24) > 0u)
      capy_gfx_stroke_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                            x, y, nd->w, nd->h, nd->radius, 1, nd->border_color, op ? op : 255u);
    if (plat && nd->text_len > 0u) {
      uint32_t tw = capy_plat_font_measure_px(plat, lbl, nd->text_len, fs, nd->font_bold, 0);
      /* Skip drawing overflowing screen-reader text inside tiny icon buttons. */
      if (nd->w <= 48 && tw > (uint32_t)(nd->w + 12)) break;
      int32_t lh = (int32_t)capy_plat_font_line_height_px(plat, fs);
      int32_t tx = x + (nd->w - (int32_t)tw) / 2;
      struct capy_font_draw_opts fo;
      if (tx < x + 4) tx = x + 4;
      if (!fg) {
        uint32_t lum = (((bg >> 16) & 0xFFu) * 299u + ((bg >> 8) & 0xFFu) * 587u +
                        (bg & 0xFFu) * 114u) / 1000u;
        fg = ((bg >> 24) == 0u || lum >= 150u) ? 0xFF0F172Au : 0xFFFFFFFFu;
      }
      memset(&fo, 0, sizeof(fo));
      fo.clip_x0 = cl.x0; fo.clip_y0 = cl.y0;
      fo.clip_x1 = (x + nd->w - 4 < cl.x1) ? x + nd->w - 4 : cl.x1;
      fo.clip_y1 = cl.y1;
      fo.size_px = fs; fo.bold = nd->font_bold; fo.argb = fg; fo.opacity = op ? op : 255u;
      capy_plat_font_draw_utf8(plat, out, ow, oh, tx, y + (nd->h - lh) / 2,
                               lbl, nd->text_len, &fo);
    }
    break;
  }

  case CAPY_DL_PX_CANVAS: {
    int drew = 0;
    if (opts && opts->resolve_canvas) {
      const uint32_t *cpx = NULL;
      uint32_t cw = 0u, ch = 0u;
      if (opts->resolve_canvas(opts->canvas_ctx, nd->dom_node, &cpx, &cw, &ch) == 1 && cpx) {
        blit_bilinear(out, ow, oh, &cl, x, y, nd->w, nd->h, nd->radius, cpx, cw, ch, 255u, 0u);
        drew = 1;
      }
    }
    if (!drew)
      capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                          x, y, nd->w, nd->h, nd->radius, 0xFF0F172Au, 255u);
    if (nd->border_color)
      capy_gfx_stroke_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                            x, y, nd->w, nd->h, nd->radius, 1, nd->border_color, 255u);
    break;
  }

  case CAPY_DL_PX_HR:
    capy_gfx_fill_rrect(out, ow, oh, cl.x0, cl.y0, cl.x1, cl.y1,
                        x, y, nd->w, nd->h > 0 ? nd->h : 1, 0,
                        nd->color ? nd->color : 0xFFCBD5E1u, 255u);
    break;

  case CAPY_DL_PX_LINK:
  default:
    break;
  }
}

int capy_render_dl_px(const struct capy_dom_doc *dom,
                      const struct capy_dl_px *dl,
                      uint32_t *out, uint32_t out_w, uint32_t out_h,
                      int32_t scroll_y, const struct capy_render_opts *opts) {
  size_t i;
  int has_neg = 0, has_pos = 0, find_idx = 0;
  struct gfx_clip full = {0, 0, (int32_t)out_w, (int32_t)out_h};
  if (!dl || !out || out_w == 0u || out_h == 0u) return -1;
  if (dl->has_page_gradient) {
    fill_gradient(out, out_w, out_h, &full, 0, 0, (int32_t)out_w, (int32_t)out_h,
                  0, dl->page_grad_c0, dl->page_grad_c1, dl->page_grad_c2,
                  dl->page_grad_stops, dl->page_grad_angle_deg, 255u);
  } else {
    uint32_t bg = dl->page_bg ? (0xFF000000u | (dl->page_bg & 0x00FFFFFFu)) : 0xFFFFFFFFu;
    size_t k, total = (size_t)out_w * (size_t)out_h;
    for (k = 0u; k < total; ++k) out[k] = bg;
  }
  for (i = 0u; i < dl->node_count; ++i) {
    if (dl->nodes[i].z_index < 0) has_neg = 1;
    else if (dl->nodes[i].z_index > 0) has_pos = 1;
  }
  if (has_neg)
    for (i = 0u; i < dl->node_count; ++i)
      if (dl->nodes[i].z_index < 0)
        draw_node(dom, dl, &dl->nodes[i], out, out_w, out_h, scroll_y, opts, &find_idx);
  for (i = 0u; i < dl->node_count; ++i)
    if (dl->nodes[i].z_index == 0)
      draw_node(dom, dl, &dl->nodes[i], out, out_w, out_h, scroll_y, opts, &find_idx);
  if (has_pos) {
    int32_t prev_z = 0;
    for (;;) {
      int32_t next_z = 0x7FFFFFFF;
      int found = 0;
      for (i = 0u; i < dl->node_count; ++i) {
        int32_t z = dl->nodes[i].z_index;
        if (z > prev_z && z < next_z) { next_z = z; found = 1; }
      }
      if (!found) break;
      for (i = 0u; i < dl->node_count; ++i)
        if (dl->nodes[i].z_index == next_z)
          draw_node(dom, dl, &dl->nodes[i], out, out_w, out_h, scroll_y, opts, &find_idx);
      prev_z = next_z;
    }
  }
  if (opts && opts->out_find_total) *opts->out_find_total = find_idx;
  return 0;
}

static int node_hit_px(const struct capy_dl_px_node *nd,
                       int32_t px, int32_t py, int32_t scroll_y) {
  int32_t y;
  if (!nd) return 0;
  y = nd->is_fixed ? nd->y : (nd->y - scroll_y);
  if (!nd->is_fixed && nd->is_sticky && y < nd->sticky_top) y = nd->sticky_top;
  if (nd->has_clip && nd->clip_w > 0 && nd->clip_h > 0) {
    int32_t cy = nd->is_fixed ? nd->clip_y : (nd->clip_y - scroll_y);
    if (px < nd->clip_x || px >= nd->clip_x + nd->clip_w ||
        py < cy || py >= cy + nd->clip_h)
      return 0;
  }
  return px >= nd->x && px < nd->x + nd->w && py >= y && py < y + nd->h;
}

const struct capy_dl_px_node *capy_render_hit_link(const struct capy_dl_px *dl,
                                                   int32_t px, int32_t py,
                                                   int32_t scroll_y) {
  size_t i;
  const struct capy_dl_px_node *best = NULL;
  if (!dl) return NULL;
  for (i = 0u; i < dl->node_count; ++i) {
    const struct capy_dl_px_node *nd = &dl->nodes[i];
    if (nd->kind != CAPY_DL_PX_LINK || nd->url_len == 0u) continue;
    if (node_hit_px(nd, px, py, scroll_y) && (!best || nd->z_index >= best->z_index))
      best = nd;
  }
  return best;
}

const struct capy_dl_px_node *capy_render_hit_control(const struct capy_dl_px *dl,
                                                      int32_t px, int32_t py,
                                                      int32_t scroll_y) {
  size_t i;
  const struct capy_dl_px_node *best = NULL;
  if (!dl) return NULL;
  for (i = 0u; i < dl->node_count; ++i) {
    const struct capy_dl_px_node *nd = &dl->nodes[i];
    if (nd->kind != CAPY_DL_PX_INPUT && nd->kind != CAPY_DL_PX_BUTTON &&
        nd->kind != CAPY_DL_PX_VIDEO)
      continue;
    if (node_hit_px(nd, px, py, scroll_y) && (!best || nd->z_index >= best->z_index))
      best = nd;
  }
  return best;
}
