/*
 * capy-browser-core: extended pixel layout helpers (split <= 900 LOC):
 * - Grid row height equalization (align-items: stretch / center / end)
 * - Content-proportional table-layout: auto column widths + row height sync
 * - Shadow DOM root lookup & <slot> light-DOM child projection
 */
#include "layout_px_internal.h"

#include <string.h>

static void lpx_finish_grid_row(struct lpx_ctx *c, size_t n, int32_t row_h) {
  size_t i;
  size_t *row_bg = c->dl->scratch[c->depth - 1].grid.row_bg;
  size_t *row_start = c->dl->scratch[c->depth - 1].grid.row_start;
  int32_t *row_hi = c->dl->scratch[c->depth - 1].grid.row_h_item;
  uint8_t *row_al = c->dl->scratch[c->depth - 1].grid.row_align;
  for (i = 0u; i < n; ++i) {
    size_t end = (i + 1u < n) ? row_start[i + 1u] : c->dl->node_count;
    if (row_al[i] == CAPY_ALIGN_STRETCH) {
      if (row_bg[i] < c->dl->node_count &&
          c->dl->nodes[row_bg[i]].kind == CAPY_DL_PX_RECT &&
          c->dl->nodes[row_bg[i]].dom_node < c->dom->node_count &&
          c->styles->styles[c->dl->nodes[row_bg[i]].dom_node].height.unit == CAPY_LEN_AUTO &&
          c->dl->nodes[row_bg[i]].h < row_h) {
        c->dl->nodes[row_bg[i]].h = row_h;
      }
    } else if (row_al[i] == CAPY_ALIGN_CENTER) {
      lpx_shift_nodes(c->dl, row_start[i], end, 0, (row_h - row_hi[i]) / 2);
    } else if (row_al[i] == CAPY_ALIGN_END) {
      lpx_shift_nodes(c->dl, row_start[i], end, 0, row_h - row_hi[i]);
    }
  }
}

int32_t lpx_layout_grid_ex(struct lpx_ctx *c, size_t idx,
                           const struct capy_style_computed *st,
                           int32_t cx, int32_t cy, int32_t cw,
                           int is_fixed, size_t link_node) {
  uint32_t ncols = st->grid_cols ? st->grid_cols : 1u, col;
  int32_t *col_w = c->dl->scratch[c->depth - 1].grid.width;
  int32_t *col_x = c->dl->scratch[c->depth - 1].grid.x;
  size_t *row_bg = c->dl->scratch[c->depth - 1].grid.row_bg;
  size_t *row_start = c->dl->scratch[c->depth - 1].grid.row_start;
  int32_t *row_hi = c->dl->scratch[c->depth - 1].grid.row_h_item;
  uint8_t *row_al = c->dl->scratch[c->depth - 1].grid.row_align;
  int32_t fixed_sum = 0, fr_sum = 0, total_gap, row_y = cy, row_h = 0;
  size_t ch = c->dom->nodes[idx].first_child, rn = 0u;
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
        size_t bg_at;
        uint32_t k;
        if (span > ncols) span = ncols;
        if (col + span > ncols) {
          lpx_finish_grid_row(c, rn, row_h);
          row_y += row_h + st->gap_y;
          row_h = 0; col = 0u; rn = 0u;
        }
        for (k = 0u; k < span; ++k)
          cell_w += col_w[col + k] + (k > 0u ? st->gap_x : 0);
        bg_at = c->dl->node_count;
        h = lpx_layout_node(c, ch, col_x[col], row_y, cell_w, &uw, is_fixed, link_node);
        if (rn < CAPY_STYLE_MAX_GRID_COLS) {
          row_start[rn] = bg_at;
          row_bg[rn] = (bg_at < c->dl->node_count &&
                        c->dl->nodes[bg_at].kind == CAPY_DL_PX_RECT &&
                        c->dl->nodes[bg_at].dom_node == ch)
                           ? bg_at
                           : c->dl->node_count;
          row_hi[rn] = h;
          row_al[rn] = (uint8_t)(cst->has_align_self ? cst->align_self : st->align_items);
          rn++;
        }
        if (h > row_h) row_h = h;
        col += span;
        if (col >= ncols) {
          lpx_finish_grid_row(c, rn, row_h);
          row_y += row_h + st->gap_y;
          row_h = 0; col = 0u; rn = 0u;
        }
      }
    }
    ch = c->dom->nodes[ch].next_sibling;
  }
  if (rn > 0u) lpx_finish_grid_row(c, rn, row_h);
  return (row_y - cy) + (col > 0u ? row_h : 0);
}

static void lpx_collect_tbl_rows(const struct capy_dom_doc *dom, size_t root,
                                 size_t rows[128], size_t *nrows) {
  size_t ch = dom->nodes[root].first_child;
  while (ch != CAPY_DOM_NONE && ch < dom->node_count && *nrows < 128u) {
    const struct capy_dom_node *cn = &dom->nodes[ch];
    if (cn->type == CAPY_DOM_ELEMENT) {
      if (strcmp(cn->name, "tr") == 0) rows[(*nrows)++] = ch;
      else if (strcmp(cn->name, "thead") == 0 || strcmp(cn->name, "tbody") == 0 ||
               strcmp(cn->name, "tfoot") == 0)
        lpx_collect_tbl_rows(dom, ch, rows, nrows);
    }
    ch = cn->next_sibling;
  }
}

int32_t lpx_layout_table_ex(struct lpx_ctx *c, size_t idx, int32_t cx,
                            int32_t cy, int32_t cw, int is_fixed,
                            size_t link_node) {
  size_t *rows = c->dl->scratch[c->depth - 1].tbl.rows;
  int32_t *col_w = c->dl->scratch[c->depth - 1].tbl.col_w;
  int32_t *col_x = c->dl->scratch[c->depth - 1].tbl.col_x;
  size_t nrows = 0u, ri, max_cols = 1u, col;
  int32_t cur_y = cy, sum_pref = 0, used_w = 0, min_c;
  lpx_collect_tbl_rows(c->dom, idx, rows, &nrows);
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
  if (max_cols > 32u) max_cols = 32u;
  for (col = 0u; col < max_cols; ++col) col_w[col] = 0;
  /* Pass 2: measure preferred intrinsic width per column (table-layout: auto). */
  for (ri = 0u; ri < nrows; ++ri) {
    size_t ch = c->dom->nodes[rows[ri]].first_child;
    col = 0u;
    while (ch != CAPY_DOM_NONE && ch < c->dom->node_count && col < max_cols) {
      const struct capy_dom_node *cn = &c->dom->nodes[ch];
      if (cn->type == CAPY_DOM_ELEMENT) {
        int32_t cs = lpx_attr_px(c->dom, cn, "colspan", 1);
        if (cs < 1) cs = 1;
        if (cs == 1) {
          int32_t pw = lpx_measure_intrinsic_w(c, ch, cw);
          if (pw < 28) pw = 28;
          if (pw > col_w[col]) col_w[col] = pw;
        }
        col += (size_t)cs;
      }
      ch = cn->next_sibling;
    }
  }
  min_c = (cw / (int32_t)max_cols < 36) ? (cw / (int32_t)max_cols) : 36;
  if (min_c < 8) min_c = 8;
  for (col = 0u; col < max_cols; ++col) {
    if (col_w[col] < min_c) col_w[col] = min_c;
    sum_pref += col_w[col];
  }
  if (sum_pref > 0 && cw > 0) {
    for (col = 0u; col < max_cols; ++col) {
      col_w[col] = (int32_t)(((int64_t)cw * col_w[col]) / sum_pref);
      if (col_w[col] < min_c) col_w[col] = min_c;
      used_w += col_w[col];
    }
    while (used_w > cw) {
      size_t widest = 0u;
      for (col = 1u; col < max_cols; ++col)
        if (col_w[col] > col_w[widest]) widest = col;
      if (col_w[widest] <= min_c) break;
      col_w[widest]--;
      used_w--;
    }
    if (used_w < cw && max_cols > 0u) col_w[max_cols - 1u] += (cw - used_w);
  } else {
    int32_t uw = cw / (int32_t)max_cols;
    for (col = 0u; col < max_cols; ++col) col_w[col] = uw;
  }
  for (col = 0u; col < max_cols; ++col)
    col_x[col] = (col == 0u) ? cx : (col_x[col - 1u] + col_w[col - 1u]);

  for (ri = 0u; ri < nrows; ++ri) {
    size_t ch = c->dom->nodes[rows[ri]].first_child;
    size_t cell_bg[32], ncells = 0u;
    int32_t row_h = 0;
    col = 0u;
    while (ch != CAPY_DOM_NONE && ch < c->dom->node_count && col < max_cols) {
      const struct capy_dom_node *cn = &c->dom->nodes[ch];
      if (cn->type == CAPY_DOM_ELEMENT) {
        int32_t cs = lpx_attr_px(c->dom, cn, "colspan", 1);
        int32_t span_w = 0, uw = 0, hh;
        size_t bg_at = c->dl->node_count, k;
        if (cs < 1) cs = 1;
        for (k = 0u; k < (size_t)cs && col + k < max_cols; ++k)
          span_w += col_w[col + k];
        hh = lpx_layout_node(c, ch, col_x[col], cur_y, span_w, &uw,
                             is_fixed, link_node);
        if (ncells < 32u && bg_at < c->dl->node_count &&
            c->dl->nodes[bg_at].kind == CAPY_DL_PX_RECT &&
            c->dl->nodes[bg_at].dom_node == ch) {
          cell_bg[ncells++] = bg_at;
        }
        if (hh > row_h) row_h = hh;
        col += (size_t)cs;
      }
      ch = cn->next_sibling;
    }
    for (col = 0u; col < ncells; ++col) {
      if (c->dl->nodes[cell_bg[col]].h < row_h)
        c->dl->nodes[cell_bg[col]].h = row_h;
    }
    cur_y += row_h;
  }
  return cur_y - cy;
}

size_t lpx_find_shadow(const struct capy_dom_doc *dom, size_t host_node) {
  size_t i;
  if (!dom) return CAPY_DOM_NONE;
  for (i = 0u; i < dom->shadow_count && i < CAPY_DOM_MAX_SHADOW_ROOTS; ++i) {
    if (dom->shadows[i].host_node == host_node &&
        dom->shadows[i].sr_node < dom->node_count)
      return dom->shadows[i].sr_node;
  }
  return CAPY_DOM_NONE;
}

int lpx_emit_slot_projection(struct lpx_ctx *c, size_t slot_idx, int32_t x,
                             int32_t y, int32_t avail_w, int32_t *cur_x,
                             int32_t *cur_y, int32_t *line_h,
                             size_t *line_first, int is_fixed,
                             size_t link_node, int32_t *max_lw) {
  const struct capy_dom_node *snd = &c->dom->nodes[slot_idx];
  size_t host = c->shadow_host, s_off = 0u, s_len = 0u, ch;
  int has_name, matched = 0;
  if (host == CAPY_DOM_NONE || host >= c->dom->node_count) return 0;
  has_name = capy_dom_find_attr(c->dom, snd, "name", &s_off, &s_len);
  c->shadow_host = CAPY_DOM_NONE;
  ch = c->dom->nodes[host].first_child;
  while (ch != CAPY_DOM_NONE && ch < c->dom->node_count) {
    const struct capy_dom_node *cn = &c->dom->nodes[ch];
    const struct capy_style_computed *cs = &c->styles->styles[ch];
    size_t c_off = 0u, c_len = 0u;
    int is_match = 0;
    int has_cslot = (cn->type == CAPY_DOM_ELEMENT) &&
                    capy_dom_find_attr(c->dom, cn, "slot", &c_off, &c_len);
    if (!has_name || s_len == 0u) {
      is_match = (!has_cslot || c_len == 0u);
    } else if (has_cslot && c_len == s_len) {
      is_match = (memcmp(c->dom->strings + c_off, c->dom->strings + s_off, s_len) == 0);
    }
    if (is_match && cs->display != CAPY_DISP_NONE) {
      matched = 1;
      if (cn->type == CAPY_DOM_TEXT) {
        lpx_emit_text_wrapped(c, ch, cs, c->dom->strings + cn->text_off,
                              cn->text_len, x, y, avail_w, cur_x, cur_y, line_h,
                              line_first, is_fixed, link_node, max_lw);
      } else if (!lpx_is_replaced(cn) && cs->display == CAPY_DISP_INLINE) {
        lpx_flow_inline_elem(c, ch, x, y, avail_w, cur_x, cur_y, line_h,
                             line_first, is_fixed, link_node, max_lw);
      } else {
        lpx_flow_atomic(c, ch, cs, x, avail_w, cur_x, cur_y, line_h,
                        line_first, is_fixed, link_node, max_lw);
      }
    }
    ch = cn->next_sibling;
  }
  c->shadow_host = host;
  return matched;
}
