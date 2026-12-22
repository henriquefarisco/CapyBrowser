/*
 * capy-browser-core: pixel-coordinate CSS3 layout engine (block, true inline
 * flow, flexbox, CSS grid auto-fit/span, tables w/ colspan, relative/absolute/
 * fixed containing blocks, overflow clipping, and z-index stacking).
 */
#include "layout_px_internal.h"

#include <string.h>

_Static_assert(CAPY_DOM_MAX_NODES <= UINT16_MAX && CAPY_DL_PX_MAX_NODES <= UINT16_MAX,
               "flex scratch index too narrow");

static void lpx_emit_box_bg(struct lpx_ctx *c, size_t dom_node,
                            const struct capy_style_computed *st, int32_t x,
                            int32_t y, int32_t w, int32_t h, int is_fixed) {
  int has_bg = ((st->bg_color >> 24) & 0xFFu) > 0u || st->has_gradient ||
               st->bg_image_idx > 0u;
  int has_b = (st->border_w[0] > 0 || st->border_w[1] > 0 ||
               st->border_w[2] > 0 || st->border_w[3] > 0);
  if (!has_bg && !has_b && !st->has_shadow) return;
  if (w <= 0 || h <= 0) return;
  {
    struct capy_dl_px_node *rn = lpx_push_ctx(c, CAPY_DL_PX_RECT, st->z_index);
    if (!rn) return;
    rn->x = x; rn->y = y; rn->w = w; rn->h = h;
    rn->dom_node = dom_node;
    rn->color = st->bg_color;
    rn->radius = st->border_radius;
    rn->border_w[0] = st->border_w[0];
    rn->border_w[1] = st->border_w[1];
    rn->border_w[2] = st->border_w[2];
    rn->border_w[3] = st->border_w[3];
    rn->border_color = st->border_color[0] ? st->border_color[0]
                     : (st->border_color[2] ? st->border_color[2] : 0xFFCBD5E1u);
    rn->has_gradient = st->has_gradient;
    rn->grad_c0 = st->grad_c0; rn->grad_c1 = st->grad_c1; rn->grad_c2 = st->grad_c2;
    rn->grad_stops = st->grad_stops; rn->grad_angle_deg = st->grad_angle_deg;
    rn->has_shadow = st->has_shadow;
    rn->shadow_x = st->shadow_x; rn->shadow_y = st->shadow_y;
    rn->shadow_blur = st->shadow_blur; rn->shadow_color = st->shadow_color;
    rn->opacity = st->opacity; rn->is_fixed = is_fixed;
    if (st->bg_image_idx > 0u && st->bg_image_idx <= c->styles->bg_url_count) {
      const char *raw = c->styles->bg_urls[st->bg_image_idx - 1u];
      rn->bg_image_off = lpx_resolve_url(c, raw, strlen(raw), &rn->bg_image_len);
      rn->bg_image_size = st->bg_image_size;
    }
  }
}

static struct lpx_clip lpx_intersect_clip(struct lpx_clip cur, int32_t x,
                                          int32_t y, int32_t w, int32_t h) {
  struct lpx_clip out;
  int32_t x0 = x, y0 = y, x1 = x + w, y1 = y + h;
  if (cur.active) {
    if (cur.x > x0) x0 = cur.x;
    if (cur.y > y0) y0 = cur.y;
    if (cur.x + cur.w < x1) x1 = cur.x + cur.w;
    if (cur.y + cur.h < y1) y1 = cur.y + cur.h;
  }
  out.active = 1;
  out.x = x0; out.y = y0;
  out.w = x1 > x0 ? (x1 - x0) : 0;
  out.h = y1 > y0 ? (y1 - y0) : 0;
  return out;
}

static void lpx_layout_oof(struct lpx_ctx *c, size_t ch, int is_fixed_parent) {
  const struct capy_style_computed *st = &c->styles->styles[ch];
  int is_fx = is_fixed_parent || (st->position == CAPY_POS_FIXED);
  struct lpx_cb cb = (st->position == CAPY_POS_FIXED)
                         ? (struct lpx_cb){0, 0, c->vp_w, c->vp_h}
                         : c->cb;
  int32_t w = (st->width.unit == CAPY_LEN_PX || st->width.unit == CAPY_LEN_PCT)
                  ? lpx_resolve_len(st->width, cb.w, cb.w)
                  : lpx_measure_intrinsic_w(c, ch, cb.w);
  int32_t h = (st->height.unit == CAPY_LEN_PX || st->height.unit == CAPY_LEN_PCT)
                  ? lpx_resolve_len(st->height, cb.h, 0)
                  : 0;
  int32_t x = cb.x, y = cb.y;
  int32_t uw = 0;
  if (w < 16) w = cb.w > 16 ? cb.w : 16;
  if (st->left.unit == CAPY_LEN_PX || st->left.unit == CAPY_LEN_PCT)
    x = cb.x + lpx_resolve_len(st->left, cb.w, 0);
  else if (st->right.unit == CAPY_LEN_PX || st->right.unit == CAPY_LEN_PCT)
    x = cb.x + cb.w - w - lpx_resolve_len(st->right, cb.w, 0);
  if (st->top.unit == CAPY_LEN_PX || st->top.unit == CAPY_LEN_PCT)
    y = cb.y + lpx_resolve_len(st->top, cb.h, 0);
  else if (st->bottom.unit == CAPY_LEN_PX || st->bottom.unit == CAPY_LEN_PCT)
    y = cb.y + cb.h - (h > 0 ? h : 32) - lpx_resolve_len(st->bottom, cb.h, 0);
  (void)lpx_layout_node(c, ch, x, y, w, &uw, is_fx, CAPY_DOM_NONE);
}

static int32_t lpx_layout_flex(struct lpx_ctx *c, size_t idx,
                               const struct capy_style_computed *st,
                               int32_t cx, int32_t cy, int32_t cw,
                               int is_fixed, size_t link_node) {
  uint16_t *kids = c->dl->scratch[c->depth - 1].flex.kids;
  size_t nkids = 0u, ch = c->dom->nodes[idx].first_child, i;
  while (ch != CAPY_DOM_NONE && ch < c->dom->node_count && nkids < 128u) {
    const struct capy_style_computed *cst = &c->styles->styles[ch];
    if (c->dom->nodes[ch].type == CAPY_DOM_ELEMENT &&
        cst->display != CAPY_DISP_NONE && !lpx_is_hidden_input(c->dom, ch)) {
      if (cst->position == CAPY_POS_ABSOLUTE || cst->position == CAPY_POS_FIXED)
        lpx_layout_oof(c, ch, is_fixed);
      else
        kids[nkids++] = (uint16_t)ch;
    }
    ch = c->dom->nodes[ch].next_sibling;
  }
  if (nkids == 0u) return 0;
  if (st->flex_reverse) {
    for (i = 0u; i < nkids / 2u; ++i) {
      uint16_t tmp = kids[i];
      kids[i] = kids[nkids - 1u - i];
      kids[nkids - 1u - i] = tmp;
    }
  }
  if (st->flex_dir == CAPY_FLEX_COLUMN) {
    int32_t yy = cy;
    for (i = 0u; i < nkids; ++i) {
      const struct capy_style_computed *kst = &c->styles->styles[kids[i]];
      int32_t mw = cw - kst->margin[1] - kst->margin[3];
      int32_t used_w = 0;
      enum capy_align al = kst->has_align_self ? kst->align_self : st->align_items;
      size_t start = c->dl->node_count;
      if (al != CAPY_ALIGN_STRETCH && kst->width.unit == CAPY_LEN_AUTO &&
          !kst->margin_auto[1] && !kst->margin_auto[3]) {
        int32_t pref = lpx_measure_intrinsic_w(c, kids[i], mw);
        if (pref > 0 && pref < mw) mw = pref;
      }
      yy += kst->margin[0];
      yy += lpx_layout_node(c, kids[i], cx + kst->margin[3], yy, mw, &used_w,
                            is_fixed, link_node);
      if (!kst->margin_auto[1] && !kst->margin_auto[3] &&
          (al == CAPY_ALIGN_CENTER || al == CAPY_ALIGN_END)) {
        int32_t dx = cw - used_w - kst->margin[1] - kst->margin[3];
        lpx_shift_nodes(c->dl, start, c->dl->node_count,
                        al == CAPY_ALIGN_CENTER ? dx / 2 : dx, 0);
      }
      yy += kst->margin[2];
      if (i + 1u < nkids) yy += st->gap_y;
    }
    return yy - cy;
  }
  {
    int32_t *item_w = c->dl->scratch[c->depth - 1].flex.width;
    int32_t *item_h = c->dl->scratch[c->depth - 1].flex.height;
    uint16_t *item_start = c->dl->scratch[c->depth - 1].flex.start;
    size_t row_s = 0u;
    int32_t total_base = 0, total_grow = 0, max_h = 0, rx = cx, cur_y = cy;
    size_t gaps_w = (nkids > 1u) ? (size_t)st->gap_x * (nkids - 1u) : 0u;
    int32_t free_space;
    for (i = 0u; i < nkids; ++i) {
      const struct capy_style_computed *kst = &c->styles->styles[kids[i]];
      int32_t w;
      if (kst->flex_basis.unit == CAPY_LEN_PX) w = kst->flex_basis.value / 100;
      else if (kst->width.unit == CAPY_LEN_PX || kst->width.unit == CAPY_LEN_PCT)
        w = lpx_resolve_len(kst->width, cw, cw);
      else w = lpx_measure_intrinsic_w(c, kids[i], cw);
      item_w[i] = w > 0 ? w : 0;
      total_base += item_w[i] + kst->margin[1] + kst->margin[3];
      total_grow += kst->flex_grow;
    }
    free_space = cw - total_base - (int32_t)gaps_w;
    if (free_space > 0 && total_grow > 0) {
      for (i = 0u; i < nkids; ++i)
        if (c->styles->styles[kids[i]].flex_grow > 0)
          item_w[i] += (int32_t)(((int64_t)free_space *
                                  c->styles->styles[kids[i]].flex_grow) / total_grow);
      free_space = 0;
    } else if (!st->flex_wrap && free_space < 0 && total_base > 0) {
      int32_t deficit = -free_space;
      int64_t shrink_sum = 0, soft_sum = 0;
      for (i = 0u; i < nkids; ++i) {
        const struct capy_style_computed *kst = &c->styles->styles[kids[i]];
        int32_t sh = kst->flex_shrink > 0 ? kst->flex_shrink : 0;
        int64_t wsh = (int64_t)item_w[i] * (int64_t)sh;
        if (kst->white_space_nowrap) continue;
        shrink_sum += wsh;
        if (item_w[i] > 180) soft_sum += wsh;
      }
      if (shrink_sum > 0) {
        int use_soft = (soft_sum > (int64_t)deficit * 200);
        int64_t denom = use_soft ? soft_sum : shrink_sum;
        for (i = 0u; i < nkids; ++i) {
          const struct capy_style_computed *kst = &c->styles->styles[kids[i]];
          int32_t sh = kst->flex_shrink > 0 ? kst->flex_shrink : 0;
          int32_t cut;
          if (sh == 0 || kst->white_space_nowrap) continue;
          if (use_soft && item_w[i] <= 180) continue;
          cut = (int32_t)(((int64_t)deficit * (int64_t)item_w[i] * (int64_t)sh) / denom);
          item_w[i] -= cut;
          if (item_w[i] < 16) item_w[i] = 16;
        }
      }
      free_space = 0;
    }
    if (free_space > 0 && !st->flex_wrap) {
      if (st->justify_content == CAPY_JUST_CENTER) rx += free_space / 2;
      else if (st->justify_content == CAPY_JUST_END) rx += free_space;
      else if (st->justify_content == CAPY_JUST_SPACE_AROUND)
        rx += free_space / (int32_t)(nkids * 2u);
      else if (st->justify_content == CAPY_JUST_SPACE_EVENLY)
        rx += free_space / (int32_t)(nkids + 1u);
    }
    for (i = 0u; i < nkids; ++i) {
      const struct capy_style_computed *kst = &c->styles->styles[kids[i]];
      int32_t used_w = 0;
      if (st->flex_wrap && i > row_s && rx + item_w[i] > cx + cw) {
        size_t k;
        for (k = row_s; k < i; ++k) {
          const struct capy_style_computed *ks = &c->styles->styles[kids[k]];
          enum capy_align al = ks->has_align_self ? ks->align_self : st->align_items;
          int32_t dy = 0;
          if (al == CAPY_ALIGN_CENTER) dy = (max_h - item_h[k]) / 2;
          else if (al == CAPY_ALIGN_END) dy = max_h - item_h[k];
          lpx_shift_nodes(c->dl, item_start[k],
                          k + 1u < i ? item_start[k + 1u] : c->dl->node_count, 0, dy);
        }
        cur_y += max_h + st->gap_y;
        max_h = 0; rx = cx; row_s = i;
      }
      item_start[i] = (uint16_t)c->dl->node_count;
      item_h[i] = lpx_layout_node(c, kids[i], rx + kst->margin[3],
                                  cur_y + kst->margin[0], item_w[i], &used_w,
                                  is_fixed, link_node);
      item_h[i] += kst->margin[0] + kst->margin[2];
      if (item_h[i] > max_h) max_h = item_h[i];
      rx += item_w[i] + kst->margin[1] + kst->margin[3] + st->gap_x;
      if (free_space > 0 && !st->flex_wrap && nkids > 1u) {
        if (st->justify_content == CAPY_JUST_SPACE_BETWEEN)
          rx += free_space / (int32_t)(nkids - 1u);
        else if (st->justify_content == CAPY_JUST_SPACE_AROUND)
          rx += free_space / (int32_t)nkids;
        else if (st->justify_content == CAPY_JUST_SPACE_EVENLY)
          rx += free_space / (int32_t)(nkids + 1u);
      }
    }
    for (i = row_s; i < nkids; ++i) {
      const struct capy_style_computed *kst = &c->styles->styles[kids[i]];
      enum capy_align al = kst->has_align_self ? kst->align_self : st->align_items;
      int32_t dy = 0;
      if (al == CAPY_ALIGN_CENTER) dy = (max_h - item_h[i]) / 2;
      else if (al == CAPY_ALIGN_END) dy = max_h - item_h[i];
      lpx_shift_nodes(c->dl, item_start[i],
                      i + 1u < nkids ? item_start[i + 1u] : c->dl->node_count, 0, dy);
    }
    return (cur_y - cy) + max_h;
  }
}

static int32_t lpx_layout_grid(struct lpx_ctx *c, size_t idx,
                               const struct capy_style_computed *st,
                               int32_t cx, int32_t cy, int32_t cw,
                               int is_fixed, size_t link_node) {
  uint32_t ncols = st->grid_cols ? st->grid_cols : 1u, col;
  int32_t *col_w = c->dl->scratch[c->depth - 1].grid.width;
  int32_t *col_x = c->dl->scratch[c->depth - 1].grid.x;
  int32_t fixed_sum = 0, fr_sum = 0, total_gap, row_y = cy, row_h = 0;
  size_t ch = c->dom->nodes[idx].first_child;
  if (st->grid_auto_min_px > 0u) {
    uint32_t fit = (uint32_t)(cw / (int32_t)(st->grid_auto_min_px + (uint32_t)st->gap_x));
    if (fit < 1u) fit = 1u;
    if (fit > CAPY_STYLE_MAX_GRID_COLS) fit = CAPY_STYLE_MAX_GRID_COLS;
    ncols = fit;
  }
  total_gap = (ncols > 1u) ? st->gap_x * (int32_t)(ncols - 1u) : 0;
  for (col = 0u; col < ncols; ++col) {
    struct capy_len l = (st->grid_auto_min_px > 0u)
                            ? (struct capy_len){CAPY_LEN_FR, 100}
                            : st->grid_col_def[col];
    if (l.unit == CAPY_LEN_PX || l.unit == CAPY_LEN_PCT) {
      col_w[col] = lpx_resolve_len(l, cw, 0);
      fixed_sum += col_w[col];
    } else {
      col_w[col] = 0;
      fr_sum += (l.unit == CAPY_LEN_FR && l.value > 0) ? l.value : 100;
    }
  }
  for (col = 0u; col < ncols; ++col) {
    if (col_w[col] == 0 && fr_sum > 0) {
      int32_t fr = (st->grid_auto_min_px == 0u &&
                    st->grid_col_def[col].unit == CAPY_LEN_FR &&
                    st->grid_col_def[col].value > 0)
                       ? st->grid_col_def[col].value
                       : 100;
      col_w[col] = (int32_t)(((int64_t)(cw - fixed_sum - total_gap) * fr) / fr_sum);
    }
    col_x[col] = (col == 0u) ? cx : (col_x[col - 1u] + col_w[col - 1u] + st->gap_x);
  }
  col = 0u;
  while (ch != CAPY_DOM_NONE && ch < c->dom->node_count) {
    const struct capy_style_computed *cst = &c->styles->styles[ch];
    if (c->dom->nodes[ch].type == CAPY_DOM_ELEMENT &&
        cst->display != CAPY_DISP_NONE && !lpx_is_hidden_input(c->dom, ch)) {
      if (cst->position == CAPY_POS_ABSOLUTE || cst->position == CAPY_POS_FIXED) {
        lpx_layout_oof(c, ch, is_fixed);
      } else {
        uint32_t span = cst->grid_col_span ? cst->grid_col_span : 1u;
        int32_t cell_w = 0, uw = 0, h;
        uint32_t k;
        if (span > ncols) span = ncols;
        if (col + span > ncols) { row_y += row_h + st->gap_y; row_h = 0; col = 0u; }
        for (k = 0u; k < span; ++k)
          cell_w += col_w[col + k] + (k > 0u ? st->gap_x : 0);
        h = lpx_layout_node(c, ch, col_x[col], row_y, cell_w, &uw, is_fixed, link_node);
        if (h > row_h) row_h = h;
        col += span;
        if (col >= ncols) { row_y += row_h + st->gap_y; row_h = 0; col = 0u; }
      }
    }
    ch = c->dom->nodes[ch].next_sibling;
  }
  return (row_y - cy) + (col > 0u ? row_h : 0);
}

static void lpx_collect_table_rows(const struct capy_dom_doc *dom, size_t root,
                                   size_t rows[128], size_t *nrows) {
  size_t ch = dom->nodes[root].first_child;
  while (ch != CAPY_DOM_NONE && ch < dom->node_count && *nrows < 128u) {
    const struct capy_dom_node *cn = &dom->nodes[ch];
    if (cn->type == CAPY_DOM_ELEMENT) {
      if (strcmp(cn->name, "tr") == 0) rows[(*nrows)++] = ch;
      else if (strcmp(cn->name, "thead") == 0 || strcmp(cn->name, "tbody") == 0 ||
               strcmp(cn->name, "tfoot") == 0)
        lpx_collect_table_rows(dom, ch, rows, nrows);
    }
    ch = cn->next_sibling;
  }
}

static int32_t lpx_layout_table(struct lpx_ctx *c, size_t idx, int32_t cx,
                                int32_t cy, int32_t cw, int is_fixed,
                                size_t link_node) {
  size_t *rows = c->dl->scratch[c->depth - 1].rows;
  size_t nrows = 0u, ri, max_cols = 1u;
  int32_t cur_y = cy;
  lpx_collect_table_rows(c->dom, idx, rows, &nrows);
  for (ri = 0u; ri < nrows; ++ri) {
    size_t ch = c->dom->nodes[rows[ri]].first_child, cols = 0u;
    while (ch != CAPY_DOM_NONE && ch < c->dom->node_count) {
      if (c->dom->nodes[ch].type == CAPY_DOM_ELEMENT) {
        int32_t cs = lpx_attr_px(c->dom, &c->dom->nodes[ch], "colspan", 1);
        cols += (cs > 0 ? (size_t)cs : 1u);
      }
      ch = c->dom->nodes[ch].next_sibling;
    }
    if (cols > max_cols) max_cols = cols;
  }
  for (ri = 0u; ri < nrows; ++ri) {
    size_t ch = c->dom->nodes[rows[ri]].first_child, col = 0u;
    int32_t row_h = 0, unit_w = cw / (int32_t)max_cols;
    while (ch != CAPY_DOM_NONE && ch < c->dom->node_count) {
      const struct capy_dom_node *cn = &c->dom->nodes[ch];
      if (cn->type == CAPY_DOM_ELEMENT) {
        int32_t cs = lpx_attr_px(c->dom, cn, "colspan", 1);
        int32_t uw = 0, hh;
        if (cs < 1) cs = 1;
        hh = lpx_layout_node(c, ch, cx + (int32_t)col * unit_w, cur_y,
                             unit_w * cs, &uw, is_fixed, link_node);
        if (hh > row_h) row_h = hh;
        col += (size_t)cs;
      }
      ch = cn->next_sibling;
    }
    cur_y += row_h;
  }
  return cur_y - cy;
}

/* Atomic inline boxes advance by the painted border box and their margins.
 * Wrapping must finish the old line without moving the newly emitted nodes. */
static void lpx_flow_atomic(struct lpx_ctx *c, size_t idx,
                            const struct capy_style_computed *parent,
                            int32_t x, int32_t avail_w, int32_t *cur_x,
                            int32_t *cur_y, int32_t *line_h, size_t *line_first,
                            int is_fixed, size_t link_node, int32_t *max_lw) {
  const struct capy_style_computed *st = &c->styles->styles[idx];
  size_t start = c->dl->node_count;
  int32_t aw = avail_w, w = 0, h;
  if (lpx_is_hidden_input(c->dom, idx)) return;
  if (!lpx_is_replaced(&c->dom->nodes[idx]) && st->width.unit == CAPY_LEN_AUTO) {
    int32_t pref = lpx_measure_intrinsic_w(c, idx, avail_w);
    if (pref > 0 && pref < aw) aw = pref;
  }
  h = lpx_layout_node(c, idx, *cur_x + st->margin[3], *cur_y + st->margin[0],
                      aw, &w, is_fixed, link_node);
  w += st->margin[1] + st->margin[3];
  h += st->margin[0] + st->margin[2];
  if (!parent->white_space_nowrap && !parent->white_space_pre &&
      *cur_x > x && *cur_x + w > x + avail_w) {
    int32_t dy = *line_h ? *line_h : (int32_t)lpx_lh(parent);
    lpx_align_span(c->dl, *line_first, start, *cur_x - x, avail_w, parent->text_align);
    lpx_shift_nodes(c->dl, start, c->dl->node_count, x - *cur_x, dy);
    *cur_x = x;
    *cur_y += dy;
    *line_h = 0;
    *line_first = start;
  }
  if (h > *line_h) *line_h = h;
  *cur_x += w;
  if (*cur_x - x > *max_lw) *max_lw = *cur_x - x;
}

/* Recursively emit an inline element's children into the shared parent line. */
static void lpx_flow_inline_elem(struct lpx_ctx *c, size_t idx, int32_t x,
                                 int32_t y, int32_t avail_w, int32_t *cur_x,
                                 int32_t *cur_y, int32_t *line_h,
                                 size_t *line_first, int is_fixed,
                                 size_t link_node, int32_t *max_lw) {
  const struct capy_dom_node *nd = &c->dom->nodes[idx];
  const struct capy_style_computed *st = &c->styles->styles[idx];
  size_t ch = nd->first_child;
  if (strcmp(nd->name, "a") == 0) link_node = idx;
  *cur_x += st->margin[3] + st->padding[3];
  while (ch != CAPY_DOM_NONE && ch < c->dom->node_count) {
    const struct capy_dom_node *cn = &c->dom->nodes[ch];
    const struct capy_style_computed *cs = &c->styles->styles[ch];
    if (cn->type == CAPY_DOM_ELEMENT && strcmp(cn->name, "br") == 0) {
      lpx_align_line(c->dl, *line_first, *cur_x - x, avail_w, st->text_align);
      *cur_x = x; *cur_y += *line_h ? *line_h : (int32_t)lpx_lh(st);
      *line_h = 0; *line_first = c->dl->node_count;
    } else if (cn->type == CAPY_DOM_TEXT) {
      lpx_emit_text_wrapped(c, ch, st, c->dom->strings + cn->text_off,
                            cn->text_len, x, y, avail_w, cur_x, cur_y, line_h,
                            line_first, is_fixed, link_node, max_lw);
    } else if (cn->type == CAPY_DOM_ELEMENT && cs->display != CAPY_DISP_NONE) {
      if (!lpx_is_replaced(cn) && cs->display == CAPY_DISP_INLINE) {
        lpx_flow_inline_elem(c, ch, x, y, avail_w, cur_x, cur_y, line_h,
                             line_first, is_fixed, link_node, max_lw);
      } else {
        lpx_flow_atomic(c, ch, st, x, avail_w, cur_x, cur_y, line_h,
                        line_first, is_fixed, link_node, max_lw);
      }
    }
    ch = cn->next_sibling;
  }
  *cur_x += st->padding[1] + st->margin[1];
}

int32_t lpx_layout_node(struct lpx_ctx *c, size_t idx, int32_t x, int32_t y,
                        int32_t avail_w, int32_t *out_w, int is_fixed,
                        size_t link_node) {
  const struct capy_dom_node *nd;
  const struct capy_style_computed *st;
  int32_t box_w, pad_x, pad_y, brd_x, brd_y, content_x, content_y, content_w;
  int32_t content_h = 0, total_h, saved_z;
  struct lpx_clip saved_clip;
  struct lpx_cb saved_cb;
  size_t bg_idx, ch;
  int fixed_here;
  if (idx >= c->dom->node_count || c->depth >= (int)CAPY_DL_PX_MAX_DEPTH) return 0;
  nd = &c->dom->nodes[idx];
  st = &c->styles->styles[idx];
  if (st->display == CAPY_DISP_NONE) return 0;
  fixed_here = is_fixed || (st->position == CAPY_POS_FIXED);
  if (nd->type == CAPY_DOM_ELEMENT && strcmp(nd->name, "a") == 0) link_node = idx;
  if (nd->type == CAPY_DOM_ELEMENT && lpx_is_replaced(nd))
    return lpx_layout_replaced(c, idx, x, y, avail_w, out_w, fixed_here, link_node);
  if (nd->type == CAPY_DOM_TEXT) {
    int32_t cx = x, cy = y, lh = (int32_t)lpx_lh(st), maxw = 0;
    size_t lfn = c->dl->node_count;
    lpx_emit_text_wrapped(c, idx, st, c->dom->strings + nd->text_off,
                          nd->text_len, x, y, avail_w, &cx, &cy, &lh, &lfn,
                          fixed_here, link_node, &maxw);
    if (out_w) *out_w = maxw;
    return (cy - y) + lh;
  }

  c->depth++;
  saved_clip = c->clip; saved_cb = c->cb; saved_z = c->z_ctx;
  if (st->z_index != 0) c->z_ctx = st->z_index;
  pad_x = st->padding[1] + st->padding[3];
  pad_y = st->padding[0] + st->padding[2];
  brd_x = st->border_w[1] + st->border_w[3];
  brd_y = st->border_w[0] + st->border_w[2];
  if (st->width.unit == CAPY_LEN_PX || st->width.unit == CAPY_LEN_PCT) {
    box_w = lpx_resolve_len(st->width, avail_w, avail_w);
    if (!st->border_box) box_w += pad_x + brd_x;
  } else box_w = avail_w;
  if (st->max_width.unit == CAPY_LEN_PX || st->max_width.unit == CAPY_LEN_PCT) {
    int32_t mw = lpx_resolve_len(st->max_width, avail_w, box_w);
    if (!st->border_box) mw += pad_x + brd_x;
    if (box_w > mw) box_w = mw;
  }
  if (st->min_width.unit == CAPY_LEN_PX || st->min_width.unit == CAPY_LEN_PCT) {
    int32_t mnw = lpx_resolve_len(st->min_width, avail_w, 0);
    if (!st->border_box) mnw += pad_x + brd_x;
    if (box_w < mnw) box_w = mnw;
  }
  if (st->display != CAPY_DISP_INLINE_BLOCK && st->display != CAPY_DISP_INLINE_FLEX &&
      st->margin_auto[3] && avail_w > box_w)
    x += (avail_w - box_w) / (st->margin_auto[1] ? 2 : 1);
  if (st->position == CAPY_POS_RELATIVE) {
    if (st->left.unit == CAPY_LEN_PX) x += st->left.value / 100;
    if (st->top.unit == CAPY_LEN_PX) y += st->top.value / 100;
  }
  content_x = x + st->border_w[3] + st->padding[3];
  content_y = y + st->border_w[0] + st->padding[0];
  content_w = box_w - pad_x - brd_x;
  if (content_w < 0) content_w = 0;

  bg_idx = c->dl->node_count;
  lpx_emit_box_bg(c, idx, st, x, y, box_w, 1, fixed_here);
  if (st->overflow_hidden && (st->height.unit == CAPY_LEN_PX ||
                              st->height.unit == CAPY_LEN_PCT ||
                              st->max_height.unit == CAPY_LEN_PX ||
                              st->max_height.unit == CAPY_LEN_PCT)) {
    int32_t ch_lim = (st->height.unit == CAPY_LEN_PX ||
                      st->height.unit == CAPY_LEN_PCT)
                         ? lpx_resolve_len(st->height, c->cb.h, 0)
                         : lpx_resolve_len(st->max_height, c->cb.h, 0);
    c->clip = lpx_intersect_clip(c->clip, x, y, box_w, ch_lim + pad_y + brd_y);
  }
  if (st->position != CAPY_POS_STATIC)
    c->cb = (struct lpx_cb){x, y, box_w, st->height.unit == CAPY_LEN_PX ? (st->height.value / 100) : c->vp_h};

  if (st->display == CAPY_DISP_LIST_ITEM && !st->list_style_none) {
    struct capy_dl_px_node *bt = lpx_push_ctx(c, CAPY_DL_PX_TEXT, st->z_index);
    if (bt) {
      bt->x = content_x - 14; bt->y = content_y; bt->w = 10; bt->h = (int32_t)lpx_lh(st);
      bt->text_off = lpx_intern(c->dl, "\xE2\x80\xA2", 3u);
      bt->text_len = 3u; bt->color = st->color;
      bt->font_size = st->font_size; bt->is_fixed = fixed_here;
    }
  }
  if (st->display == CAPY_DISP_FLEX || st->display == CAPY_DISP_INLINE_FLEX) {
    content_h = lpx_layout_flex(c, idx, st, content_x, content_y, content_w,
                                fixed_here, link_node);
  } else if (st->display == CAPY_DISP_GRID) {
    content_h = lpx_layout_grid(c, idx, st, content_x, content_y, content_w,
                                fixed_here, link_node);
  } else if (st->display == CAPY_DISP_TABLE) {
    content_h = lpx_layout_table(c, idx, content_x, content_y, content_w,
                                 fixed_here, link_node);
  } else {
    int32_t cur_x = content_x, cur_y = content_y, line_h = 0, max_lw = 0;
    size_t line_first = c->dl->node_count;
    ch = nd->first_child;
    while (ch != CAPY_DOM_NONE && ch < c->dom->node_count) {
      const struct capy_dom_node *cn = &c->dom->nodes[ch];
      const struct capy_style_computed *cs = &c->styles->styles[ch];
      if (cn->type == CAPY_DOM_ELEMENT &&
          (cs->position == CAPY_POS_ABSOLUTE || cs->position == CAPY_POS_FIXED) &&
          cs->display != CAPY_DISP_NONE) {
        lpx_layout_oof(c, ch, fixed_here);
      } else if (cn->type == CAPY_DOM_ELEMENT && strcmp(cn->name, "br") == 0) {
        lpx_align_line(c->dl, line_first, cur_x - content_x, content_w, st->text_align);
        cur_x = content_x; cur_y += line_h ? line_h : (int32_t)lpx_lh(st);
        line_h = 0; line_first = c->dl->node_count;
      } else if (lpx_is_inline_like(c->dom, c->styles, ch)) {
        if (cn->type == CAPY_DOM_TEXT) {
          lpx_emit_text_wrapped(c, ch, st, c->dom->strings + cn->text_off,
                                cn->text_len, content_x, content_y, content_w,
                                &cur_x, &cur_y, &line_h, &line_first,
                                fixed_here, link_node, &max_lw);
        } else if (!lpx_is_replaced(cn) && cs->display == CAPY_DISP_INLINE) {
          lpx_flow_inline_elem(c, ch, content_x, content_y, content_w,
                               &cur_x, &cur_y, &line_h, &line_first,
                               fixed_here, link_node, &max_lw);
        } else {
          lpx_flow_atomic(c, ch, st, content_x, content_w, &cur_x, &cur_y, &line_h,
                          &line_first, fixed_here, link_node, &max_lw);
        }
      } else if (cn->type == CAPY_DOM_ELEMENT && cs->display != CAPY_DISP_NONE) {
        int32_t uw = 0;
        int32_t aw = content_w - cs->margin[1] - cs->margin[3];
        size_t start = c->dl->node_count;
        if (cur_x > content_x || line_h > 0) {
          lpx_align_line(c->dl, line_first, cur_x - content_x, content_w, st->text_align);
          cur_x = content_x; cur_y += line_h; line_h = 0; line_first = c->dl->node_count;
        }
        cur_y += cs->margin[0];
        cur_y += lpx_layout_node(c, ch, content_x + cs->margin[3], cur_y,
                                 aw, &uw, fixed_here, link_node);
        if (lpx_is_replaced(cn) && cs->margin_auto[3] && aw > uw)
          lpx_shift_nodes(c->dl, start, c->dl->node_count,
                          (aw - uw) / (cs->margin_auto[1] ? 2 : 1), 0);
        else if (!cs->margin_auto[1] && !cs->margin_auto[3] && st->align_descendants)
          lpx_align_line(c->dl, start, uw, aw, (enum capy_text_align)st->align_descendants);
        cur_y += cs->margin[2];
        line_first = c->dl->node_count;
      }
      ch = cn->next_sibling;
    }
    if (cur_x > content_x || line_h > 0) {
      lpx_align_line(c->dl, line_first, cur_x - content_x, content_w, st->text_align);
      cur_y += line_h;
    }
    content_h = cur_y - content_y;
  }

  total_h = content_h + pad_y + brd_y;
  if (st->height.unit == CAPY_LEN_PX) {
    int32_t fh = st->height.value / 100 + (st->border_box ? 0 : pad_y + brd_y);
    if (fh > total_h) total_h = fh;
  }
  if (st->min_height.unit == CAPY_LEN_PX && (st->min_height.value / 100) > total_h)
    total_h = st->min_height.value / 100;
  if (st->max_height.unit == CAPY_LEN_PX && (st->max_height.value / 100) < total_h)
    total_h = st->max_height.value / 100;
  if (bg_idx < c->dl->node_count && c->dl->nodes[bg_idx].kind == CAPY_DL_PX_RECT &&
      c->dl->nodes[bg_idx].dom_node == idx)
    c->dl->nodes[bg_idx].h = total_h;
  if (out_w) *out_w = box_w;
  c->clip = saved_clip; c->cb = saved_cb; c->z_ctx = saved_z;
  if (st->position == CAPY_POS_STICKY && !fixed_here) {
    int32_t stop = (st->top.unit == CAPY_LEN_PX) ? (st->top.value / 100) : 0;
    size_t ni;
    for (ni = bg_idx; ni < c->dl->node_count; ++ni) {
      c->dl->nodes[ni].is_sticky = 1;
      c->dl->nodes[ni].sticky_top = stop;
    }
  }
  c->depth--;
  return total_h;
}

int capy_layout_px_ex(const struct capy_dom_doc *dom,
                      const struct capy_style_tree *styles,
                      const char *base_url, int32_t viewport_w,
                      int32_t viewport_h, capy_measure_text_fn measure_fn,
                      void *measure_ctx, capy_image_size_fn img_size_fn,
                      void *img_size_ctx, struct capy_dl_px *out) {
  struct lpx_ctx ctx;
  size_t body_idx = CAPY_DOM_NONE, i;
  int32_t h;
  if (!dom || !styles || !out || viewport_w <= 0 || viewport_h <= 0) return -1;
  memset(out, 0, sizeof(*out));
  out->viewport_w = viewport_w; out->viewport_h = viewport_h;
  out->page_bg = 0xFFFFFFFFu;
  ctx.dom = dom; ctx.styles = styles; ctx.base_url = base_url;
  ctx.vp_w = viewport_w; ctx.vp_h = viewport_h;
  ctx.measure = measure_fn; ctx.measure_ctx = measure_ctx;
  ctx.img_size = img_size_fn; ctx.img_size_ctx = img_size_ctx;
  ctx.dl = out; ctx.depth = 0; ctx.z_ctx = 0;
  ctx.clip.active = 0; ctx.clip.x = 0; ctx.clip.y = 0; ctx.clip.w = 0; ctx.clip.h = 0;
  ctx.cb = (struct lpx_cb){0, 0, viewport_w, viewport_h};
  for (i = 0u; i < dom->node_count; ++i) {
    if (dom->nodes[i].type == CAPY_DOM_ELEMENT &&
        strcmp(dom->nodes[i].name, "body") == 0) { body_idx = i; break; }
  }
  if (body_idx != CAPY_DOM_NONE) {
    const struct capy_style_computed *bst = &styles->styles[body_idx];
    if (((bst->bg_color >> 24) & 0xFFu) > 0u) out->page_bg = bst->bg_color;
    if (bst->has_gradient) {
      out->has_page_gradient = 1;
      out->page_grad_c0 = bst->grad_c0; out->page_grad_c1 = bst->grad_c1;
      out->page_grad_c2 = bst->grad_c2; out->page_grad_stops = bst->grad_stops;
      out->page_grad_angle_deg = bst->grad_angle_deg;
    }
    h = lpx_layout_node(&ctx, body_idx, 0, 0, viewport_w, NULL, 0, CAPY_DOM_NONE);
  } else {
    h = lpx_layout_node(&ctx, dom->root, 0, 0, viewport_w, NULL, 0, CAPY_DOM_NONE);
  }
  out->content_height = h > viewport_h ? h : viewport_h;
  return 0;
}

int capy_layout_px(const struct capy_dom_doc *dom,
                   const struct capy_style_tree *styles, const char *base_url,
                   int32_t viewport_w, int32_t viewport_h,
                   capy_measure_text_fn measure_fn, void *measure_ctx,
                   struct capy_dl_px *out) {
  return capy_layout_px_ex(dom, styles, base_url, viewport_w, viewport_h,
                           measure_fn, measure_ctx, NULL, NULL, out);
}

size_t capy_dl_px_hit_test(const struct capy_dl_px *dl, int32_t scroll_y,
                           int32_t px, int32_t py) {
  size_t best_node = CAPY_DOM_NONE;
  int32_t best_z = -2147483647;
  size_t i;
  if (!dl) return CAPY_DOM_NONE;
  for (i = 0u; i < dl->node_count; ++i) {
    const struct capy_dl_px_node *nd = &dl->nodes[i];
    int32_t y;
    if (nd->dom_node == CAPY_DOM_NONE) continue;
    y = nd->is_fixed ? nd->y : (nd->y - scroll_y);
    if (nd->is_sticky && !nd->is_fixed && y < nd->sticky_top) y = nd->sticky_top;
    if (nd->has_clip) {
      int32_t cy = nd->is_fixed ? nd->clip_y : (nd->clip_y - scroll_y);
      if (px < nd->clip_x || px >= nd->clip_x + nd->clip_w ||
          py < cy || py >= cy + nd->clip_h) {
        continue;
      }
    }
    if (px >= nd->x && px < nd->x + nd->w && py >= y && py < y + nd->h) {
      if (nd->z_index >= best_z) {
        best_z = nd->z_index;
        best_node = nd->dom_node;
      }
    }
  }
  return best_node;
}
