/* Internal shared declarations between layout_px.c and layout_px_inline.c. */
#ifndef CAPY_LAYOUT_PX_INTERNAL_H
#define CAPY_LAYOUT_PX_INTERNAL_H

#include "layout_px.h"

struct lpx_clip {
  int active;
  int32_t x, y, w, h;
};

struct lpx_cb {
  int32_t x, y, w, h;
};

struct lpx_ctx {
  const struct capy_dom_doc *dom;
  const struct capy_style_tree *styles;
  const char *base_url;
  int32_t vp_w, vp_h;
  capy_measure_text_fn measure;
  void *measure_ctx;
  capy_image_size_fn img_size;
  void *img_size_ctx;
  struct capy_dl_px *dl;
  int depth;
  struct lpx_clip clip;
  struct lpx_cb cb;
  int32_t z_ctx;
  size_t shadow_host;
};

size_t lpx_intern(struct capy_dl_px *dl, const char *s, size_t len);
struct capy_dl_px_node *lpx_push_ctx(struct lpx_ctx *c,
                                     enum capy_dl_px_kind kind,
                                     int32_t z_index);
uint32_t lpx_measure(struct lpx_ctx *c, const char *s, size_t len,
                     uint32_t fs, int bold);
uint32_t lpx_lh(const struct capy_style_computed *st);
int32_t lpx_resolve_len(struct capy_len l, int32_t parent_px,
                        int32_t fallback);
int32_t lpx_attr_px(const struct capy_dom_doc *dom,
                    const struct capy_dom_node *nd, const char *name,
                    int32_t def_val);
size_t lpx_resolve_url(struct lpx_ctx *c, const char *raw, size_t rlen,
                       size_t *out_len);
int lpx_is_replaced(const struct capy_dom_node *nd);
int lpx_is_hidden_input(const struct capy_dom_doc *dom, size_t idx);
int lpx_is_inline_like(const struct capy_dom_doc *dom,
                       const struct capy_style_tree *styles, size_t child_idx);
void lpx_align_line(struct capy_dl_px *dl, size_t first_node,
                    int32_t line_w, int32_t avail_w,
                    enum capy_text_align align);
void lpx_align_span(struct capy_dl_px *dl, size_t from, size_t end,
                    int32_t line_w, int32_t avail_w, enum capy_text_align align);
void lpx_shift_nodes(struct capy_dl_px *dl, size_t from, size_t end,
                     int32_t dx, int32_t dy);
void lpx_emit_text_wrapped(struct lpx_ctx *c, size_t dom_node,
                           const struct capy_style_computed *st,
                           const char *raw, size_t raw_len, int32_t x,
                           int32_t y, int32_t avail_w, int32_t *cur_x,
                           int32_t *cur_y, int32_t *line_h_io,
                           size_t *line_first_node, int is_fixed,
                           size_t link_node, int32_t *max_w_io);
int32_t lpx_layout_replaced(struct lpx_ctx *c, size_t idx, int32_t x,
                            int32_t y, int32_t avail_w, int32_t *out_w,
                            int is_fixed, size_t link_node);
int32_t lpx_measure_intrinsic_w(struct lpx_ctx *c, size_t idx, int32_t max_w);
int32_t lpx_layout_node(struct lpx_ctx *c, size_t idx, int32_t x, int32_t y,
                        int32_t avail_w, int32_t *out_w, int is_fixed,
                        size_t link_node);
void lpx_layout_oof(struct lpx_ctx *c, size_t ch, int is_fixed_parent);
void lpx_flow_atomic(struct lpx_ctx *c, size_t idx,
                     const struct capy_style_computed *parent,
                     int32_t x, int32_t avail_w, int32_t *cur_x,
                     int32_t *cur_y, int32_t *line_h, size_t *line_first,
                     int is_fixed, size_t link_node, int32_t *max_lw);
void lpx_flow_inline_elem(struct lpx_ctx *c, size_t idx, int32_t x,
                          int32_t y, int32_t avail_w, int32_t *cur_x,
                          int32_t *cur_y, int32_t *line_h,
                          size_t *line_first, int is_fixed,
                          size_t link_node, int32_t *max_lw);

/* layout_px_extra.c: grid stretch, auto table widths, shadow DOM + <slot>. */
int32_t lpx_layout_grid_ex(struct lpx_ctx *c, size_t idx,
                           const struct capy_style_computed *st,
                           int32_t cx, int32_t cy, int32_t cw,
                           int is_fixed, size_t link_node);
int32_t lpx_layout_table_ex(struct lpx_ctx *c, size_t idx, int32_t cx,
                            int32_t cy, int32_t cw, int is_fixed,
                            size_t link_node);
size_t lpx_find_shadow(const struct capy_dom_doc *dom, size_t host_node);
int lpx_emit_slot_projection(struct lpx_ctx *c, size_t slot_idx, int32_t x,
                             int32_t y, int32_t avail_w, int32_t *cur_x,
                             int32_t *cur_y, int32_t *line_h,
                             size_t *line_first, int is_fixed,
                             size_t link_node, int32_t *max_lw);

#endif /* CAPY_LAYOUT_PX_INTERNAL_H */
