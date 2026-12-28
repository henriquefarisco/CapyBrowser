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
    rn->border_color = st->border_color_set ? st->border_color[0]
                     : (st->border_color[2] ? st->border_color[2]
                     : (st->color ? st->color : 0xFFCBD5E1u));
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

static void lpx_emit_pseudo(struct lpx_ctx *c,
                            const struct capy_style_pseudo *ps,
                            int32_t content_x, int32_t content_w,
                            int32_t *cur_x, int32_t *cur_y,
                            int32_t *line_h, int is_fixed) {
  int32_t tw, lh, pad_x, pad_y, brd_x, brd_y, box_w, box_h;
  int has_bg, has_b;
  if (!ps || ps->display == CAPY_DISP_NONE) return;
  tw = (ps->content_len > 0u)
           ? (int32_t)lpx_measure(c, ps->content, ps->content_len,
                                  ps->font_size ? ps->font_size : 14u,
                                  ps->font_bold)
           : 0;
  lh = (int32_t)((ps->font_size ? ps->font_size : 14u) * 14u / 10u);
  if (lh < 14) lh = 14;
  pad_x = ps->padding[1] + ps->padding[3];
  pad_y = ps->padding[0] + ps->padding[2];
  brd_x = ps->border_w[1] + ps->border_w[3];
  brd_y = ps->border_w[0] + ps->border_w[2];
  box_w = tw + pad_x + brd_x;
  box_h = lh + pad_y + brd_y;
  if (ps->display == CAPY_DISP_BLOCK) {
    if (*cur_x > content_x || *line_h > 0) {
      *cur_x = content_x;
      *cur_y += *line_h;
      *line_h = 0;
    }
    if (content_w > box_w) box_w = content_w;
  } else if (*cur_x > content_x && (*cur_x - content_x) + box_w > content_w) {
    *cur_x = content_x;
    *cur_y += *line_h;
    *line_h = 0;
  }
  has_bg = ((ps->bg_color >> 24) & 0xFFu) > 0u;
  has_b = (ps->border_w[0] > 0 || ps->border_w[1] > 0 ||
           ps->border_w[2] > 0 || ps->border_w[3] > 0);
  if (has_bg || has_b) {
    struct capy_dl_px_node *rn = lpx_push_ctx(c, CAPY_DL_PX_RECT, c->z_ctx);
    if (rn) {
      rn->x = *cur_x + ps->margin[3];
      rn->y = *cur_y + ps->margin[0];
      rn->w = box_w; rn->h = box_h;
      rn->dom_node = ps->owner_node;
      rn->color = ps->bg_color;
      rn->border_color = ps->border_color;
      memcpy(rn->border_w, ps->border_w, sizeof(rn->border_w));
      rn->radius = ps->border_radius;
      rn->opacity = ps->opacity ? ps->opacity : 255u;
      rn->is_fixed = is_fixed;
    }
  }
  if (ps->content_len > 0u) {
    struct capy_dl_px_node *tn = lpx_push_ctx(c, CAPY_DL_PX_TEXT, c->z_ctx);
    if (tn) {
      tn->x = *cur_x + ps->margin[3] + ps->border_w[3] + ps->padding[3];
      tn->y = *cur_y + ps->margin[0] + ps->border_w[0] + ps->padding[0];
      tn->w = tw; tn->h = lh;
      tn->dom_node = ps->owner_node;
      tn->text_off = lpx_intern(c->dl, ps->content, ps->content_len);
      tn->text_len = ps->content_len;
      tn->color = ps->color;
      tn->font_size = ps->font_size ? ps->font_size : 14u;
      tn->font_bold = ps->font_bold;
      tn->font_italic = ps->font_italic;
      tn->opacity = ps->opacity ? ps->opacity : 255u;
      tn->is_fixed = is_fixed;
    }
  }
  if (ps->display == CAPY_DISP_BLOCK) {
    *cur_y += box_h + ps->margin[0] + ps->margin[2];
    *cur_x = content_x;
    *line_h = 0;
  } else {
    *cur_x += box_w + ps->margin[3] + ps->margin[1];
    if (box_h + ps->margin[0] + ps->margin[2] > *line_h)
      *line_h = box_h + ps->margin[0] + ps->margin[2];
  }
}

static void lpx_apply_clip_range(struct capy_dl_px *dl, size_t from, size_t end,
                                 int32_t x, int32_t y, int32_t w, int32_t h) {
  size_t ni;
  for (ni = from; ni < end; ++ni) {
    struct capy_dl_px_node *dn = &dl->nodes[ni];
    struct lpx_clip cur;
    cur.active = dn->has_clip;
    cur.x = dn->clip_x; cur.y = dn->clip_y;
    cur.w = dn->clip_w; cur.h = dn->clip_h;
    cur = lpx_intersect_clip(cur, x, y, w, h);
    dn->has_clip = 1;
    dn->clip_x = cur.x; dn->clip_y = cur.y;
    dn->clip_w = cur.w; dn->clip_h = cur.h;
  }
}

static void lpx_apply_fx_range(struct capy_dl_px *dl, size_t from, size_t end,
                               const struct capy_style_computed *st) {
  size_t ni;
  if (!st->has_transform && !st->has_filter) return;
  for (ni = from; ni < end; ++ni) {
    struct capy_dl_px_node *dn = &dl->nodes[ni];
    if (st->has_transform) {
      if (!dn->has_transform) {
        dn->has_transform = 1;
        dn->tx_px = st->tx_px;
        dn->ty_px = st->ty_px;
        dn->scale_x_pct = st->scale_x_pct ? st->scale_x_pct : 100;
        dn->scale_y_pct = st->scale_y_pct ? st->scale_y_pct : 100;
        dn->rotate_deg = st->rotate_deg;
      } else {
        dn->tx_px += st->tx_px;
        dn->ty_px += st->ty_px;
        dn->rotate_deg += st->rotate_deg;
      }
    }
    if (st->has_filter && !dn->has_filter) {
      dn->has_filter = 1;
      dn->filter_blur_px = st->filter_blur_px;
      dn->filter_brightness_pct = st->filter_brightness_pct;
      dn->filter_opacity_pct = st->filter_opacity_pct;
      dn->filter_grayscale_pct = st->filter_grayscale_pct;
    }
  }
}

void lpx_layout_oof(struct lpx_ctx *c, size_t ch, int is_fixed_parent) {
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
  return lpx_layout_grid_ex(c, idx, st, cx, cy, cw, is_fixed, link_node);
}

static int32_t lpx_layout_table(struct lpx_ctx *c, size_t idx, int32_t cx,
                                int32_t cy, int32_t cw, int is_fixed,
                                size_t link_node) {
  return lpx_layout_table_ex(c, idx, cx, cy, cw, is_fixed, link_node);
}

/* Atomic inline boxes advance by the painted border box and their margins.
 * Wrapping must finish the old line without moving the newly emitted nodes. */
void lpx_flow_atomic(struct lpx_ctx *c, size_t idx,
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
  if (!parent->white_space_nowrap && (!parent->white_space_pre || parent->white_space_wrap) &&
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

static int lpx_is_dom_descendant(const struct capy_dom_doc *dom, size_t node,
                                 size_t anc) {
  size_t cur, steps = 0u;
  if (!dom || node >= dom->node_count || anc >= dom->node_count) return 0;
  cur = dom->nodes[node].parent;
  while (cur != CAPY_DOM_NONE && cur < dom->node_count && steps++ < 32u) {
    if (cur == anc) return 1;
    cur = dom->nodes[cur].parent;
  }
  return 0;
}

static void lpx_valign_line(struct lpx_ctx *c, size_t from, int32_t line_h) {
  size_t i, j, p;
  if (line_h <= 0) return;
  for (i = from; i < c->dl->node_count; ++i) {
    struct capy_dl_px_node *dn = &c->dl->nodes[i];
    int32_t dy;
    size_t anchor;
    int skip = 0;
    if (dn->kind != CAPY_DL_PX_RECT || dn->dom_node >= c->dom->node_count ||
        c->styles->styles[dn->dom_node].display != CAPY_DISP_INLINE_BLOCK)
      continue;
    anchor = dn->dom_node;
    for (p = from; p < i; ++p) {
      const struct capy_dl_px_node *dp = &c->dl->nodes[p];
      if (dp->kind == CAPY_DL_PX_RECT && dp->dom_node < c->dom->node_count &&
          c->styles->styles[dp->dom_node].display == CAPY_DISP_INLINE_BLOCK &&
          (dp->dom_node == anchor ||
           lpx_is_dom_descendant(c->dom, anchor, dp->dom_node))) {
        skip = 1;
        break;
      }
    }
    if (skip || dn->h <= 0 || dn->h >= line_h) continue;
    dy = (line_h - dn->h) / 2;
    dn->y += dy;
    for (j = i + 1u; j < c->dl->node_count; ++j) {
      struct capy_dl_px_node *dj = &c->dl->nodes[j];
      if (dj->dom_node == anchor ||
          lpx_is_dom_descendant(c->dom, dj->dom_node, anchor))
        dj->y += dy;
    }
  }
}

/* Recursively emit an inline element's children into the shared parent line. */
void lpx_flow_inline_elem(struct lpx_ctx *c, size_t idx, int32_t x,
                          int32_t y, int32_t avail_w, int32_t *cur_x,
                          int32_t *cur_y, int32_t *line_h,
                          size_t *line_first, int is_fixed,
                          size_t link_node, int32_t *max_lw) {
  const struct capy_dom_node *nd = &c->dom->nodes[idx];
  const struct capy_style_computed *st = &c->styles->styles[idx];
  const struct capy_style_pseudo *pb = capy_style_find_pseudo(c->styles, idx, 0);
  const struct capy_style_pseudo *pa = capy_style_find_pseudo(c->styles, idx, 1);
  size_t saved_sh = c->shadow_host;
  size_t sr_node = lpx_find_shadow(c->dom, idx);
  size_t ch = nd->first_child;
  size_t bg_at = c->dl->node_count;
  int32_t start_x = *cur_x, start_y = *cur_y;
  int has_box_bg = (((st->bg_color >> 24) & 0xFFu) > 0u || st->has_gradient ||
                    st->bg_image_idx > 0u || st->border_w[0] > 0 ||
                    st->border_w[1] > 0 || st->border_w[2] > 0 ||
                    st->border_w[3] > 0 || st->has_shadow);
  if (strcmp(nd->name, "a") == 0) link_node = idx;
  if (has_box_bg) lpx_emit_box_bg(c, idx, st, start_x, start_y, 1, 1, is_fixed);
  *cur_x += st->margin[3] + st->border_w[3] + st->padding[3];
  if (pb) lpx_emit_pseudo(c, pb, x, avail_w, cur_x, cur_y, line_h, is_fixed);
  if (strcmp(nd->name, "slot") == 0 && c->shadow_host != CAPY_DOM_NONE &&
      lpx_emit_slot_projection(c, idx, x, y, avail_w, cur_x, cur_y, line_h,
                               line_first, is_fixed, link_node, max_lw)) {
    if (pa) lpx_emit_pseudo(c, pa, x, avail_w, cur_x, cur_y, line_h, is_fixed);
    if (*cur_x - x > *max_lw) *max_lw = *cur_x - x;
    *cur_x += st->padding[1] + st->border_w[1] + st->margin[1];
    goto fix_inline_bg;
  }
  if (sr_node != CAPY_DOM_NONE) {
    c->shadow_host = idx;
    ch = c->dom->nodes[sr_node].first_child;
  }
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
  if (pa) lpx_emit_pseudo(c, pa, x, avail_w, cur_x, cur_y, line_h, is_fixed);
  if (*cur_x - x > *max_lw) *max_lw = *cur_x - x;
  *cur_x += st->padding[1] + st->border_w[1] + st->margin[1];
fix_inline_bg:
  if (has_box_bg && bg_at < c->dl->node_count &&
      c->dl->nodes[bg_at].kind == CAPY_DL_PX_RECT &&
      c->dl->nodes[bg_at].dom_node == idx) {
    struct capy_dl_px_node *rn = &c->dl->nodes[bg_at];
    int32_t ih = (int32_t)lpx_lh(st);
    int32_t pad_t = st->padding[0] + st->border_w[0];
    int32_t pad_b = st->padding[2] + st->border_w[2];
    int32_t bw = (*cur_x - st->margin[1]) - (start_x + st->margin[3]);
    int32_t bh = ih + pad_t + pad_b;
    if (bw < 0) bw = 0;
    rn->x = start_x + st->margin[3];
    rn->y = start_y - pad_t;
    rn->w = bw;
    rn->h = bh;
    if (*cur_y == start_y && ih > *line_h) *line_h = ih;
    if (st->border_radius_pct > 0 && bw > 0 && bh > 0) {
      int32_t md = bw < bh ? bw : bh;
      int32_t r = (int32_t)(((int64_t)md * st->border_radius_pct) / 10000);
      rn->radius = r > md / 2 ? md / 2 : (r < 0 ? 0 : r);
    }
  }
  c->shadow_host = saved_sh;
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
    int32_t eff_w = content_w, float_h = 0;
    size_t line_first = c->dl->node_count;
    size_t saved_sh = c->shadow_host;
    size_t sr_node = lpx_find_shadow(c->dom, idx);
    const struct capy_style_pseudo *pb = capy_style_find_pseudo(c->styles, idx, 0);
    const struct capy_style_pseudo *pa = capy_style_find_pseudo(c->styles, idx, 1);
    if (pb) lpx_emit_pseudo(c, pb, content_x, eff_w, &cur_x, &cur_y, &line_h, fixed_here);
    if (sr_node != CAPY_DOM_NONE) {
      c->shadow_host = idx;
      ch = c->dom->nodes[sr_node].first_child;
    } else {
      ch = nd->first_child;
    }
    while (ch != CAPY_DOM_NONE && ch < c->dom->node_count) {
      const struct capy_dom_node *cn = &c->dom->nodes[ch];
      const struct capy_style_computed *cs = &c->styles->styles[ch];
      if (cn->type == CAPY_DOM_ELEMENT &&
          (cs->position == CAPY_POS_ABSOLUTE || cs->position == CAPY_POS_FIXED) &&
          cs->display != CAPY_DISP_NONE) {
        lpx_layout_oof(c, ch, fixed_here);
      } else if (cn->type == CAPY_DOM_ELEMENT && cs->display != CAPY_DISP_NONE &&
                 cs->float_dir == 2u) {
        size_t float_start = c->dl->node_count;
        int32_t fw = lpx_measure_intrinsic_w(c, ch, eff_w), uw = 0, fh;
        if (fw <= 0 || fw > eff_w) fw = eff_w;
        fh = lpx_layout_node(c, ch, content_x + eff_w - fw - cs->margin[1],
                             cur_y + cs->margin[0], fw, &uw, fixed_here, link_node);
        if (uw > fw)
          lpx_shift_nodes(c->dl, float_start, c->dl->node_count, -(uw - fw), 0);
        fh += cs->margin[0] + cs->margin[2];
        if ((cur_y - content_y) + fh > float_h) float_h = (cur_y - content_y) + fh;
        eff_w -= (uw > fw ? uw : fw) + cs->margin[1] + cs->margin[3];
        if (eff_w < 16) eff_w = 16;
        line_first = c->dl->node_count;
      } else if (cn->type == CAPY_DOM_ELEMENT && cs->display != CAPY_DISP_NONE &&
                 cs->float_dir == 1u) {
        int32_t fw = lpx_measure_intrinsic_w(c, ch, eff_w), uw = 0, fh;
        if (fw <= 0 || fw > eff_w) fw = eff_w;
        fh = lpx_layout_node(c, ch, cur_x + cs->margin[3], cur_y + cs->margin[0],
                             fw, &uw, fixed_here, link_node);
        fh += cs->margin[0] + cs->margin[2];
        if (fh > line_h) line_h = fh;
        cur_x += (uw > fw ? uw : fw) + cs->margin[1] + cs->margin[3];
        line_first = c->dl->node_count;
      } else if (cn->type == CAPY_DOM_ELEMENT && strcmp(cn->name, "br") == 0) {
        lpx_align_line(c->dl, line_first, cur_x - content_x, eff_w, st->text_align);
        cur_x = content_x; cur_y += line_h ? line_h : (int32_t)lpx_lh(st);
        line_h = 0; line_first = c->dl->node_count;
      } else if (lpx_is_inline_like(c->dom, c->styles, ch)) {
        if (cn->type == CAPY_DOM_TEXT) {
          lpx_emit_text_wrapped(c, ch, st, c->dom->strings + cn->text_off,
                                cn->text_len, content_x, content_y, eff_w,
                                &cur_x, &cur_y, &line_h, &line_first,
                                fixed_here, link_node, &max_lw);
        } else if (!lpx_is_replaced(cn) && cs->display == CAPY_DISP_INLINE) {
          lpx_flow_inline_elem(c, ch, content_x, content_y, eff_w,
                               &cur_x, &cur_y, &line_h, &line_first,
                               fixed_here, link_node, &max_lw);
        } else {
          lpx_flow_atomic(c, ch, st, content_x, eff_w, &cur_x, &cur_y, &line_h,
                          &line_first, fixed_here, link_node, &max_lw);
        }
      } else if (cn->type == CAPY_DOM_ELEMENT && cs->display != CAPY_DISP_NONE) {
        int32_t uw = 0;
        int32_t aw = content_w - cs->margin[1] - cs->margin[3];
        size_t start = c->dl->node_count;
        if (cur_x > content_x || line_h > 0) {
          lpx_valign_line(c, line_first, line_h);
          lpx_align_line(c->dl, line_first, cur_x - content_x, eff_w, st->text_align);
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
        eff_w = content_w;
      }
      ch = cn->next_sibling;
    }
    if (pa) lpx_emit_pseudo(c, pa, content_x, eff_w, &cur_x, &cur_y, &line_h, fixed_here);
    if (cur_x > content_x || line_h > 0) {
      lpx_valign_line(c, line_first, line_h);
      lpx_align_line(c->dl, line_first, cur_x - content_x, eff_w, st->text_align);
      cur_y += line_h;
    }
    content_h = cur_y - content_y;
    if (float_h > content_h) content_h = float_h;
    c->shadow_host = saved_sh;
  }

  total_h = content_h + pad_y + brd_y;
  if (st->height.unit == CAPY_LEN_PX) {
    int32_t fh = st->height.value / 100 + (st->border_box ? 0 : pad_y + brd_y);
    if (st->overflow_hidden || fh > total_h) total_h = fh;
  }
  if (st->min_height.unit == CAPY_LEN_PX && (st->min_height.value / 100) > total_h)
    total_h = st->min_height.value / 100;
  if (st->max_height.unit == CAPY_LEN_PX && (st->max_height.value / 100) < total_h)
    total_h = st->max_height.value / 100;
  if (bg_idx < c->dl->node_count && c->dl->nodes[bg_idx].kind == CAPY_DL_PX_RECT &&
      c->dl->nodes[bg_idx].dom_node == idx) {
    c->dl->nodes[bg_idx].h = total_h;
    if (st->border_radius_pct > 0) {
      int32_t min_d = box_w < total_h ? box_w : total_h;
      int32_t r = (int32_t)(((int64_t)min_d * st->border_radius_pct) / 10000);
      if (r < 0) r = 0;
      if (r > min_d / 2) r = min_d / 2;
      c->dl->nodes[bg_idx].radius = r;
    }
  }
  if (st->overflow_hidden) {
    size_t child_start = bg_idx;
    if (child_start < c->dl->node_count &&
        c->dl->nodes[child_start].kind == CAPY_DL_PX_RECT &&
        c->dl->nodes[child_start].dom_node == idx) {
      child_start++;
    }
    lpx_apply_clip_range(c->dl, child_start, c->dl->node_count, x, y, box_w, total_h);
  }
  lpx_apply_fx_range(c->dl, bg_idx, c->dl->node_count, st);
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
  ctx.dl = out; ctx.depth = 0; ctx.z_ctx = 0; ctx.shadow_host = CAPY_DOM_NONE;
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
    int32_t x = nd->has_transform ? (nd->x + nd->tx_px) : nd->x;
    y = nd->is_fixed ? nd->y : (nd->y - scroll_y);
    if (nd->has_transform) y += nd->ty_px;
    if (nd->is_sticky && !nd->is_fixed && y < nd->sticky_top) y = nd->sticky_top;
    if (nd->has_clip) {
      int32_t cy = nd->is_fixed ? nd->clip_y : (nd->clip_y - scroll_y);
      if (px < nd->clip_x || px >= nd->clip_x + nd->clip_w ||
          py < cy || py >= cy + nd->clip_h) {
        continue;
      }
    }
    if (px >= x && px < x + nd->w && py >= y && py < y + nd->h) {
      if (nd->z_index >= best_z) {
        best_z = nd->z_index;
        best_node = nd->dom_node;
      }
    }
  }
  return best_node;
}
