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

#define CAPY_DL_PX_MAX_NODES 6144u
#define CAPY_DL_PX_STRING_ARENA 131072u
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

  /* Paint */
  uint32_t color;        /* fg for TEXT, fill for RECT */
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
};

typedef uint32_t (*capy_measure_text_fn)(const char *text, size_t len,
                                         uint32_t font_size, int bold,
                                         void *ctx);

/* Lay out DOM + computed styles into pixel display list `out`. */
int capy_layout_px(const struct capy_dom_doc *dom,
                   const struct capy_style_tree *styles, const char *base_url,
                   int32_t viewport_w, int32_t viewport_h,
                   capy_measure_text_fn measure_fn, void *measure_ctx,
                   struct capy_dl_px *out);

#endif /* CAPY_LAYOUT_PX_H */
