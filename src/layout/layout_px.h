/*
 * capy-browser-core: pixel-coordinate CSS3 layout & display-list engine.
 *
 * Supports Block + Inline word-wrapping (via measure_text_fn callback), Box
 * Model, Flexbox, CSS Grid, Tables, relative/absolute/fixed positioning,
 * rounded corners, linear gradients, box shadows, opacity, inline <svg>,
 * exact-span link underlines, forms, Canvas 2D, and HTML5 <video>.
 */
#ifndef CAPY_LAYOUT_PX_H
#define CAPY_LAYOUT_PX_H

#include <stddef.h>
#include <stdint.h>

#include "css_style.h"
#include "dom.h"

#define CAPY_DL_PX_MAX_NODES 16384u
#define CAPY_DL_PX_STRING_ARENA 524288u
#define CAPY_DL_PX_MAX_DEPTH 96u

enum capy_dl_px_kind {
  CAPY_DL_PX_RECT = 0,
  CAPY_DL_PX_TEXT,
  CAPY_DL_PX_IMAGE,
  CAPY_DL_PX_SVG,
  CAPY_DL_PX_LINK,
  CAPY_DL_PX_VIDEO,
  CAPY_DL_PX_INPUT,
  CAPY_DL_PX_BUTTON,
  CAPY_DL_PX_CANVAS,
  CAPY_DL_PX_HR
};

struct capy_dl_px_node {
  enum capy_dl_px_kind kind;
  int32_t x, y, w, h;
  size_t dom_node;

  /* Text / label / URL / poster slices into dl->strings */
  size_t text_off, text_len;
  size_t url_off, url_len;
  size_t label_off, label_len;
  size_t poster_off, poster_len;
  size_t audio_off, audio_len;
  size_t bg_image_off, bg_image_len;
  uint8_t bg_image_size; /* 0 = stretch, 1 = cover, 2 = contain */
  int32_t clip_x, clip_y, clip_w, clip_h;
  int has_clip;
  int32_t z_index;

  /* Paint */
  uint32_t color;        /* fg for TEXT, fill for RECT/BUTTON/INPUT */
  uint32_t fg_color;     /* optional fg override for BUTTON/INPUT (0 = auto) */
  uint32_t border_color;
  int32_t border_w[4];   /* top, right, bottom, left */
  int32_t radius;
  int has_gradient;
  uint32_t grad_c0, grad_c1, grad_c2;
  int grad_stops;
  int32_t grad_angle_deg;
  int has_shadow;
  int32_t shadow_x, shadow_y, shadow_blur;
  uint32_t shadow_color;
  uint8_t opacity;

  /* Typography */
  uint32_t font_size;
  int font_bold;
  int font_italic;
  int underline;
  uint32_t media_flags;
  int is_fixed;
  int is_sticky;
  int32_t sticky_top;

  /* P08/P09 additive: CSS transform and filter metadata. */
  int has_transform;
  int32_t tx_px;
  int32_t ty_px;
  int32_t scale_x_pct; /* 100 = 1.0 */
  int32_t scale_y_pct; /* 100 = 1.0 */
  int32_t rotate_deg;
  int has_filter;
  uint32_t filter_blur_px;
  uint16_t filter_brightness_pct; /* 100 = normal */
  uint16_t filter_opacity_pct;    /* 100 = normal */
  uint16_t filter_grayscale_pct;  /* 0 = normal */
};

struct capy_dl_px {
  struct capy_dl_px_node nodes[CAPY_DL_PX_MAX_NODES];
  size_t node_count;
  char strings[CAPY_DL_PX_STRING_ARENA];
  size_t string_len;
  int32_t viewport_w;
  int32_t viewport_h;
  int32_t content_height;
  uint32_t page_bg;
  int has_page_gradient;
  uint32_t page_grad_c0, page_grad_c1, page_grad_c2;
  int page_grad_stops;
  int32_t page_grad_angle_deg;
  int truncated;

  /* Private scratch, owned by this caller's arena. Nested formatting contexts
   * must preserve sibling data without growing the ring-3 stack per level. */
  union {
    struct {
      uint16_t kids[128], start[128];
      int32_t width[128], height[128];
    } flex;
    struct {
      size_t rows[128];
      int32_t col_w[32];
      int32_t col_x[32];
    } tbl;
    struct {
      int32_t width[CAPY_STYLE_MAX_GRID_COLS], x[CAPY_STYLE_MAX_GRID_COLS];
      size_t row_bg[CAPY_STYLE_MAX_GRID_COLS];
      size_t row_start[CAPY_STYLE_MAX_GRID_COLS];
      int32_t row_h_item[CAPY_STYLE_MAX_GRID_COLS];
      uint8_t row_align[CAPY_STYLE_MAX_GRID_COLS];
    } grid;
  } scratch[CAPY_DL_PX_MAX_DEPTH];
};

typedef uint32_t (*capy_measure_text_fn)(const char *text, size_t len,
                                         uint32_t font_size, int bold,
                                         void *ctx);

/* Optional natural-image-size lookup for <img> without explicit width/height.
 * Returns 1 and fills *w and *h if already decoded, 0 otherwise. */
typedef int (*capy_image_size_fn)(void *ctx, const char *src, size_t src_len,
                                  uint32_t *w, uint32_t *h);

/* Shared hit-test matching browser_render_px clip, scroll, sticky/fixed, and
 * z-index paint order. Returns topmost matching dom_node or CAPY_DOM_NONE. */
size_t capy_dl_px_hit_test(const struct capy_dl_px *dl, int32_t scroll_y,
                           int32_t px, int32_t py);

/* Lay out DOM + computed styles into pixel display list `out`. */
int capy_layout_px_ex(const struct capy_dom_doc *dom,
                      const struct capy_style_tree *styles,
                      const char *base_url, int32_t viewport_w,
                      int32_t viewport_h, capy_measure_text_fn measure_fn,
                      void *measure_ctx, capy_image_size_fn img_size_fn,
                      void *img_size_ctx, struct capy_dl_px *out);

int capy_layout_px(const struct capy_dom_doc *dom,
                   const struct capy_style_tree *styles, const char *base_url,
                   int32_t viewport_w, int32_t viewport_h,
                   capy_measure_text_fn measure_fn, void *measure_ctx,
                   struct capy_dl_px *out);

#endif /* CAPY_LAYOUT_PX_H */
