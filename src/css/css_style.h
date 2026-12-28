/*
 * capy-browser-core: CSS3 stylesheet parser, cascade, custom variables,
 * @media evaluator, UA stylesheet, and full selector matcher (querySelector).
 *
 * Pure, freestanding C11, zero malloc (caller provides arenas).
 * Coexists with legacy css_parse.h/cascade.h so existing fixtures stay intact.
 */
#ifndef CAPY_CSS_STYLE_H
#define CAPY_CSS_STYLE_H

#include <stddef.h>
#include <stdint.h>

#include "dom.h"

#define CAPY_STYLE_MAX_RULES 8192u
#define CAPY_STYLE_MAX_DECLS 24576u
#define CAPY_STYLE_STRING_ARENA 524288u
#define CAPY_STYLE_MAX_VARS 256u
#define CAPY_STYLE_MAX_GRID_COLS 16u
#define CAPY_STYLE_MAX_SEL_PARTS 8u
#define CAPY_STYLE_MAX_BG_URLS 64u
#define CAPY_STYLE_BG_URL_MAX 512u
#define CAPY_STYLE_MAX_HITS 256u
#define CAPY_STYLE_MAX_IMPORTS 32u
#define CAPY_STYLE_IMPORT_URL_MAX 128u
#define CAPY_STYLE_MAX_IMPORT_DEPTH 8u
#define CAPY_STYLE_MAX_KEYFRAMES 16u
#define CAPY_STYLE_MAX_KF_STOPS 6u
#define CAPY_STYLE_MAX_PSEUDO 256u
#define CAPY_STYLE_PSEUDO_CONTENT_MAX 128u

enum capy_display_kind {
  CAPY_DISP_BLOCK = 0,
  CAPY_DISP_INLINE,
  CAPY_DISP_INLINE_BLOCK,
  CAPY_DISP_FLEX,
  CAPY_DISP_INLINE_FLEX,
  CAPY_DISP_GRID,
  CAPY_DISP_TABLE,
  CAPY_DISP_TABLE_ROW,
  CAPY_DISP_TABLE_CELL,
  CAPY_DISP_LIST_ITEM,
  CAPY_DISP_NONE
};

enum capy_pos_kind {
  CAPY_POS_STATIC = 0,
  CAPY_POS_RELATIVE,
  CAPY_POS_ABSOLUTE,
  CAPY_POS_FIXED,
  CAPY_POS_STICKY
};

enum capy_flex_dir {
  CAPY_FLEX_ROW = 0,
  CAPY_FLEX_COLUMN
};

enum capy_justify {
  CAPY_JUST_START = 0,
  CAPY_JUST_CENTER,
  CAPY_JUST_END,
  CAPY_JUST_SPACE_BETWEEN,
  CAPY_JUST_SPACE_AROUND,
  CAPY_JUST_SPACE_EVENLY
};

enum capy_align {
  CAPY_ALIGN_STRETCH = 0,
  CAPY_ALIGN_START,
  CAPY_ALIGN_CENTER,
  CAPY_ALIGN_END
};

enum capy_text_align {
  CAPY_TALIGN_LEFT = 0,
  CAPY_TALIGN_CENTER,
  CAPY_TALIGN_RIGHT
};

enum capy_len_unit {
  CAPY_LEN_AUTO = 0,
  CAPY_LEN_PX,
  CAPY_LEN_PCT,
  CAPY_LEN_FR,
  CAPY_LEN_NONE
};

struct capy_len {
  enum capy_len_unit unit;
  int32_t value; /* fixed-point * 100 (or px * 100, pct * 100) */
};

struct capy_style_computed {
  enum capy_display_kind display;
  enum capy_pos_kind position;
  int border_box; /* box-sizing: border-box */
  int visibility_hidden;
  int overflow_hidden;

  int32_t margin[4];  /* top, right, bottom, left (px) */
  int margin_auto[4];
  int32_t padding[4];
  int32_t border_w[4];
  uint32_t border_color[4];
  uint8_t border_color_set;
  uint8_t border_none;

  struct capy_len width;
  struct capy_len height;
  struct capy_len min_width;
  struct capy_len max_width;
  struct capy_len min_height;
  struct capy_len max_height;
  struct capy_len top;
  struct capy_len right;
  struct capy_len bottom;
  struct capy_len left;

  /* Flex */
  enum capy_flex_dir flex_dir;
  int flex_wrap;
  int flex_reverse;
  enum capy_justify justify_content;
  enum capy_align align_items;
  enum capy_align align_self; /* -1 = inherit align_items */
  int has_align_self;
  int32_t flex_grow;   /* * 100 */
  int32_t flex_shrink; /* * 100 */
  struct capy_len flex_basis;
  int32_t gap_x;
  int32_t gap_y;

  /* Grid */
  uint32_t grid_cols;
  struct capy_len grid_col_def[CAPY_STYLE_MAX_GRID_COLS];
  uint32_t grid_auto_min_px;
  uint32_t grid_col_span;

  /* Paint & effects */
  uint32_t color;          /* ARGB */
  uint32_t bg_color;       /* ARGB (alpha 0 = transparent) */
  uint16_t bg_image_idx;   /* 0 = none, else 1-based index into style_tree->bg_urls */
  uint8_t bg_image_size;   /* 0 = stretch, 1 = cover, 2 = contain */
  int has_gradient;
  uint32_t grad_c0;
  uint32_t grad_c1;
  uint32_t grad_c2;
  int grad_stops;
  int32_t grad_angle_deg;
  int32_t border_radius;
  int border_radius_pct; /* fixed-point * 100 (e.g. 5000 = 50%), 0 = use px */
  uint8_t float_dir;     /* 0 = none, 1 = left, 2 = right */
  int has_shadow;
  int32_t shadow_x;
  int32_t shadow_y;
  int32_t shadow_blur;
  uint32_t shadow_color;
  uint8_t opacity; /* 0..255 */
  uint8_t align_descendants; /* HTML presentational hint, distinct from CSS text-align */

  /* Typography */
  uint32_t font_size;   /* px */
  int font_bold;
  int font_italic;
  int font_mono;
  uint32_t line_height; /* px (0 = auto) */
  enum capy_text_align text_align;
  int text_underline;
  int white_space_pre;
  int white_space_wrap;
  int white_space_nowrap;
  int text_overflow_ellipsis;
  int list_style_none;
  int32_t z_index;
  uint8_t var_cycle_hit;

  /* P08/P09 additive: transform, filter, and @keyframes animation metadata. */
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
  char anim_name[40];
  uint32_t anim_duration_ms;
  uint32_t anim_delay_ms;
  int anim_infinite;
  uint32_t anim_iterations;
  uint8_t anim_has_spec;
};

struct capy_style_decl {
  size_t prop_off, prop_len;
  size_t val_off, val_len;
  int important;
};

struct capy_style_rule {
  size_t sel_off, sel_len;
  uint32_t specificity;
  size_t decl_start, decl_count;
  uint32_t order;
};

struct capy_style_var {
  char name[40];
  char value[96];
};

struct capy_style_sheet {
  struct capy_style_rule rules[CAPY_STYLE_MAX_RULES];
  size_t rule_count;
  struct capy_style_decl decls[CAPY_STYLE_MAX_DECLS];
  size_t decl_count;
  char strings[CAPY_STYLE_STRING_ARENA];
  size_t string_len;
  struct capy_style_var vars[CAPY_STYLE_MAX_VARS];
  size_t var_count;
  uint32_t viewport_w;
  uint32_t viewport_h;
  int prefers_dark;
  size_t hover_node;
  size_t focus_node;

  /* P08/P09 additive: cycle-safe @import tracking & @keyframes rules. */
  char imported_urls[CAPY_STYLE_MAX_IMPORTS][CAPY_STYLE_IMPORT_URL_MAX];
  size_t imported_count;
  uint32_t import_depth;
  struct {
    char name[40];
    struct {
      uint16_t pct_x10; /* 0..1000 */
      size_t decl_start;
      size_t decl_count;
    } stops[CAPY_STYLE_MAX_KF_STOPS];
    size_t stop_count;
  } keyframes[CAPY_STYLE_MAX_KEYFRAMES];
  size_t keyframe_count;
};

struct capy_style_match_hit {
  size_t rule_idx;
  uint32_t spec;
  uint32_t order;
};

struct capy_style_scoped_var {
  char name[40];
  char value[96];
};

struct capy_style_pseudo {
  size_t owner_node;
  uint8_t is_after; /* 0 = ::before, 1 = ::after */
  char content[CAPY_STYLE_PSEUDO_CONTENT_MAX];
  size_t content_len;
  uint32_t color;
  uint32_t bg_color;
  uint32_t font_size;
  int font_bold;
  int font_italic;
  int32_t padding[4];
  int32_t margin[4];
  int32_t border_w[4];
  uint32_t border_color;
  int32_t border_radius;
  enum capy_display_kind display;
  uint8_t opacity;
};

struct capy_style_tree {
  struct capy_style_computed styles[CAPY_DOM_MAX_NODES];
  size_t node_count;
  char bg_urls[CAPY_STYLE_MAX_BG_URLS][CAPY_STYLE_BG_URL_MAX];
  size_t bg_url_count;
  /* Reusable traversal scratch (keeps ring-3 stack tiny across deep trees). */
  struct capy_style_match_hit hits[CAPY_STYLE_MAX_HITS];
  struct capy_style_scoped_var scoped_vars[CAPY_STYLE_MAX_VARS];
  size_t scoped_var_count;
  /* P08/P09 additive: generated ::before / ::after boxes. */
  struct capy_style_pseudo pseudos[CAPY_STYLE_MAX_PSEUDO];
  size_t pseudo_count;
  /* Wave 16 additive: parent color for `color: inherit` after UA defaults. */
  uint32_t cur_parent_color;
};

/* Callback to fetch an @import stylesheet (host enforces CSP/CORS/quota).
 * Return 0 on success with `*out_css`/`*out_len` valid during parse. */
typedef int (*capy_style_import_fn)(void *ctx, const char *url, size_t url_len,
                                    const char **out_css, size_t *out_len);

/* Reset & parse CSS3 stylesheet (evaluates @media against viewport). */
void capy_style_sheet_init(struct capy_style_sheet *sheet, uint32_t vp_w,
                           uint32_t vp_h, int prefers_dark);
int capy_style_parse(struct capy_style_sheet *sheet, const char *css,
                     size_t css_len);
int capy_style_parse_ex(struct capy_style_sheet *sheet, const char *css,
                        size_t css_len, const char *base_url,
                        capy_style_import_fn import_fn, void *import_ctx);

/* Lookup generated ::before (is_after=0) or ::after (is_after=1) pseudo-element. */
const struct capy_style_pseudo *capy_style_find_pseudo(
    const struct capy_style_tree *tree, size_t owner_node, int is_after);

/* Sample @keyframes animation onto `st` (or entire `tree`) at monotonic `now_ms`.
 * When `reduce_motion` is non-zero, snaps to final keyframe stop cleanly.
 * Returns 1 if any animated property was applied, 0 otherwise. */
int capy_style_sample_animation(const struct capy_style_sheet *sheet,
                                struct capy_style_computed *st,
                                uint64_t now_ms, int reduce_motion);
int capy_style_sample_tree(const struct capy_style_sheet *sheet,
                           struct capy_style_tree *tree,
                           uint64_t now_ms, int reduce_motion);

/* Compute full CSS3 cascaded styles (UA sheet + author sheet + inline style=""
 * + !important + CSS custom properties + inheritance). */
int capy_style_compute(const struct capy_dom_doc *dom,
                       const struct capy_style_sheet *sheet,
                       struct capy_style_tree *out);

/* Full CSS3 selector matcher usable by both cascade and CapyJS
 * querySelector / querySelectorAll. Supports tag, .class, #id, *, compound,
 * descendant, >, +, ~, [attr], [attr=val], [attr^=p], [attr*=s],
 * :first-child, :last-child, :nth-child(odd|even|n), :root, :not(simple). */
int capy_style_match_selector(const struct capy_dom_doc *dom, size_t node_idx,
                              const char *sel, size_t sel_len);

size_t capy_style_query_all(const struct capy_dom_doc *dom, size_t scope_root,
                            const char *sel, size_t sel_len, size_t *out_nodes,
                            size_t max_out);

size_t capy_style_query_one(const struct capy_dom_doc *dom, size_t scope_root,
                            const char *sel, size_t sel_len);

/* Helper color parser (hex #rgb/#rrggbb/#rrggbbaa, rgb(), rgba(), named). */
int capy_style_parse_color(const char *s, size_t len, uint32_t *argb_out);

/* Apply one CSS declaration string ("color: red; width: 10px") onto `st`
 * (also usable from CapyJS element.style mutations). */
void capy_style_apply_inline_str(const struct capy_style_sheet *sheet,
                                 struct capy_style_computed *st,
                                 const char *css_text, size_t len,
                                 uint32_t vp_w, uint32_t vp_h);

/* Emit computed CSS property name/value pairs (for window.getComputedStyle). */
typedef void (*capy_style_emit_fn)(void *ctx, const char *prop, const char *val);
void capy_style_emit_computed(const struct capy_style_computed *st,
                              capy_style_emit_fn emit, void *ctx);

#endif /* CAPY_CSS_STYLE_H */
