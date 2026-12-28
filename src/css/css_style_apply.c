/*
 * CSS style property application & tree compute (split <= 900 LOC).
 */
#include "css_style_int.h"

#include <string.h>

static void cs_apply_decl_ex(const struct capy_style_sheet *sh,
                             struct capy_style_tree *tree,
                             struct capy_style_computed *st, const char *prop,
                             size_t plen, const char *raw_val, size_t rlen,
                             uint32_t vp_w, uint32_t vp_h) {
  char vbuf[256];
  const char *val = raw_val;
  size_t vlen = rlen;
  uint32_t col;
  struct capy_len lv;
  if (rlen >= 4u && cs_find_substr(raw_val, rlen, "var(") != NULL) {
    const char *visited[12] = {0};
    capy_cs_resolve_vars_ex(sh, tree, st, raw_val, rlen, vbuf, sizeof(vbuf), &vlen,
                       visited, 0u);
    val = vbuf;
  }
  cs_trim(&val, &vlen);
  if (vlen == 0u) return;

  if (cs_eq_ci(prop, plen, "display")) {
    if (cs_eq_ci(val, vlen, "none")) st->display = CAPY_DISP_NONE;
    else if (cs_eq_ci(val, vlen, "block")) st->display = CAPY_DISP_BLOCK;
    else if (cs_eq_ci(val, vlen, "inline")) st->display = CAPY_DISP_INLINE;
    else if (cs_eq_ci(val, vlen, "inline-block")) st->display = CAPY_DISP_INLINE_BLOCK;
    else if (cs_eq_ci(val, vlen, "flex")) st->display = CAPY_DISP_FLEX;
    else if (cs_eq_ci(val, vlen, "inline-flex")) st->display = CAPY_DISP_INLINE_FLEX;
    else if (cs_eq_ci(val, vlen, "grid")) st->display = CAPY_DISP_GRID;
    else if (cs_eq_ci(val, vlen, "table")) st->display = CAPY_DISP_TABLE;
    else if (cs_eq_ci(val, vlen, "table-row")) st->display = CAPY_DISP_TABLE_ROW;
    else if (cs_eq_ci(val, vlen, "table-cell")) st->display = CAPY_DISP_TABLE_CELL;
    else if (cs_eq_ci(val, vlen, "list-item")) st->display = CAPY_DISP_LIST_ITEM;
  } else if (cs_eq_ci(prop, plen, "position")) {
    if (cs_eq_ci(val, vlen, "relative")) st->position = CAPY_POS_RELATIVE;
    else if (cs_eq_ci(val, vlen, "absolute")) st->position = CAPY_POS_ABSOLUTE;
    else if (cs_eq_ci(val, vlen, "fixed")) st->position = CAPY_POS_FIXED;
    else if (cs_eq_ci(val, vlen, "sticky")) st->position = CAPY_POS_STICKY;
    else st->position = CAPY_POS_STATIC;
  } else if (cs_eq_ci(prop, plen, "box-sizing")) {
    st->border_box = cs_eq_ci(val, vlen, "border-box");
  } else if (cs_eq_ci(prop, plen, "visibility")) {
    st->visibility_hidden = cs_eq_ci(val, vlen, "hidden");
  } else if (cs_eq_ci(prop, plen, "overflow") ||
             cs_eq_ci(prop, plen, "overflow-x") ||
             cs_eq_ci(prop, plen, "overflow-y")) {
    st->overflow_hidden = cs_eq_ci(val, vlen, "hidden") ||
                          cs_eq_ci(val, vlen, "auto") ||
                          cs_eq_ci(val, vlen, "scroll");
  } else if (cs_eq_ci(prop, plen, "color")) {
    if (cs_eq_ci(val, vlen, "inherit") && tree) st->color = tree->cur_parent_color;
    else if (capy_style_parse_color(val, vlen, &col)) st->color = col;
  } else if (cs_eq_ci(prop, plen, "background-color")) {
    if (capy_style_parse_color(val, vlen, &col)) { st->bg_color = col; st->has_gradient = 0; }
  } else if (cs_eq_ci(prop, plen, "background-size")) {
    if (cs_find_substr(val, vlen, "cover") != NULL) st->bg_image_size = 1u;
    else if (cs_find_substr(val, vlen, "contain") != NULL) st->bg_image_size = 2u;
    else st->bg_image_size = 0u;
  } else if (cs_eq_ci(prop, plen, "background") ||
             cs_eq_ci(prop, plen, "background-image")) {
    const char *lg = cs_find_substr(val, vlen, "linear-gradient(");
    const char *up = NULL;
    size_t ulen = 0u;
    if (lg != NULL) {
      capy_cs_parse_gradient(lg, vlen - (size_t)(lg - val), st);
    } else if (capy_cs_extract_url(val, vlen, &up, &ulen)) {
      if (tree) st->bg_image_idx = capy_cs_intern_bg_url(tree, up, ulen);
      if (capy_style_parse_color(val, (size_t)(up - val), &col)) st->bg_color = col;
    } else if (capy_style_parse_color(val, vlen, &col)) {
      st->bg_color = col;
      st->has_gradient = 0;
    } else if (cs_eq_ci(val, vlen, "none")) {
      st->bg_color = 0u;
      st->bg_image_idx = 0u;
      st->has_gradient = 0;
    }
  } else if (cs_eq_ci(prop, plen, "margin")) {
    capy_cs_parse_box4(val, vlen, st->font_size, vp_w, vp_h, st->margin, st->margin_auto);
  } else if (cs_eq_ci(prop, plen, "margin-top") &&
             capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->margin[0] = capy_cs_len_to_px(lv); st->margin_auto[0] = (lv.unit == CAPY_LEN_AUTO);
  } else if (cs_eq_ci(prop, plen, "margin-right") &&
             capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->margin[1] = capy_cs_len_to_px(lv); st->margin_auto[1] = (lv.unit == CAPY_LEN_AUTO);
  } else if (cs_eq_ci(prop, plen, "margin-bottom") &&
             capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->margin[2] = capy_cs_len_to_px(lv); st->margin_auto[2] = (lv.unit == CAPY_LEN_AUTO);
  } else if (cs_eq_ci(prop, plen, "margin-left") &&
             capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->margin[3] = capy_cs_len_to_px(lv); st->margin_auto[3] = (lv.unit == CAPY_LEN_AUTO);
  } else if (cs_eq_ci(prop, plen, "padding")) {
    capy_cs_parse_box4(val, vlen, st->font_size, vp_w, vp_h, st->padding, NULL);
  } else if (cs_eq_ci(prop, plen, "padding-top") &&
             capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->padding[0] = capy_cs_len_to_px(lv);
  } else if (cs_eq_ci(prop, plen, "padding-right") &&
             capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->padding[1] = capy_cs_len_to_px(lv);
  } else if (cs_eq_ci(prop, plen, "padding-bottom") &&
             capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->padding[2] = capy_cs_len_to_px(lv);
  } else if (cs_eq_ci(prop, plen, "padding-left") &&
             capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->padding[3] = capy_cs_len_to_px(lv);
  } else if (cs_eq_ci(prop, plen, "border") ||
             cs_eq_ci(prop, plen, "border-top") ||
             cs_eq_ci(prop, plen, "border-right") ||
             cs_eq_ci(prop, plen, "border-bottom") ||
             cs_eq_ci(prop, plen, "border-left")) {
    int side = -1;
    if (plen == 10u) side = 0;
    else if (plen == 12u) side = 1;
    else if (plen == 13u) side = 2;
    else if (plen == 11u) side = 3;
    if (cs_eq_ci(val, vlen, "none") || cs_eq_ci(val, vlen, "hidden") ||
        cs_eq_ci(val, vlen, "0")) {
      int k;
      for (k = 0; k < 4; ++k) if (side < 0 || side == k) st->border_w[k] = 0;
      if (side < 0) st->border_none = 1u;
    } else {
      const char *tp[16];
      size_t tl[16], n = capy_cs_split_tokens(val, vlen, tp, tl), i;
      int32_t bw = 1;
      uint32_t bc = 0u;
      int has_col = 0, has_none = 0;
      for (i = 0u; i < n; ++i) {
        if (cs_eq_ci(tp[i], tl[i], "none") || cs_eq_ci(tp[i], tl[i], "hidden")) { has_none = 1; bw = 0; }
        else if (capy_cs_parse_len(tp[i], tl[i], st->font_size, vp_w, vp_h, &lv)) bw = capy_cs_len_to_px(lv);
        else if (capy_style_parse_color(tp[i], tl[i], &col)) { bc = col; has_col = 1; }
      }
      if (has_none || bw <= 0) { if (side < 0) st->border_none = 1u; bw = 0; }
      else if (side < 0) st->border_none = 0u;
      for (i = 0u; i < 4u; ++i) {
        if (side < 0 || side == (int)i) {
          st->border_w[i] = bw;
          if (has_col) { st->border_color[i] = bc; st->border_color_set = 1u; }
        }
      }
    }
  } else if (cs_eq_ci(prop, plen, "border-style")) {
    if (cs_eq_ci(val, vlen, "none") || cs_eq_ci(val, vlen, "hidden")) {
      int k; for (k = 0; k < 4; ++k) st->border_w[k] = 0;
      st->border_none = 1u;
    } else st->border_none = 0u;
  } else if (cs_eq_ci(prop, plen, "border-width") &&
             capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    int32_t bw = capy_cs_len_to_px(lv);
    int k; for (k = 0; k < 4; ++k) st->border_w[k] = bw > 0 ? bw : 0;
    st->border_none = (bw <= 0) ? 1u : 0u;
  } else if (cs_eq_ci(prop, plen, "border-color")) {
    const char *tp[16];
    size_t tl[16], n = capy_cs_split_tokens(val, vlen, tp, tl);
    uint32_t c0 = 0u, c1 = 0u, c2 = 0u, c3 = 0u;
    if (n >= 1u && capy_style_parse_color(tp[0], tl[0], &c0)) {
      c1 = c2 = c3 = c0;
      if (n >= 2u && capy_style_parse_color(tp[1], tl[1], &c1)) c3 = c1;
      if (n >= 3u) (void)capy_style_parse_color(tp[2], tl[2], &c2);
      if (n >= 4u) (void)capy_style_parse_color(tp[3], tl[3], &c3);
      st->border_color[0] = c0; st->border_color[1] = c1;
      st->border_color[2] = c2; st->border_color[3] = c3;
      st->border_color_set = 1u;
    }
  } else if (cs_eq_ci(prop, plen, "border-radius")) {
    if (capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
      if (lv.unit == CAPY_LEN_PCT) {
        st->border_radius_pct = lv.value > 0 ? lv.value : 0;
        st->border_radius = 0;
      } else {
        int32_t r = capy_cs_len_to_px(lv);
        st->border_radius_pct = 0;
        st->border_radius = r > 0 ? r : 0;
      }
    }
  } else if (cs_eq_ci(prop, plen, "float")) {
    if (cs_eq_ci(val, vlen, "left")) st->float_dir = 1u;
    else if (cs_eq_ci(val, vlen, "right")) st->float_dir = 2u;
    else st->float_dir = 0u;
  } else if (cs_eq_ci(prop, plen, "box-shadow")) {
    if (cs_eq_ci(val, vlen, "none")) {
      st->has_shadow = 0;
    } else {
      const char *tp[16];
      size_t tl[16], n = capy_cs_split_tokens(val, vlen, tp, tl), i;
      int li = 0;
      st->has_shadow = 1;
      st->shadow_x = 0; st->shadow_y = 4; st->shadow_blur = 10;
      st->shadow_color = 0x18000000u;
      for (i = 0u; i < n; ++i) {
        if (capy_style_parse_color(tp[i], tl[i], &col)) st->shadow_color = col;
        else if (capy_cs_parse_len(tp[i], tl[i], st->font_size, vp_w, vp_h, &lv)) {
          if (li == 0) st->shadow_x = capy_cs_len_to_px(lv);
          else if (li == 1) st->shadow_y = capy_cs_len_to_px(lv);
          else if (li == 2) st->shadow_blur = capy_cs_len_to_px(lv);
          li++;
        }
      }
    }
  } else if (cs_eq_ci(prop, plen, "opacity")) {
    size_t p = 0u;
    int32_t v = 100;
    if (cs_parse_fp100(val, vlen, &p, &v)) {
      if (v < 0) v = 0;
      if (v > 100) v = 100;
      st->opacity = (uint8_t)((v * 255 + 50) / 100);
    }
  } else if (cs_eq_ci(prop, plen, "width")) {
    (void)capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->width);
  } else if (cs_eq_ci(prop, plen, "height")) {
    (void)capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->height);
  } else if (cs_eq_ci(prop, plen, "min-width")) {
    (void)capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->min_width);
  } else if (cs_eq_ci(prop, plen, "max-width")) {
    (void)capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->max_width);
  } else if (cs_eq_ci(prop, plen, "min-height")) {
    (void)capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->min_height);
  } else if (cs_eq_ci(prop, plen, "max-height")) {
    (void)capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->max_height);
  } else if (cs_eq_ci(prop, plen, "inset")) {
    const char *tp[16];
    size_t tl[16], n = capy_cs_split_tokens(val, vlen, tp, tl);
    if (n == 1u && capy_cs_parse_len(tp[0], tl[0], st->font_size, vp_w, vp_h, &lv)) {
      st->top = st->right = st->bottom = st->left = lv;
    } else if (n == 2u) {
      if (capy_cs_parse_len(tp[0], tl[0], st->font_size, vp_w, vp_h, &lv)) st->top = st->bottom = lv;
      if (capy_cs_parse_len(tp[1], tl[1], st->font_size, vp_w, vp_h, &lv)) st->right = st->left = lv;
    } else if (n >= 4u) {
      (void)capy_cs_parse_len(tp[0], tl[0], st->font_size, vp_w, vp_h, &st->top);
      (void)capy_cs_parse_len(tp[1], tl[1], st->font_size, vp_w, vp_h, &st->right);
      (void)capy_cs_parse_len(tp[2], tl[2], st->font_size, vp_w, vp_h, &st->bottom);
      (void)capy_cs_parse_len(tp[3], tl[3], st->font_size, vp_w, vp_h, &st->left);
    }
  } else if (cs_eq_ci(prop, plen, "top")) {
    (void)capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->top);
  } else if (cs_eq_ci(prop, plen, "right")) {
    (void)capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->right);
  } else if (cs_eq_ci(prop, plen, "bottom")) {
    (void)capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->bottom);
  } else if (cs_eq_ci(prop, plen, "left")) {
    (void)capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->left);
  } else if (cs_eq_ci(prop, plen, "flex-direction")) {
    st->flex_dir = (cs_eq_ci(val, vlen, "column") || cs_eq_ci(val, vlen, "column-reverse"))
                       ? CAPY_FLEX_COLUMN
                       : CAPY_FLEX_ROW;
    st->flex_reverse = cs_eq_ci(val, vlen, "row-reverse") ||
                       cs_eq_ci(val, vlen, "column-reverse");
  } else if (cs_eq_ci(prop, plen, "flex-wrap")) {
    st->flex_wrap = cs_eq_ci(val, vlen, "wrap");
  } else if (cs_eq_ci(prop, plen, "justify-content")) {
    if (cs_eq_ci(val, vlen, "center")) st->justify_content = CAPY_JUST_CENTER;
    else if (cs_eq_ci(val, vlen, "flex-end") || cs_eq_ci(val, vlen, "end") ||
             cs_eq_ci(val, vlen, "right"))
      st->justify_content = CAPY_JUST_END;
    else if (cs_eq_ci(val, vlen, "space-between")) st->justify_content = CAPY_JUST_SPACE_BETWEEN;
    else if (cs_eq_ci(val, vlen, "space-around")) st->justify_content = CAPY_JUST_SPACE_AROUND;
    else if (cs_eq_ci(val, vlen, "space-evenly")) st->justify_content = CAPY_JUST_SPACE_EVENLY;
    else st->justify_content = CAPY_JUST_START;
  } else if (cs_eq_ci(prop, plen, "align-items")) {
    if (cs_eq_ci(val, vlen, "center")) st->align_items = CAPY_ALIGN_CENTER;
    else if (cs_eq_ci(val, vlen, "flex-start") || cs_eq_ci(val, vlen, "start"))
      st->align_items = CAPY_ALIGN_START;
    else if (cs_eq_ci(val, vlen, "flex-end") || cs_eq_ci(val, vlen, "end"))
      st->align_items = CAPY_ALIGN_END;
    else st->align_items = CAPY_ALIGN_STRETCH;
  } else if (cs_eq_ci(prop, plen, "align-self")) {
    st->has_align_self = 1;
    if (cs_eq_ci(val, vlen, "center")) st->align_self = CAPY_ALIGN_CENTER;
    else if (cs_eq_ci(val, vlen, "flex-start") || cs_eq_ci(val, vlen, "start"))
      st->align_self = CAPY_ALIGN_START;
    else if (cs_eq_ci(val, vlen, "flex-end") || cs_eq_ci(val, vlen, "end"))
      st->align_self = CAPY_ALIGN_END;
    else st->align_self = CAPY_ALIGN_STRETCH;
  } else if (cs_eq_ci(prop, plen, "flex-grow")) {
    size_t p = 0u; (void)cs_parse_fp100(val, vlen, &p, &st->flex_grow);
  } else if (cs_eq_ci(prop, plen, "flex-shrink")) {
    size_t p = 0u; (void)cs_parse_fp100(val, vlen, &p, &st->flex_shrink);
  } else if (cs_eq_ci(prop, plen, "flex-basis")) {
    (void)capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &st->flex_basis);
  } else if (cs_eq_ci(prop, plen, "flex")) {
    const char *tp[16];
    size_t tl[16], n = capy_cs_split_tokens(val, vlen, tp, tl), p = 0u;
    if (n == 1u && cs_eq_ci(tp[0], tl[0], "none")) {
      st->flex_grow = 0; st->flex_shrink = 0;
    } else if (n >= 1u && cs_parse_fp100(tp[0], tl[0], &p, &st->flex_grow)) {
      if (n >= 2u) { p = 0u; (void)cs_parse_fp100(tp[1], tl[1], &p, &st->flex_shrink); }
      if (n >= 3u) (void)capy_cs_parse_len(tp[2], tl[2], st->font_size, vp_w, vp_h, &st->flex_basis);
      else { st->flex_basis.unit = CAPY_LEN_PX; st->flex_basis.value = 0; }
    }
  } else if (cs_eq_ci(prop, plen, "gap") || cs_eq_ci(prop, plen, "grid-gap")) {
    const char *tp[16];
    size_t tl[16], n = capy_cs_split_tokens(val, vlen, tp, tl);
    if (n >= 1u && capy_cs_parse_len(tp[0], tl[0], st->font_size, vp_w, vp_h, &lv)) {
      st->gap_y = st->gap_x = capy_cs_len_to_px(lv);
    }
    if (n >= 2u && capy_cs_parse_len(tp[1], tl[1], st->font_size, vp_w, vp_h, &lv)) {
      st->gap_x = capy_cs_len_to_px(lv);
    }
  } else if (cs_eq_ci(prop, plen, "column-gap") &&
             capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->gap_x = capy_cs_len_to_px(lv);
  } else if (cs_eq_ci(prop, plen, "row-gap") &&
             capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
    st->gap_y = capy_cs_len_to_px(lv);
  } else if (cs_eq_ci(prop, plen, "grid-column")) {
    const char *sp = cs_find_substr(val, vlen, "span");
    if (sp) {
      size_t p = (size_t)(sp - val) + 4u;
      int32_t sn = 1;
      if (cs_parse_int(val, vlen, &p, &sn) && sn > 0)
        st->grid_col_span = (uint32_t)sn;
    }
  } else if (cs_eq_ci(prop, plen, "grid-template-columns")) {
    const char *tp[16];
    size_t tl[16], n = capy_cs_split_tokens(val, vlen, tp, tl), i;
    st->grid_cols = 0u;
    st->grid_auto_min_px = 0u;
    for (i = 0u; i < n && st->grid_cols < CAPY_STYLE_MAX_GRID_COLS; ++i) {
      if (tl[i] > 8u && cs_eq_ci(tp[i], 7u, "repeat(")) {
        size_t p = 7u;
        int32_t rep = 1;
        while (p < tl[i] && cs_is_space(tp[i][p])) p++;
        if (p + 9u <= tl[i] && (cs_eq_ci(tp[i] + p, 9u, "auto-fill") ||
                                cs_eq_ci(tp[i] + p, 8u, "auto-fit"))) {
          const char *mm = cs_find_substr(tp[i] + p, tl[i] - p, "minmax(");
          if (mm) {
            size_t mp = 7u;
            int32_t mpx = 0;
            if (cs_parse_int(mm, (size_t)((tp[i] + tl[i]) - mm), &mp, &mpx) && mpx > 0)
              st->grid_auto_min_px = (uint32_t)mpx;
          }
          if (st->grid_auto_min_px == 0u) st->grid_auto_min_px = 200u;
        } else if (cs_parse_int(tp[i], tl[i], &p, &rep) && rep > 0) {
          struct capy_len col_l = {CAPY_LEN_FR, 100};
          const char *mm;
          while (p < tl[i] && (cs_is_space(tp[i][p]) || tp[i][p] == ',')) p++;
          mm = (p < tl[i]) ? cs_find_substr(tp[i] + p, tl[i] - p, "minmax(") : NULL;
          if (mm) {
            const char *cma = cs_find_substr(mm + 7u, (size_t)((tp[i] + tl[i]) - (mm + 7u)), ",");
            if (cma) {
              size_t rlen = (size_t)((tp[i] + tl[i]) - (cma + 1u));
              while (rlen > 0u && (cs_is_space(cma[rlen]) || cma[rlen] == ')')) rlen--;
              (void)capy_cs_parse_len(cma + 1u, rlen, st->font_size, vp_w, vp_h, &col_l);
            }
          } else if (p < tl[i]) {
            (void)capy_cs_parse_len(tp[i] + p, tl[i] - p - (tp[i][tl[i] - 1u] == ')' ? 1u : 0u),
                               st->font_size, vp_w, vp_h, &col_l);
          }
          while (rep-- > 0 && st->grid_cols < CAPY_STYLE_MAX_GRID_COLS)
            st->grid_col_def[st->grid_cols++] = col_l;
        }
      } else if (tl[i] > 8u && cs_eq_ci(tp[i], 7u, "minmax(")) {
        const char *cma = cs_find_substr(tp[i] + 7u, tl[i] - 7u, ",");
        struct capy_len col_l = {CAPY_LEN_FR, 100};
        if (cma) {
          size_t rlen = (size_t)((tp[i] + tl[i]) - (cma + 1u));
          while (rlen > 0u && (cs_is_space(cma[rlen]) || cma[rlen] == ')')) rlen--;
          (void)capy_cs_parse_len(cma + 1u, rlen, st->font_size, vp_w, vp_h, &col_l);
        }
        st->grid_col_def[st->grid_cols++] = col_l;
      } else if (capy_cs_parse_len(tp[i], tl[i], st->font_size, vp_w, vp_h, &lv)) {
        st->grid_col_def[st->grid_cols++] = lv;
      }
    }
  } else if (cs_eq_ci(prop, plen, "font-size")) {
    if (capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
      int32_t fs = capy_cs_len_to_px(lv);
      if (fs >= 8 && fs <= 72) st->font_size = (uint32_t)fs;
    } else if (cs_eq_ci(val, vlen, "small")) st->font_size = 12u;
    else if (cs_eq_ci(val, vlen, "large")) st->font_size = 18u;
    else if (cs_eq_ci(val, vlen, "x-large")) st->font_size = 24u;
  } else if (cs_eq_ci(prop, plen, "font-weight")) {
    size_t p = 0u;
    int32_t w = 400;
    if (cs_eq_ci(val, vlen, "bold") || cs_eq_ci(val, vlen, "bolder")) st->font_bold = 1;
    else if (cs_eq_ci(val, vlen, "normal") || cs_eq_ci(val, vlen, "lighter")) st->font_bold = 0;
    else if (cs_parse_int(val, vlen, &p, &w)) st->font_bold = (w >= 600);
  } else if (cs_eq_ci(prop, plen, "font-style")) {
    st->font_italic = cs_eq_ci(val, vlen, "italic") || cs_eq_ci(val, vlen, "oblique");
  } else if (cs_eq_ci(prop, plen, "font-family")) {
    st->font_mono = (cs_find_substr(val, vlen, "mono") != NULL ||
                     cs_find_substr(val, vlen, "Mono") != NULL);
  } else if (cs_eq_ci(prop, plen, "line-height")) {
    if (capy_cs_parse_len(val, vlen, st->font_size, vp_w, vp_h, &lv)) {
      int32_t px = capy_cs_len_to_px(lv);
      if (px >= 10 && px <= 96) st->line_height = (uint32_t)px;
    }
  } else if (cs_eq_ci(prop, plen, "text-align")) {
    if (cs_eq_ci(val, vlen, "center")) st->text_align = CAPY_TALIGN_CENTER;
    else if (cs_eq_ci(val, vlen, "right") || cs_eq_ci(val, vlen, "end"))
      st->text_align = CAPY_TALIGN_RIGHT;
    else st->text_align = CAPY_TALIGN_LEFT;
  } else if (cs_eq_ci(prop, plen, "text-decoration")) {
    if (cs_eq_ci(val, vlen, "none")) st->text_underline = 0;
    else if (cs_find_substr(val, vlen, "underline") != NULL) st->text_underline = 1;
  } else if (cs_eq_ci(prop, plen, "white-space")) {
    st->white_space_pre = cs_eq_ci(val, vlen, "pre") || cs_eq_ci(val, vlen, "pre-wrap");
    st->white_space_wrap = cs_eq_ci(val, vlen, "pre-wrap");
    st->white_space_nowrap = cs_eq_ci(val, vlen, "nowrap");
  } else if (cs_eq_ci(prop, plen, "text-overflow")) {
    st->text_overflow_ellipsis = cs_eq_ci(val, vlen, "ellipsis");
  } else if (cs_eq_ci(prop, plen, "list-style") ||
             cs_eq_ci(prop, plen, "list-style-type")) {
    st->list_style_none = (cs_find_substr(val, vlen, "none") != NULL);
  } else if (cs_eq_ci(prop, plen, "z-index")) {
    size_t p = 0u;
    (void)cs_parse_int(val, vlen, &p, &st->z_index);
  } else if (cs_eq_ci(prop, plen, "transform")) {
    capy_cs_parse_transform(val, vlen, st);
  } else if (cs_eq_ci(prop, plen, "filter")) {
    capy_cs_parse_filter(val, vlen, st);
  } else if (cs_eq_ci(prop, plen, "animation") ||
             cs_eq_ci(prop, plen, "animation-name") ||
             cs_eq_ci(prop, plen, "animation-duration") ||
             cs_eq_ci(prop, plen, "animation-delay") ||
             cs_eq_ci(prop, plen, "animation-iteration-count")) {
    capy_cs_parse_animation(prop, plen, val, vlen, st);
  }
}

void capy_cs_apply_decl_basic(const struct capy_style_sheet *sh,
                              struct capy_style_tree *tree,
                              struct capy_style_computed *st,
                              const char *prop, size_t plen,
                              const char *raw_val, size_t rlen,
                              uint32_t vp_w, uint32_t vp_h) {
  cs_apply_decl_ex(sh, tree, st, prop, plen, raw_val, rlen, vp_w, vp_h);
}

static void cs_apply_inline_tree(const struct capy_style_sheet *sheet,
                                 struct capy_style_tree *tree,
                                 struct capy_style_computed *st,
                                 const char *css_text, size_t len,
                                 uint32_t vp_w, uint32_t vp_h) {
  size_t p = 0u;
  if (!st || !css_text) return;
  while (p < len) {
    size_t ns, ne, vs, ve;
    int paren = 0;
    while (p < len && cs_is_space(css_text[p])) p++;
    if (p >= len) break;
    ns = p;
    while (p < len && css_text[p] != ':' && css_text[p] != ';') p++;
    ne = p;
    if (p >= len || css_text[p] != ':') {
      while (p < len && css_text[p] != ';') p++;
      if (p < len) p++;
      continue;
    }
    p++;
    vs = p;
    while (p < len) {
      if (css_text[p] == '(') paren++;
      else if (css_text[p] == ')' && paren > 0) paren--;
      else if (paren == 0 && css_text[p] == ';') break;
      p++;
    }
    ve = p;
    if (p < len && css_text[p] == ';') p++;
    {
      const char *np = css_text + ns, *vp = css_text + vs;
      size_t nl = ne - ns, vl = ve - vs;
      cs_trim(&np, &nl);
      cs_trim(&vp, &vl);
      if (vl >= 10u && cs_eq_ci(vp + vl - 10u, 10u, "!important")) {
        vl -= 10u;
        cs_trim(&vp, &vl);
      }
      if (nl >= 2u && np[0] == '-' && np[1] == '-' && vl > 0u)
        capy_cs_set_scoped_var(tree, np, nl, vp, vl);
      else if (nl > 0u && vl > 0u)
        cs_apply_decl_ex(sheet, tree, st, np, nl, vp, vl, vp_w, vp_h);
    }
  }
}

void capy_style_apply_inline_str(const struct capy_style_sheet *sheet,
                                 struct capy_style_computed *st,
                                 const char *css_text, size_t len,
                                 uint32_t vp_w, uint32_t vp_h) {
  cs_apply_inline_tree(sheet, NULL, st, css_text, len, vp_w, vp_h);
}

/* ---- UA defaults + tree cascade ---------------------------------------- */

static void cs_init_ua_defaults(const struct capy_dom_node *nd,
                                const struct capy_style_computed *parent,
                                struct capy_style_computed *st) {
  memset(st, 0, sizeof(*st));
  st->opacity = 255u;
  st->flex_shrink = 100;
  st->color = parent ? parent->color : 0xFF0F172Au;
  st->font_size = parent ? parent->font_size : 14u;
  st->font_bold = parent ? parent->font_bold : 0;
  st->font_italic = parent ? parent->font_italic : 0;
  st->font_mono = parent ? parent->font_mono : 0;
  st->text_align = parent ? parent->text_align : CAPY_TALIGN_LEFT;
  st->align_descendants = parent ? parent->align_descendants : CAPY_TALIGN_LEFT;
  st->white_space_pre = parent ? parent->white_space_pre : 0;
  st->white_space_wrap = parent ? parent->white_space_wrap : 0;
  st->white_space_nowrap = parent ? parent->white_space_nowrap : 0;
  st->list_style_none = parent ? parent->list_style_none : 0;
  st->visibility_hidden = parent ? parent->visibility_hidden : 0;
  st->text_underline = parent ? parent->text_underline : 0;
  st->display = CAPY_DISP_BLOCK;
  if (!nd || nd->type != CAPY_DOM_ELEMENT) return;

  {
    const char *t = nd->name;
    if (strcmp(t, "head") == 0 || strcmp(t, "title") == 0 ||
        strcmp(t, "style") == 0 || strcmp(t, "script") == 0 ||
        strcmp(t, "meta") == 0 || strcmp(t, "link") == 0 ||
        strcmp(t, "template") == 0 || strcmp(t, "noscript") == 0) {
      st->display = CAPY_DISP_NONE;
    } else if (strcmp(t, "body") == 0) {
      st->margin[0] = st->margin[1] = st->margin[2] = st->margin[3] = 8;
    } else if (strcmp(t, "h1") == 0) {
      st->font_size = 26u; st->font_bold = 1; st->margin[0] = 10; st->margin[2] = 8;
    } else if (strcmp(t, "h2") == 0) {
      st->font_size = 20u; st->font_bold = 1; st->margin[0] = 10; st->margin[2] = 6;
    } else if (strcmp(t, "h3") == 0) {
      st->font_size = 16u; st->font_bold = 1; st->margin[0] = 8; st->margin[2] = 4;
    } else if (strcmp(t, "h4") == 0 || strcmp(t, "h5") == 0 || strcmp(t, "h6") == 0) {
      st->font_size = 14u; st->font_bold = 1; st->margin[0] = 6; st->margin[2] = 4;
    } else if (strcmp(t, "p") == 0) {
      st->margin[0] = 6; st->margin[2] = 6;
    } else if (strcmp(t, "ul") == 0 || strcmp(t, "ol") == 0) {
      st->margin[0] = 6; st->margin[2] = 6; st->padding[3] = 20;
    } else if (strcmp(t, "li") == 0) {
      st->display = CAPY_DISP_LIST_ITEM; st->margin[2] = 3;
    } else if (strcmp(t, "a") == 0) {
      st->display = CAPY_DISP_INLINE;
      st->color = 0xFF0969DAu;
      st->text_underline = 1;
    } else if (strcmp(t, "span") == 0 || strcmp(t, "label") == 0 ||
               strcmp(t, "small") == 0) {
      st->display = CAPY_DISP_INLINE;
      if (strcmp(t, "small") == 0) st->font_size = 12u;
    } else if (strcmp(t, "b") == 0 || strcmp(t, "strong") == 0) {
      st->display = CAPY_DISP_INLINE; st->font_bold = 1;
    } else if (strcmp(t, "i") == 0 || strcmp(t, "em") == 0) {
      st->display = CAPY_DISP_INLINE; st->font_italic = 1;
    } else if (strcmp(t, "code") == 0) {
      st->display = CAPY_DISP_INLINE; st->font_mono = 1;
    } else if (strcmp(t, "pre") == 0) {
      st->font_mono = 1; st->white_space_pre = 1;
      st->padding[0] = st->padding[1] = st->padding[2] = st->padding[3] = 8;
      st->bg_color = 0xFFF1F5F9u; st->border_radius = 6;
    } else if (strcmp(t, "img") == 0 || strcmp(t, "svg") == 0 ||
               strcmp(t, "input") == 0 || strcmp(t, "button") == 0 ||
               strcmp(t, "canvas") == 0 || strcmp(t, "video") == 0 ||
               strcmp(t, "textarea") == 0) {
      st->display = CAPY_DISP_INLINE_BLOCK;
      if (strcmp(t, "button") == 0) {
        st->bg_color = 0xFF0F766Eu; st->color = 0xFFFFFFFFu;
        st->padding[0] = st->padding[2] = 6;
        st->padding[1] = st->padding[3] = 14;
        st->border_radius = 6;
      }
    } else if (strcmp(t, "table") == 0) {
      st->display = CAPY_DISP_TABLE;
    } else if (strcmp(t, "tr") == 0) {
      st->display = CAPY_DISP_TABLE_ROW;
    } else if (strcmp(t, "td") == 0 || strcmp(t, "th") == 0) {
      st->display = CAPY_DISP_TABLE_CELL;
      st->padding[0] = st->padding[1] = st->padding[2] = st->padding[3] = 6;
      if (strcmp(t, "th") == 0) st->font_bold = 1;
    } else if (strcmp(t, "center") == 0) {
      st->text_align = CAPY_TALIGN_CENTER;
      st->align_descendants = CAPY_TALIGN_CENTER;
    }
  }
}

/* HTML rendering hints precede author rules. Only legacy alignment affects
 * over-constrained block descendants; text-align alone affects line boxes. */
static void cs_alignment_hints(const struct capy_dom_doc *dom,
                               const struct capy_dom_node *nd,
                               struct capy_style_computed *st) {
  const char *name = nd->name;
  size_t off, len;
  if (strcmp(name, "table") == 0) {
    if (capy_dom_find_attr(dom, nd, "width", &off, &len)) {
      struct capy_len w;
      size_t p = 0u;
      if (cs_parse_fp100(dom->strings + off, len, &p, &w.value) && w.value > 0) {
        if (p == len) w.unit = CAPY_LEN_PX;
        else if (p + 1u == len && dom->strings[off + p] == '%') w.unit = CAPY_LEN_PCT;
        else w.unit = CAPY_LEN_AUTO;
        if (w.unit != CAPY_LEN_AUTO) st->width = w;
      }
    }
    if (capy_dom_find_attr(dom, nd, "align", &off, &len) &&
        cs_eq_ci(dom->strings + off, len, "center"))
      st->margin_auto[1] = st->margin_auto[3] = 1;
  } else if ((strcmp(name, "div") == 0 || strcmp(name, "td") == 0 ||
              strcmp(name, "th") == 0 || strcmp(name, "tr") == 0 ||
              strcmp(name, "thead") == 0 || strcmp(name, "tbody") == 0 ||
              strcmp(name, "tfoot") == 0) &&
             capy_dom_find_attr(dom, nd, "align", &off, &len)) {
    const char *val = dom->strings + off;
    if (cs_eq_ci(val, len, "center") || cs_eq_ci(val, len, "middle"))
      st->text_align = CAPY_TALIGN_CENTER;
    else if (cs_eq_ci(val, len, "right")) st->text_align = CAPY_TALIGN_RIGHT;
    else if (cs_eq_ci(val, len, "left")) st->text_align = CAPY_TALIGN_LEFT;
    else return;
    st->align_descendants = (uint8_t)st->text_align;
  }
}

struct match_entry {
  size_t rule_idx;
  uint32_t spec;
  uint32_t order;
};

static void cs_walk_compute(const struct capy_dom_doc *dom,
                            const struct capy_style_sheet *sh,
                            struct capy_style_tree *out, size_t idx,
                            size_t parent_idx) {
  const struct capy_dom_node *nd = &dom->nodes[idx];
  const struct capy_style_computed *ps =
      (parent_idx != CAPY_DOM_NONE) ? &out->styles[parent_idx] : NULL;
  struct capy_style_computed *st = &out->styles[idx];
  struct capy_style_match_hit *hits = out->hits;
  size_t var_mark = out->scoped_var_count;
  size_t child;

  out->cur_parent_color = ps ? ps->color : 0xFF0F172Au; cs_init_ua_defaults(nd, ps, st);
  if (nd->type == CAPY_DOM_ELEMENT) { size_t ho, hl; if (capy_dom_find_attr(dom, nd, "hidden", &ho, &hl) && !(hl == 11u && memcmp(dom->strings + ho, "until-found", 11u) == 0)) st->display = CAPY_DISP_NONE; cs_alignment_hints(dom, nd, st); }

  if (nd->type == CAPY_DOM_ELEMENT && sh) {
    size_t nhits = 0u, ri, i, j;
    size_t pseudo_rules[2][16];
    size_t pseudo_rcnt[2] = {0u, 0u};
    for (ri = 0u; ri < sh->rule_count; ++ri) {
      const struct capy_style_rule *r = &sh->rules[ri];
      const char *sel = sh->strings + r->sel_off;
      size_t base_len = r->sel_len;
      int pk = cs_extract_pseudo_elem(sel, r->sel_len, &base_len);
      if (pk > 0) {
        int slot = pk - 1;
        if (pseudo_rcnt[slot] < 16u &&
            cs_match_selector_state(dom, idx, sel, base_len,
                                    sh->hover_node, sh->focus_node)) {
          pseudo_rules[slot][pseudo_rcnt[slot]++] = ri;
        }
        continue;
      }
      if (cs_match_selector_state(dom, idx, sel, r->sel_len,
                                  sh->hover_node, sh->focus_node)) {
        if (nhits < CAPY_STYLE_MAX_HITS) {
          hits[nhits].rule_idx = ri;
          hits[nhits].spec = r->specificity;
          hits[nhits].order = r->order;
          nhits++;
        } else {
          /* Replace lowest-(spec, order) entry so winning rules are never dropped. */
          size_t worst = 0u;
          for (i = 1u; i < nhits; ++i) {
            if (hits[i].spec < hits[worst].spec ||
                (hits[i].spec == hits[worst].spec &&
                 hits[i].order < hits[worst].order)) {
              worst = i;
            }
          }
          if (r->specificity > hits[worst].spec ||
              (r->specificity == hits[worst].spec &&
               r->order > hits[worst].order)) {
            hits[worst].rule_idx = ri;
            hits[worst].spec = r->specificity;
            hits[worst].order = r->order;
          }
        }
      }
    }
    /* Sort ascending by (specificity, order) via simple insertion sort. */
    for (i = 1u; i < nhits; ++i) {
      struct capy_style_match_hit key = hits[i];
      j = i;
      while (j > 0u &&
             (hits[j - 1u].spec > key.spec ||
              (hits[j - 1u].spec == key.spec &&
               hits[j - 1u].order > key.order))) {
        hits[j] = hits[j - 1u];
        j--;
      }
      hits[j] = key;
    }
    /* Pass 0: scoped custom properties (--*) from winning author rules. */
    for (i = 0u; i < nhits; ++i) {
      const struct capy_style_rule *r = &sh->rules[hits[i].rule_idx];
      size_t di;
      for (di = 0u; di < r->decl_count; ++di) {
        const struct capy_style_decl *d = &sh->decls[r->decl_start + di];
        const char *np = sh->strings + d->prop_off;
        if (d->prop_len >= 2u && np[0] == '-' && np[1] == '-') {
          capy_cs_set_scoped_var(out, np, d->prop_len,
                            sh->strings + d->val_off, d->val_len);
        }
      }
    }
    /* Pass 1: normal author declarations (using this element's scoped vars). */
    for (i = 0u; i < nhits; ++i) {
      const struct capy_style_rule *r = &sh->rules[hits[i].rule_idx];
      size_t di;
      for (di = 0u; di < r->decl_count; ++di) {
        const struct capy_style_decl *d = &sh->decls[r->decl_start + di];
        const char *np = sh->strings + d->prop_off;
        if (d->prop_len >= 2u && np[0] == '-' && np[1] == '-') continue;
        if (!d->important)
          cs_apply_decl_ex(sh, out, st, np, d->prop_len,
                           sh->strings + d->val_off, d->val_len,
                           sh->viewport_w, sh->viewport_h);
      }
    }
    /* Inline style="" overrides author rules (normal) and can define --*. */
    {
      size_t off = 0u, len = 0u;
      if (capy_dom_find_attr(dom, nd, "style", &off, &len)) {
        cs_apply_inline_tree(sh, out, st, dom->strings + off, len,
                             sh->viewport_w, sh->viewport_h);
      }
    }
    /* Pass 2: !important author declarations override non-important inline. */
    for (i = 0u; i < nhits; ++i) {
      const struct capy_style_rule *r = &sh->rules[hits[i].rule_idx];
      size_t di;
      for (di = 0u; di < r->decl_count; ++di) {
        const struct capy_style_decl *d = &sh->decls[r->decl_start + di];
        const char *np = sh->strings + d->prop_off;
        if (d->prop_len >= 2u && np[0] == '-' && np[1] == '-') continue;
        if (d->important)
          cs_apply_decl_ex(sh, out, st, np, d->prop_len,
                           sh->strings + d->val_off, d->val_len,
                           sh->viewport_w, sh->viewport_h);
      }
    }
    /* Compute ::before (slot 0) and ::after (slot 1) generated content entries. */
    for (i = 0u; i < 2u; ++i) {
      if (pseudo_rcnt[i] == 0u || out->pseudo_count >= CAPY_STYLE_MAX_PSEUDO)
        continue;
      {
        struct capy_style_computed pst = *st;
        char cbuf[CAPY_STYLE_PSEUDO_CONTENT_MAX];
        size_t clen = 0u;
        int has_content = 0;
        size_t pi, di;
        pst.display = CAPY_DISP_INLINE;
        pst.bg_color = 0u;
        pst.has_gradient = 0;
        pst.border_w[0] = pst.border_w[1] = pst.border_w[2] = pst.border_w[3] = 0;
        pst.padding[0] = pst.padding[1] = pst.padding[2] = pst.padding[3] = 0;
        pst.margin[0] = pst.margin[1] = pst.margin[2] = pst.margin[3] = 0;
        pst.border_radius = 0;
        for (pi = 0u; pi < pseudo_rcnt[i]; ++pi) {
          const struct capy_style_rule *r = &sh->rules[pseudo_rules[i][pi]];
          for (di = 0u; di < r->decl_count; ++di) {
            const struct capy_style_decl *d = &sh->decls[r->decl_start + di];
            const char *np = sh->strings + d->prop_off;
            const char *vp = sh->strings + d->val_off;
            if (cs_eq_ci(np, d->prop_len, "content")) {
              has_content = capy_cs_eval_content(dom, nd, vp, d->val_len,
                                                 cbuf, sizeof(cbuf), &clen);
            } else {
              cs_apply_decl_ex(sh, out, &pst, np, d->prop_len, vp, d->val_len,
                               sh->viewport_w, sh->viewport_h);
            }
          }
        }
        if (has_content && pst.display != CAPY_DISP_NONE) {
          struct capy_style_pseudo *ps_out = &out->pseudos[out->pseudo_count++];
          memset(ps_out, 0, sizeof(*ps_out));
          ps_out->owner_node = idx;
          ps_out->is_after = (uint8_t)i;
          memcpy(ps_out->content, cbuf, clen);
          ps_out->content[clen] = '\0';
          ps_out->content_len = clen;
          ps_out->color = pst.color;
          ps_out->bg_color = pst.bg_color;
          ps_out->font_size = pst.font_size;
          ps_out->font_bold = pst.font_bold;
          ps_out->font_italic = pst.font_italic;
          memcpy(ps_out->padding, pst.padding, sizeof(ps_out->padding));
          memcpy(ps_out->margin, pst.margin, sizeof(ps_out->margin));
          memcpy(ps_out->border_w, pst.border_w, sizeof(ps_out->border_w));
          ps_out->border_color = pst.border_color[0] ? pst.border_color[0] : pst.color;
          ps_out->border_radius = pst.border_radius;
          ps_out->display = pst.display;
          ps_out->opacity = pst.opacity;
        }
      }
    }
  }

  child = nd->first_child;
  while (child != CAPY_DOM_NONE && child < dom->node_count) {
    cs_walk_compute(dom, sh, out, child, idx);
    child = dom->nodes[child].next_sibling;
  }
  out->scoped_var_count = var_mark;
}

static void cs_apply_shadow_styles(const struct capy_dom_doc *dom,
                                   const struct capy_style_sheet *sh,
                                   struct capy_style_tree *out,
                                   size_t sr_node, size_t node_idx) {
  size_t ch = dom->nodes[sr_node].first_child;
  if (dom->nodes[node_idx].type != CAPY_DOM_ELEMENT) return;
  while (ch != CAPY_DOM_NONE && ch < dom->node_count) {
    if (dom->nodes[ch].type == CAPY_DOM_ELEMENT &&
        strcmp(dom->nodes[ch].name, "style") == 0) {
      size_t tc = dom->nodes[ch].first_child;
      while (tc != CAPY_DOM_NONE && tc < dom->node_count) {
        if (dom->nodes[tc].type == CAPY_DOM_TEXT &&
            dom->nodes[tc].text_off <= dom->string_len &&
            dom->nodes[tc].text_len <= dom->string_len - dom->nodes[tc].text_off) {
          const char *css = dom->strings + dom->nodes[tc].text_off;
          size_t clen = dom->nodes[tc].text_len, p = 0u;
          while (p < clen) {
            size_t ss, se, ds, de;
            while (p < clen && cs_is_space(css[p])) p++;
            ss = p;
            while (p < clen && css[p] != '{') p++;
            se = p;
            if (p >= clen) break;
            ds = ++p;
            while (p < clen && css[p] != '}') p++;
            de = p;
            if (p < clen) p++;
            {
              const char *sp = css + ss;
              size_t sl = se - ss;
              cs_trim(&sp, &sl);
              if (sl > 0u && sp[0] != '@' &&
                  capy_style_match_selector(dom, node_idx, sp, sl)) {
                cs_apply_inline_tree(sh, out, &out->styles[node_idx],
                                     css + ds, de - ds,
                                     sh ? sh->viewport_w : 1024u,
                                     sh ? sh->viewport_h : 640u);
              }
            }
          }
        }
        tc = dom->nodes[tc].next_sibling;
      }
    }
    ch = dom->nodes[ch].next_sibling;
  }
}

static void cs_walk_shadow(const struct capy_dom_doc *dom,
                           const struct capy_style_sheet *sh,
                           struct capy_style_tree *out,
                           size_t sr_node, size_t idx, size_t parent_idx) {
  const struct capy_dom_node *nd = &dom->nodes[idx];
  const struct capy_style_computed *ps =
      (parent_idx != CAPY_DOM_NONE) ? &out->styles[parent_idx] : NULL;
  struct capy_style_computed *st = &out->styles[idx];
  size_t off = 0u, len = 0u, child;
  out->cur_parent_color = ps ? ps->color : 0xFF0F172Au; cs_init_ua_defaults(nd, ps, st);
  if (nd->type == CAPY_DOM_ELEMENT && capy_dom_find_attr(dom, nd, "hidden", &off, &len) && !(len == 11u && memcmp(dom->strings + off, "until-found", 11u) == 0)) st->display = CAPY_DISP_NONE;
  if (nd->type == CAPY_DOM_ELEMENT && strcmp(nd->name, "slot") == 0)
    st->display = CAPY_DISP_INLINE;
  if (nd->type == CAPY_DOM_ELEMENT) {
    cs_apply_shadow_styles(dom, sh, out, sr_node, idx);
    if (capy_dom_find_attr(dom, nd, "style", &off, &len)) {
      cs_apply_inline_tree(sh, out, st, dom->strings + off, len,
                           sh ? sh->viewport_w : 1024u,
                           sh ? sh->viewport_h : 640u);
    }
  }
  child = nd->first_child;
  while (child != CAPY_DOM_NONE && child < dom->node_count) {
    cs_walk_shadow(dom, sh, out, sr_node, child, idx);
    child = dom->nodes[child].next_sibling;
  }
}

int capy_style_compute(const struct capy_dom_doc *dom,
                       const struct capy_style_sheet *sheet,
                       struct capy_style_tree *out) {
  size_t si;
  if (!dom || !out) return -1;
  memset(out, 0, sizeof(*out));
  out->node_count = dom->node_count;
  if (dom->node_count > 0u) {
    cs_walk_compute(dom, sheet, out, dom->root, CAPY_DOM_NONE);
    for (si = 0u; si < dom->shadow_count && si < CAPY_DOM_MAX_SHADOW_ROOTS; ++si) {
      size_t host = dom->shadows[si].host_node;
      size_t sr = dom->shadows[si].sr_node;
      if (host < dom->node_count && sr < dom->node_count)
        cs_walk_shadow(dom, sheet, out, sr, sr, host);
    }
  }
  return 0;
}
