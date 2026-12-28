/*
 * Portable pixel display-list rasterizer + CapyCodecs image cache bridge.
 * Renders `struct capy_dl_px` into a caller-provided ARGB32 viewport buffer.
 */
#ifndef CAPYBROWSER_RENDER_H
#define CAPYBROWSER_RENDER_H

#include <stddef.h>
#include <stdint.h>

#include "capy_platform.h"
#include "dom.h"
#include "layout_px.h"

struct capy_render_opts {
  struct capy_platform *plat;
  int (*resolve_image)(void *ctx, const char *url, size_t url_len,
                       const uint32_t **out_px, uint32_t *out_w, uint32_t *out_h);
  void *image_ctx;
  int (*resolve_canvas)(void *ctx, size_t dom_node,
                        const uint32_t **out_px, uint32_t *out_w, uint32_t *out_h);
  void *canvas_ctx;
  int (*resolve_iframe)(void *ctx, size_t dom_node,
                        uint32_t *out, uint32_t ow, uint32_t oh,
                        int32_t x, int32_t y, int32_t w, int32_t h,
                        int32_t cx0, int32_t cy0, int32_t cx1, int32_t cy1);
  void *iframe_ctx;
  int (*resolve_video)(void *ctx, const char *url, size_t url_len,
                       size_t dom_node, uint32_t media_flags,
                       const uint32_t **out_px, uint32_t *out_w, uint32_t *out_h,
                       int *out_playing, uint32_t *out_fidx, uint32_t *out_fcnt,
                       uint32_t *out_cur_sec, uint32_t *out_dur_sec);
  void *video_ctx;
  size_t focused_input_node;
  const char *focused_input_text;
  size_t focused_input_len;
  size_t focused_input_cursor;
  const char *find_query;
  size_t find_len;
  int find_active_idx;
  int *out_find_total;
  int32_t *out_find_active_y;
};

/* Decode PNG/JPEG/BMP/WebP/GIF/ICO/QOI via CapyCodecs + PAL inflate. */
int capy_render_decode_image(const uint8_t *bytes, size_t len,
                             uint32_t **out_px, uint32_t *out_w, uint32_t *out_h);

/* Render display list into viewport buffer `out` (width = out_w, height = out_h). */
int capy_render_dl_px(const struct capy_dom_doc *dom,
                      const struct capy_dl_px *dl,
                      uint32_t *out, uint32_t out_w, uint32_t out_h,
                      int32_t scroll_y, const struct capy_render_opts *opts);

const struct capy_dl_px_node *capy_render_hit_link(const struct capy_dl_px *dl,
                                                   int32_t px, int32_t py,
                                                   int32_t scroll_y);
const struct capy_dl_px_node *capy_render_hit_control(const struct capy_dl_px *dl,
                                                      int32_t px, int32_t py,
                                                      int32_t scroll_y);

/* Shared anti-aliased drawing primitives reused by capybrowser_chrome.c. */
void capy_gfx_fill_rrect(uint32_t *out, uint32_t ow, uint32_t oh,
                         int32_t cx0, int32_t cy0, int32_t cx1, int32_t cy1,
                         int32_t x, int32_t y, int32_t w, int32_t h,
                         int32_t r, uint32_t argb, uint8_t opacity);
void capy_gfx_stroke_rrect(uint32_t *out, uint32_t ow, uint32_t oh,
                           int32_t cx0, int32_t cy0, int32_t cx1, int32_t cy1,
                           int32_t x, int32_t y, int32_t w, int32_t h,
                           int32_t r, int32_t bw, uint32_t argb, uint8_t opacity);
void capy_gfx_draw_shadow(uint32_t *out, uint32_t ow, uint32_t oh,
                          int32_t cx0, int32_t cy0, int32_t cx1, int32_t cy1,
                          int32_t x, int32_t y, int32_t w, int32_t h,
                          int32_t r, int32_t sx, int32_t sy, int32_t blur,
                          uint32_t color);
void capy_gfx_draw_line(uint32_t *out, uint32_t ow, uint32_t oh,
                        float x0, float y0, float x1, float y1,
                        float width, uint32_t argb);
void capy_gfx_draw_circle_stroke(uint32_t *out, uint32_t ow, uint32_t oh,
                                 float cx, float cy, float r,
                                 float width, uint32_t argb);

#endif /* CAPYBROWSER_RENDER_H */
