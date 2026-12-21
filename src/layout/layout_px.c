/*
 * capy-browser-core: pixel-coordinate CSS3 layout & display-list engine.
 * Supports Block + Inline wrapping, Box Model, Flexbox, CSS Grid, Tables,
 * relative/absolute/fixed positioning, rounded corners, gradients, shadows,
 * inline <svg>, exact-span link underlines, forms, Canvas 2D, and <video>.
 */
#include "layout_px.h"

#include <string.h>

#include "display_list.h"
#include "url_parse.h"

struct lpx_ctx {
  const struct capy_dom_doc *dom;
  const struct capy_style_tree *styles;
  const char *base_url;
  int32_t vp_w, vp_h;
  capy_measure_text_fn measure;
  void *measure_ctx;
  struct capy_dl_px *dl;
  int depth;
};

static size_t lpx_intern(struct capy_dl_px *dl, const char *s, size_t len) {
  size_t off = dl->string_len;
  if (!s || len == 0u) return off;
  if (off + len > CAPY_DL_PX_STRING_ARENA) {
    dl->truncated = 1;
    return off;
  }
  memcpy(dl->strings + off, s, len);
  dl->string_len += len;
  return off;
}

static struct capy_dl_px_node *lpx_push(struct capy_dl_px *dl,
                                        enum capy_dl_px_kind kind) {
  struct capy_dl_px_node *nd;
  if (dl->node_count >= CAPY_DL_PX_MAX_NODES) {
    dl->truncated = 1;
    return NULL;
  }
  nd = &dl->nodes[dl->node_count++];
  memset(nd, 0, sizeof(*nd));
  nd->kind = kind;
  nd->opacity = 255u;
  nd->dom_node = CAPY_DOM_NONE;
  return nd;
}

static uint32_t lpx_measure(struct lpx_ctx *c, const char *s, size_t len,
                            uint32_t fs, int bold) {
  if (len == 0u) return 0u;
  if (c->measure) return c->measure(s, len, fs, bold, c->measure_ctx);
  return (uint32_t)len * (fs >= 18u ? 10u : 7u);
}

static uint32_t lpx_lh(const struct capy_style_computed *st) {
  if (st->line_height >= 10u) return st->line_height;
  return (st->font_size ? st->font_size : 14u) + 6u;
}

static int32_t lpx_resolve_len(struct capy_len l, int32_t parent_px,
                               int32_t fallback) {
  if (l.unit == CAPY_LEN_PX) return l.value / 100;
  if (l.unit == CAPY_LEN_PCT) return (int32_t)(((int64_t)parent_px * l.value) / 10000);
  return fallback;
}

static int32_t lpx_attr_px(const struct capy_dom_doc *dom,
                           const struct capy_dom_node *nd, const char *name,
                           int32_t def_val) {
  size_t off = 0u, len = 0u, i = 0u;
  int32_t v = 0;
  int any = 0;
  if (!capy_dom_find_attr(dom, nd, name, &off, &len)) return def_val;
  while (i < len && dom->strings[off + i] == ' ') i++;
  while (i < len && dom->strings[off + i] >= '0' && dom->strings[off + i] <= '9') {
    v = v * 10 + (dom->strings[off + i] - '0');
    i++;
    any = 1;
  }
  return any ? v : def_val;
}

static size_t lpx_resolve_url(struct lpx_ctx *c, const char *raw, size_t rlen,
                              size_t *out_len) {
  char buf[2048], resolved[2048];
  struct capy_url u;
  size_t n = rlen < sizeof(buf) - 1u ? rlen : sizeof(buf) - 1u;
  *out_len = 0u;
  if (!raw || rlen == 0u) return 0u;
  memcpy(buf, raw, n);
  buf[n] = '\0';
  if (c->base_url && c->base_url[0] &&
      capy_url_parse(buf, c->base_url, &u, NULL) == CAPY_URL_OK &&
      capy_url_serialize(&u, resolved, sizeof(resolved)) > 0) {
    size_t rl = strlen(resolved);
    *out_len = rl;
    return lpx_intern(c->dl, resolved, rl);
  }
  *out_len = n;
  return lpx_intern(c->dl, buf, n);
}

static void lpx_emit_box_bg(struct capy_dl_px *dl, size_t dom_node,
                            const struct capy_style_computed *st, int32_t x,
                            int32_t y, int32_t w, int32_t h, int is_fixed) {
  int has_bg = ((st->bg_color >> 24) & 0xFFu) > 0u || st->has_gradient;
  int has_b = (st->border_w[0] > 0 || st->border_w[1] > 0 ||
               st->border_w[2] > 0 || st->border_w[3] > 0);
  if (!has_bg && !has_b && !st->has_shadow) return;
  if (w <= 0 || h <= 0) return;
  {
    struct capy_dl_px_node *rn = lpx_push(dl, CAPY_DL_PX_RECT);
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
    rn->grad_c0 = st->grad_c0;
    rn->grad_c1 = st->grad_c1;
    rn->grad_c2 = st->grad_c2;
    rn->grad_stops = st->grad_stops;
    rn->grad_angle_deg = st->grad_angle_deg;
    rn->has_shadow = st->has_shadow;
    rn->shadow_x = st->shadow_x;
    rn->shadow_y = st->shadow_y;
    rn->shadow_blur = st->shadow_blur;
    rn->shadow_color = st->shadow_color;
    rn->opacity = st->opacity;
    rn->is_fixed = is_fixed;
  }
}

static int lpx_is_replaced(const struct capy_dom_node *nd) {
  return strcmp(nd->name, "img") == 0 || strcmp(nd->name, "svg") == 0 ||
         strcmp(nd->name, "video") == 0 || strcmp(nd->name, "input") == 0 ||
         strcmp(nd->name, "button") == 0 || strcmp(nd->name, "canvas") == 0 ||
         strcmp(nd->name, "hr") == 0;
}

static int lpx_is_inline_like(const struct capy_dom_doc *dom,
                              const struct capy_style_tree *styles,
                              size_t child_idx) {
  const struct capy_dom_node *nd = &dom->nodes[child_idx];
  const struct capy_style_computed *st = &styles->styles[child_idx];
  if (nd->type == CAPY_DOM_TEXT) return 1;
  if (nd->type != CAPY_DOM_ELEMENT) return 0;
  if (st->display == CAPY_DISP_NONE) return 0;
  if (st->position == CAPY_POS_ABSOLUTE || st->position == CAPY_POS_FIXED) return 0;
  return st->display == CAPY_DISP_INLINE ||
         st->display == CAPY_DISP_INLINE_BLOCK ||
         st->display == CAPY_DISP_INLINE_FLEX;
}

static int32_t lpx_layout_node(struct lpx_ctx *c, size_t idx, int32_t x,
                               int32_t y, int32_t avail_w, int32_t *out_w,
                               int is_fixed, size_t link_node);

/* Collapse ASCII whitespace into `buf` (returns collapsed length). */
static size_t lpx_collapse_ws(const char *src, size_t slen, int pre,
                              char *buf, size_t bcap) {
  size_t i, o = 0u;
  int in_ws = 0;
  for (i = 0u; i < slen && o + 1u < bcap; ++i) {
    char ch = src[i];
    int sp = (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f');
    if (pre) {
      if (ch != '\r') buf[o++] = ch;
    } else if (sp) {
      if (!in_ws && o > 0u) { buf[o++] = ' '; in_ws = 1; }
    } else {
      buf[o++] = ch;
      in_ws = 0;
    }
  }
  while (!pre && o > 0u && buf[o - 1u] == ' ') o--;
  buf[o] = '\0';
  return o;
}

static void lpx_align_line(struct capy_dl_px *dl, size_t first_node,
                           int32_t line_w, int32_t avail_w,
                           enum capy_text_align align) {
  int32_t shift = 0;
  size_t k;
  if (avail_w <= line_w) return;
  if (align == CAPY_TALIGN_CENTER) shift = (avail_w - line_w) / 2;
  else if (align == CAPY_TALIGN_RIGHT) shift = avail_w - line_w;
  if (shift <= 0) return;
  for (k = first_node; k < dl->node_count; ++k) dl->nodes[k].x += shift;
}

static void lpx_emit_text_wrapped(struct lpx_ctx *c, size_t dom_node,
                                  const struct capy_style_computed *st,
                                  const char *raw, size_t raw_len, int32_t x,
                                  int32_t y, int32_t avail_w, int32_t *cur_x,
                                  int32_t *cur_y, int32_t *line_h_io,
                                  size_t *line_first_node, int is_fixed,
                                  size_t link_node, int32_t *max_w_io) {
  char buf[2048];
  size_t blen = lpx_collapse_ws(raw, raw_len, st->white_space_pre, buf, sizeof(buf));
  uint32_t fs = st->font_size ? st->font_size : 14u;
  int32_t lh = (int32_t)lpx_lh(st);
  size_t pos = 0u;
  if (blen == 0u) return;
  if (avail_w < 16) avail_w = 16;
  if (lh > *line_h_io) *line_h_io = lh;

  while (pos < blen) {
    size_t line_s = pos, fit_end = pos, p = pos;
    int32_t line_px = 0;
    if (st->white_space_pre) {
      while (p < blen && buf[p] != '\n') p++;
      fit_end = p;
      if (p < blen && buf[p] == '\n') p++;
      pos = p;
    } else {
      int32_t rem = (x + avail_w) - *cur_x;
      if (rem < (int32_t)fs) {
        lpx_align_line(c->dl, *line_first_node, *cur_x - x, avail_w, st->text_align);
        *cur_x = x;
        *cur_y += *line_h_io;
        *line_h_io = lh;
        *line_first_node = c->dl->node_count;
        rem = avail_w;
      }
      while (p < blen) {
        size_t ws = p, we;
        int32_t ww;
        while (p < blen && buf[p] == ' ') p++;
        we = p;
        while (we < blen && buf[we] != ' ') we++;
        ww = (int32_t)lpx_measure(c, buf + ws, we - ws, fs, st->font_bold);
        if (fit_end > line_s && line_px + ww > rem) break;
        fit_end = we;
        line_px += ww;
        p = we;
        if (line_px > rem) break;
      }
      if (fit_end == line_s) {
        /* Force at least one word onto the line. */
        while (fit_end < blen && buf[fit_end] != ' ') fit_end++;
        if (fit_end == line_s && fit_end < blen) fit_end++;
      }
      pos = fit_end;
      while (pos < blen && buf[pos] == ' ') pos++;
    }
    {
      size_t run_len = fit_end - line_s;
      while (run_len > 0u && buf[line_s + run_len - 1u] == ' ' && !st->white_space_pre)
        run_len--;
      if (run_len > 0u) {
        int32_t rw = (int32_t)lpx_measure(c, buf + line_s, run_len, fs, st->font_bold);
        struct capy_dl_px_node *tn = lpx_push(c->dl, CAPY_DL_PX_TEXT);
        if (tn) {
          tn->x = *cur_x;
          tn->y = *cur_y;
          tn->w = rw;
          tn->h = lh;
          tn->dom_node = dom_node;
          tn->text_off = lpx_intern(c->dl, buf + line_s, run_len);
          tn->text_len = run_len;
          tn->color = st->color;
          tn->font_size = fs;
          tn->font_bold = st->font_bold;
          tn->font_italic = st->font_italic;
          tn->underline = st->text_underline;
          tn->opacity = st->opacity;
          tn->is_fixed = is_fixed;
        }
        if (link_node != CAPY_DOM_NONE) {
          size_t href_off = 0u, href_len = 0u;
          if (capy_dom_find_attr(c->dom, &c->dom->nodes[link_node], "href",
                                 &href_off, &href_len)) {
            struct capy_dl_px_node *ln = lpx_push(c->dl, CAPY_DL_PX_LINK);
            if (ln) {
              ln->x = *cur_x; ln->y = *cur_y; ln->w = rw; ln->h = lh;
              ln->dom_node = link_node;
              ln->url_off = lpx_resolve_url(c, c->dom->strings + href_off,
                                            href_len, &ln->url_len);
              ln->is_fixed = is_fixed;
            }
          }
        }
        *cur_x += rw;
        if (*cur_x - x > *max_w_io) *max_w_io = *cur_x - x;
      }
      if (pos < blen) {
        lpx_align_line(c->dl, *line_first_node, *cur_x - x, avail_w, st->text_align);
        *cur_x = x;
        *cur_y += *line_h_io;
        *line_h_io = lh;
        *line_first_node = c->dl->node_count;
      }
    }
  }
  (void)y;
}

static int32_t lpx_layout_replaced(struct lpx_ctx *c, size_t idx, int32_t x,
                                   int32_t y, int32_t avail_w, int32_t *out_w,
                                   int is_fixed, size_t link_node) {
  const struct capy_dom_node *nd = &c->dom->nodes[idx];
  const struct capy_style_computed *st = &c->styles->styles[idx];
  size_t off = 0u, len = 0u;
  int32_t w = 0, h = 0;

  if (strcmp(nd->name, "hr") == 0) {
    struct capy_dl_px_node *hn = lpx_push(c->dl, CAPY_DL_PX_HR);
    w = avail_w;
    h = 12;
    if (hn) {
      hn->x = x; hn->y = y + 6; hn->w = w; hn->h = 1;
      hn->color = st->border_color[0] ? st->border_color[0] : 0xFFCBD5E1u;
      hn->is_fixed = is_fixed;
    }
    if (out_w) *out_w = w;
    return h;
  }
  if (strcmp(nd->name, "img") == 0) {
    w = lpx_resolve_len(st->width, avail_w, lpx_attr_px(c->dom, nd, "width", 120));
    h = lpx_resolve_len(st->height, avail_w, lpx_attr_px(c->dom, nd, "height", 80));
    if (w > avail_w && avail_w > 0) { h = (h * avail_w) / w; w = avail_w; }
    if (w <= 0) w = 120;
    if (h <= 0) h = 80;
    {
      struct capy_dl_px_node *in = lpx_push(c->dl, CAPY_DL_PX_IMAGE);
      if (in) {
        in->x = x; in->y = y; in->w = w; in->h = h;
        in->dom_node = idx;
        in->radius = st->border_radius;
        in->opacity = st->opacity;
        in->is_fixed = is_fixed;
        if (capy_dom_find_attr(c->dom, nd, "src", &off, &len))
          in->url_off = lpx_resolve_url(c, c->dom->strings + off, len, &in->url_len);
        if (capy_dom_find_attr(c->dom, nd, "alt", &off, &len)) {
          in->label_off = lpx_intern(c->dl, c->dom->strings + off, len);
          in->label_len = len;
        }
      }
    }
  } else if (strcmp(nd->name, "svg") == 0) {
    w = lpx_resolve_len(st->width, avail_w, lpx_attr_px(c->dom, nd, "width", 32));
    h = lpx_resolve_len(st->height, avail_w, lpx_attr_px(c->dom, nd, "height", 32));
    if (w <= 0) w = 32;
    if (h <= 0) h = 32;
    {
      struct capy_dl_px_node *sn = lpx_push(c->dl, CAPY_DL_PX_SVG);
      if (sn) {
        sn->x = x; sn->y = y; sn->w = w; sn->h = h;
        sn->dom_node = idx;
        sn->opacity = st->opacity;
        sn->is_fixed = is_fixed;
      }
    }
  } else if (strcmp(nd->name, "video") == 0) {
    w = lpx_resolve_len(st->width, avail_w, lpx_attr_px(c->dom, nd, "width", 640));
    h = lpx_resolve_len(st->height, avail_w, lpx_attr_px(c->dom, nd, "height", 360));
    if (w > avail_w && avail_w > 0) { h = (h * avail_w) / w; w = avail_w; }
    {
      struct capy_dl_px_node *vn = lpx_push(c->dl, CAPY_DL_PX_VIDEO);
      if (vn) {
        vn->x = x; vn->y = y; vn->w = w; vn->h = h;
        vn->dom_node = idx;
        vn->radius = st->border_radius ? st->border_radius : 8;
        vn->media_flags = CAPY_DL_MEDIA_CONTROLS;
        vn->is_fixed = is_fixed;
        if (capy_dom_find_attr(c->dom, nd, "src", &off, &len))
          vn->url_off = lpx_resolve_url(c, c->dom->strings + off, len, &vn->url_len);
        if (capy_dom_find_attr(c->dom, nd, "poster", &off, &len))
          vn->poster_off = lpx_resolve_url(c, c->dom->strings + off, len, &vn->poster_len);
        if (capy_dom_find_attr(c->dom, nd, "data-audio-src", &off, &len))
          vn->audio_off = lpx_resolve_url(c, c->dom->strings + off, len, &vn->audio_len);
        if (capy_dom_find_attr(c->dom, nd, "autoplay", &off, &len))
          vn->media_flags |= CAPY_DL_MEDIA_AUTOPLAY;
        if (capy_dom_find_attr(c->dom, nd, "loop", &off, &len))
          vn->media_flags |= CAPY_DL_MEDIA_LOOP;
        if (capy_dom_find_attr(c->dom, nd, "muted", &off, &len))
          vn->media_flags |= CAPY_DL_MEDIA_MUTED;
      }
    }
  } else if (strcmp(nd->name, "canvas") == 0) {
    w = lpx_resolve_len(st->width, avail_w, lpx_attr_px(c->dom, nd, "width", 300));
    h = lpx_resolve_len(st->height, avail_w, lpx_attr_px(c->dom, nd, "height", 150));
    if (w > avail_w && avail_w > 0) { h = (h * avail_w) / w; w = avail_w; }
    {
      struct capy_dl_px_node *cn = lpx_push(c->dl, CAPY_DL_PX_CANVAS);
      if (cn) {
        cn->x = x; cn->y = y; cn->w = w; cn->h = h;
        cn->dom_node = idx;
        cn->radius = st->border_radius;
        cn->border_color = st->border_color[0] ? st->border_color[0] : 0xFFCBD5E1u;
        cn->is_fixed = is_fixed;
      }
    }
  } else if (strcmp(nd->name, "input") == 0 || strcmp(nd->name, "textarea") == 0) {
    uint32_t flags = 0u;
    int is_submit = 0;
    if (capy_dom_find_attr(c->dom, nd, "type", &off, &len)) {
      const char *tp = c->dom->strings + off;
      if (len == 6u && memcmp(tp, "hidden", 6u) == 0) {
        if (out_w) *out_w = 0;
        return 0;
      }
      if (len == 8u && memcmp(tp, "password", 8u) == 0) flags |= CAPY_DL_INPUT_PASSWORD;
      else if (len == 6u && memcmp(tp, "submit", 6u) == 0) { flags |= CAPY_DL_INPUT_SUBMIT; is_submit = 1; }
      else if (len == 6u && memcmp(tp, "button", 6u) == 0) { is_submit = 1; }
      else if (len == 6u && memcmp(tp, "search", 6u) == 0) flags |= CAPY_DL_INPUT_SEARCH;
    }
    w = lpx_resolve_len(st->width, avail_w,
                        is_submit ? 96
                                  : ((st->width.unit == CAPY_LEN_AUTO &&
                                      st->flex_grow > 0 && avail_w > 240)
                                         ? avail_w
                                         : (avail_w > 240 ? 240 : avail_w)));
    h = lpx_resolve_len(st->height, avail_w, strcmp(nd->name, "textarea") == 0 ? 72 : 34);
    {
      struct capy_dl_px_node *fn = lpx_push(c->dl, is_submit ? CAPY_DL_PX_BUTTON : CAPY_DL_PX_INPUT);
      if (fn) {
        fn->x = x; fn->y = y; fn->w = w; fn->h = h;
        fn->dom_node = idx;
        fn->media_flags = flags;
        fn->color = st->bg_color ? st->bg_color : (is_submit ? 0xFF0F766Eu : 0xFFFFFFFFu);
        fn->border_color = st->border_color[0] ? st->border_color[0] : 0xFFCBD5E1u;
        fn->radius = st->border_radius ? st->border_radius : 8;
        fn->font_size = st->font_size ? st->font_size : 14u;
        fn->is_fixed = is_fixed;
        if (capy_dom_find_attr(c->dom, nd, "value", &off, &len)) {
          fn->text_off = lpx_intern(c->dl, c->dom->strings + off, len);
          fn->text_len = len;
        }
        if (capy_dom_find_attr(c->dom, nd, "placeholder", &off, &len)) {
          fn->label_off = lpx_intern(c->dl, c->dom->strings + off, len);
          fn->label_len = len;
        }
      }
    }
  } else if (strcmp(nd->name, "button") == 0) {
    char txt[128];
    size_t tlen = capy_dom_get_text(c->dom, idx, txt, sizeof(txt));
    int32_t pad_x = st->padding[1] + st->padding[3];
    int32_t pad_y = st->padding[0] + st->padding[2];
    int32_t tw = (int32_t)lpx_measure(c, txt, tlen, st->font_size, st->font_bold);
    w = lpx_resolve_len(st->width, avail_w, tw + pad_x + 12);
    h = lpx_resolve_len(st->height, avail_w, (int32_t)lpx_lh(st) + pad_y);
    if (w < 48) w = 48;
    if (h < 30) h = 30;
    {
      struct capy_dl_px_node *bn = lpx_push(c->dl, CAPY_DL_PX_BUTTON);
      if (bn) {
        bn->x = x; bn->y = y; bn->w = w; bn->h = h;
        bn->dom_node = idx;
        bn->color = st->bg_color ? st->bg_color : 0xFF0F766Eu;
        bn->border_color = st->border_color[0] ? st->border_color[0] : 0xFF0D645Du;
        bn->radius = st->border_radius ? st->border_radius : 8;
        bn->font_size = st->font_size ? st->font_size : 14u;
        bn->font_bold = st->font_bold;
        bn->text_off = lpx_intern(c->dl, txt, tlen);
        bn->text_len = tlen;
        bn->media_flags = CAPY_DL_NODE_FLAG_SUBMIT;
        bn->is_fixed = is_fixed;
      }
    }
  }
  if (link_node != CAPY_DOM_NONE && w > 0 && h > 0) {
    size_t hoff = 0u, hlen = 0u;
    if (capy_dom_find_attr(c->dom, &c->dom->nodes[link_node], "href", &hoff, &hlen)) {
      struct capy_dl_px_node *ln = lpx_push(c->dl, CAPY_DL_PX_LINK);
      if (ln) {
        ln->x = x; ln->y = y; ln->w = w; ln->h = h;
        ln->dom_node = link_node;
        ln->url_off = lpx_resolve_url(c, c->dom->strings + hoff, hlen, &ln->url_len);
        ln->is_fixed = is_fixed;
      }
    }
  }
  if (out_w) *out_w = w;
  return h;
}

static int32_t lpx_measure_intrinsic_w(struct lpx_ctx *c, size_t idx,
                                       int32_t max_w) {
  const struct capy_dom_node *nd = &c->dom->nodes[idx];
  const struct capy_style_computed *st = &c->styles->styles[idx];
  int32_t extra_x = st->padding[1] + st->padding[3] + st->border_w[1] + st->border_w[3];
  if (st->width.unit == CAPY_LEN_PX) return st->width.value / 100 + (st->border_box ? 0 : extra_x);
  if (st->width.unit == CAPY_LEN_PCT) return lpx_resolve_len(st->width, max_w, max_w);
  if (nd->type == CAPY_DOM_TEXT)
    return (int32_t)lpx_measure(c, c->dom->strings + nd->text_off, nd->text_len,
                                st->font_size, st->font_bold);
  if (lpx_is_replaced(nd)) {
    if (strcmp(nd->name, "svg") == 0) return lpx_attr_px(c->dom, nd, "width", 32);
    if (strcmp(nd->name, "img") == 0) return lpx_attr_px(c->dom, nd, "width", 120);
    if (strcmp(nd->name, "canvas") == 0) return lpx_attr_px(c->dom, nd, "width", 300);
    if (strcmp(nd->name, "video") == 0) return lpx_attr_px(c->dom, nd, "width", 640);
    if (strcmp(nd->name, "button") == 0) {
      char txt[128];
      size_t tl = capy_dom_get_text(c->dom, idx, txt, sizeof(txt));
      return (int32_t)lpx_measure(c, txt, tl, st->font_size, st->font_bold) + extra_x + 16;
    }
    return 180;
  }
  {
    char txt[256];
    size_t tl = capy_dom_get_text(c->dom, idx, txt, sizeof(txt));
    int32_t tw = (int32_t)lpx_measure(c, txt, tl, st->font_size, st->font_bold);
    int32_t tot = tw + extra_x;
    if (tot > max_w) tot = max_w;
    return tot > 0 ? tot : 0;
  }
}

static void lpx_shift_nodes(struct capy_dl_px *dl, size_t from, int32_t dx,
                            int32_t dy) {
  size_t i;
  if (dx == 0 && dy == 0) return;
  for (i = from; i < dl->node_count; ++i) {
    dl->nodes[i].x += dx;
    dl->nodes[i].y += dy;
  }
}

static int lpx_is_hidden_input(const struct capy_dom_doc *dom, size_t idx) {
  const struct capy_dom_node *nd = &dom->nodes[idx];
  size_t off = 0u, len = 0u;
  if (nd->type != CAPY_DOM_ELEMENT || strcmp(nd->name, "input") != 0) return 0;
  return capy_dom_find_attr(dom, nd, "type", &off, &len) &&
         len == 6u && memcmp(dom->strings + off, "hidden", 6u) == 0;
}

static int32_t lpx_layout_flex(struct lpx_ctx *c, size_t idx,
                               const struct capy_style_computed *st,
                               int32_t cx, int32_t cy, int32_t cw,
                               int is_fixed, size_t link_node) {
  size_t kids[64];
  size_t nkids = 0u, ch = c->dom->nodes[idx].first_child, i;
  while (ch != CAPY_DOM_NONE && ch < c->dom->node_count && nkids < 64u) {
    if (c->dom->nodes[ch].type == CAPY_DOM_ELEMENT &&
        c->styles->styles[ch].display != CAPY_DISP_NONE &&
        !lpx_is_hidden_input(c->dom, ch)) {
      kids[nkids++] = ch;
    }
    ch = c->dom->nodes[ch].next_sibling;
  }
  if (nkids == 0u) return 0;

  if (st->flex_dir == CAPY_FLEX_COLUMN) {
    int32_t yy = cy;
    for (i = 0u; i < nkids; ++i) {
      const struct capy_style_computed *kst = &c->styles->styles[kids[i]];
      int32_t mw = cw - kst->margin[1] - kst->margin[3];
      int32_t used_w = 0;
      yy += kst->margin[0];
      yy += lpx_layout_node(c, kids[i], cx + kst->margin[3], yy, mw, &used_w,
                            is_fixed, link_node);
      yy += kst->margin[2];
      if (i + 1u < nkids) yy += st->gap_y;
    }
    return yy - cy;
  }

  /* Flex ROW: compute item widths & flex-grow, then lay out & align vertically. */
  {
    int32_t item_w[64], item_h[64];
    size_t item_start[64];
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
      for (i = 0u; i < nkids; ++i) {
        const struct capy_style_computed *kst = &c->styles->styles[kids[i]];
        if (kst->flex_grow > 0)
          item_w[i] += (int32_t)(((int64_t)free_space * kst->flex_grow) / total_grow);
      }
      free_space = 0;
    } else if (!st->flex_wrap && free_space < 0 && total_base > 0) {
      /* Shrink proportionally to fit container. */
      for (i = 0u; i < nkids; ++i) {
        item_w[i] = (int32_t)(((int64_t)item_w[i] * (cw - (int32_t)gaps_w)) / total_base);
        if (item_w[i] < 16) item_w[i] = 16;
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

    {
      size_t row_s = 0u;
      for (i = 0u; i < nkids; ++i) {
        const struct capy_style_computed *kst = &c->styles->styles[kids[i]];
        int32_t used_w = 0;
        if (st->flex_wrap && i > row_s && rx + item_w[i] > cx + cw) {
          size_t k;
          for (k = row_s; k < i; ++k) {
            int32_t dy = 0;
            if (st->align_items == CAPY_ALIGN_CENTER) dy = (max_h - item_h[k]) / 2;
            else if (st->align_items == CAPY_ALIGN_END) dy = max_h - item_h[k];
            lpx_shift_nodes(c->dl, item_start[k], 0, dy);
          }
          cur_y += max_h + st->gap_y;
          max_h = 0;
          rx = cx;
          row_s = i;
        }
        item_start[i] = c->dl->node_count;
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
        lpx_shift_nodes(c->dl, item_start[i], 0, dy);
      }
      return (cur_y - cy) + max_h;
    }
  }
}

static int32_t lpx_layout_grid(struct lpx_ctx *c, size_t idx,
                               const struct capy_style_computed *st,
                               int32_t cx, int32_t cy, int32_t cw,
                               int is_fixed, size_t link_node) {
  uint32_t ncols = st->grid_cols ? st->grid_cols : 1u, col;
  int32_t col_w[CAPY_STYLE_MAX_GRID_COLS];
  int32_t col_x[CAPY_STYLE_MAX_GRID_COLS];
  int32_t fixed_sum = 0, fr_sum = 0;
  int32_t total_gap = (ncols > 1u) ? st->gap_x * (int32_t)(ncols - 1u) : 0;
  size_t ch = c->dom->nodes[idx].first_child;
  int32_t row_y = cy, row_h = 0;
  col = 0u;
  for (; col < ncols; ++col) {
    struct capy_len l = st->grid_col_def[col];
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
      int32_t fr = (st->grid_col_def[col].unit == CAPY_LEN_FR &&
                    st->grid_col_def[col].value > 0)
                       ? st->grid_col_def[col].value
                       : 100;
      col_w[col] = (int32_t)(((int64_t)(cw - fixed_sum - total_gap) * fr) / fr_sum);
    }
    col_x[col] = (col == 0u) ? cx : (col_x[col - 1u] + col_w[col - 1u] + st->gap_x);
  }
  col = 0u;
  while (ch != CAPY_DOM_NONE && ch < c->dom->node_count) {
    if (c->dom->nodes[ch].type == CAPY_DOM_ELEMENT &&
        c->styles->styles[ch].display != CAPY_DISP_NONE &&
        !lpx_is_hidden_input(c->dom, ch)) {
      int32_t uw = 0;
      int32_t h = lpx_layout_node(c, ch, col_x[col], row_y, col_w[col], &uw,
                                  is_fixed, link_node);
      if (h > row_h) row_h = h;
      col++;
      if (col >= ncols) {
        row_y += row_h + st->gap_y;
        row_h = 0;
        col = 0u;
      }
    }
    ch = c->dom->nodes[ch].next_sibling;
  }
  return (row_y - cy) + (col > 0u ? row_h : 0);
}

static int32_t lpx_layout_node(struct lpx_ctx *c, size_t idx, int32_t x,
                               int32_t y, int32_t avail_w, int32_t *out_w,
                               int is_fixed, size_t link_node) {
  const struct capy_dom_node *nd;
  const struct capy_style_computed *st;
  int32_t box_w, pad_x, pad_y, brd_x, brd_y, content_x, content_y, content_w;
  size_t bg_idx, ch;
  int32_t content_h = 0, total_h;
  int fixed_here;
  if (idx >= c->dom->node_count || c->depth >= (int)CAPY_DL_PX_MAX_DEPTH) return 0;
  nd = &c->dom->nodes[idx];
  st = &c->styles->styles[idx];
  if (st->display == CAPY_DISP_NONE) return 0;

  fixed_here = is_fixed || (st->position == CAPY_POS_FIXED);
  if (nd->type == CAPY_DOM_ELEMENT && strcmp(nd->name, "a") == 0) link_node = idx;
  if (nd->type == CAPY_DOM_ELEMENT && lpx_is_replaced(nd)) {
    return lpx_layout_replaced(c, idx, x, y, avail_w, out_w, fixed_here, link_node);
  }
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
  pad_x = st->padding[1] + st->padding[3];
  pad_y = st->padding[0] + st->padding[2];
  brd_x = st->border_w[1] + st->border_w[3];
  brd_y = st->border_w[0] + st->border_w[2];

  if (st->width.unit == CAPY_LEN_PX || st->width.unit == CAPY_LEN_PCT) {
    box_w = lpx_resolve_len(st->width, avail_w, avail_w);
    if (!st->border_box) box_w += pad_x + brd_x;
  } else {
    box_w = avail_w;
  }
  if (st->max_width.unit == CAPY_LEN_PX || st->max_width.unit == CAPY_LEN_PCT) {
    int32_t mw = lpx_resolve_len(st->max_width, avail_w, box_w);
    if (box_w > mw) box_w = mw;
  }
  if (st->min_width.unit == CAPY_LEN_PX || st->min_width.unit == CAPY_LEN_PCT) {
    int32_t mnw = lpx_resolve_len(st->min_width, avail_w, 0);
    if (box_w < mnw) box_w = mnw;
  }
  if (st->margin_auto[1] && st->margin_auto[3] && avail_w > box_w) {
    x += (avail_w - box_w) / 2;
  }
  if (st->position == CAPY_POS_RELATIVE) {
    if (st->left.unit == CAPY_LEN_PX) x += st->left.value / 100;
    if (st->top.unit == CAPY_LEN_PX) y += st->top.value / 100;
  }

  content_x = x + st->border_w[3] + st->padding[3];
  content_y = y + st->border_w[0] + st->padding[0];
  content_w = box_w - pad_x - brd_x;
  if (content_w < 0) content_w = 0;

  bg_idx = c->dl->node_count;
  lpx_emit_box_bg(c->dl, idx, st, x, y, box_w, 1, fixed_here);

  if (st->display == CAPY_DISP_LIST_ITEM && !st->list_style_none) {
    struct capy_dl_px_node *bt = lpx_push(c->dl, CAPY_DL_PX_TEXT);
    if (bt) {
      bt->x = content_x - 14; bt->y = content_y; bt->w = 10; bt->h = (int32_t)lpx_lh(st);
      bt->text_off = lpx_intern(c->dl, "\xE2\x80\xA2", 3u);
      bt->text_len = 3u;
      bt->color = st->color;
      bt->font_size = st->font_size;
      bt->is_fixed = fixed_here;
    }
  }

  if (st->display == CAPY_DISP_FLEX || st->display == CAPY_DISP_INLINE_FLEX) {
    content_h = lpx_layout_flex(c, idx, st, content_x, content_y, content_w,
                                fixed_here, link_node);
  } else if (st->display == CAPY_DISP_GRID) {
    content_h = lpx_layout_grid(c, idx, st, content_x, content_y, content_w,
                                fixed_here, link_node);
  } else if (st->display == CAPY_DISP_TABLE_ROW) {
    size_t cells[16];
    size_t ncells = 0u, ci;
    ch = nd->first_child;
    while (ch != CAPY_DOM_NONE && ch < c->dom->node_count && ncells < 16u) {
      if (c->dom->nodes[ch].type == CAPY_DOM_ELEMENT) cells[ncells++] = ch;
      ch = c->dom->nodes[ch].next_sibling;
    }
    if (ncells > 0u) {
      int32_t cw_each = content_w / (int32_t)ncells;
      for (ci = 0u; ci < ncells; ++ci) {
        int32_t uw = 0;
        int32_t hh = lpx_layout_node(c, cells[ci], content_x + (int32_t)ci * cw_each,
                                     content_y, cw_each, &uw, fixed_here, link_node);
        if (hh > content_h) content_h = hh;
      }
    }
  } else {
    /* Mixed Block + Inline flow! */
    int32_t cur_x = content_x, cur_y = content_y, line_h = 0, max_lw = 0;
    size_t line_first = c->dl->node_count;
    ch = nd->first_child;
    while (ch != CAPY_DOM_NONE && ch < c->dom->node_count) {
      const struct capy_dom_node *cn = &c->dom->nodes[ch];
      const struct capy_style_computed *cs = &c->styles->styles[ch];
      if (cn->type == CAPY_DOM_ELEMENT && strcmp(cn->name, "br") == 0) {
        lpx_align_line(c->dl, line_first, cur_x - content_x, content_w, st->text_align);
        cur_x = content_x;
        cur_y += line_h ? line_h : (int32_t)lpx_lh(st);
        line_h = 0;
        line_first = c->dl->node_count;
      } else if (lpx_is_inline_like(c->dom, c->styles, ch)) {
        if (cn->type == CAPY_DOM_TEXT) {
          lpx_emit_text_wrapped(c, ch, st, c->dom->strings + cn->text_off,
                                cn->text_len, content_x, content_y, content_w,
                                &cur_x, &cur_y, &line_h, &line_first,
                                fixed_here, link_node, &max_lw);
        } else if (lpx_is_replaced(cn)) {
          int32_t iw = 0;
          int32_t ih = lpx_layout_replaced(c, ch, cur_x, cur_y, content_w, &iw,
                                           fixed_here, link_node);
          if (cur_x > content_x && cur_x + iw > content_x + content_w) {
            lpx_shift_nodes(c->dl, c->dl->node_count - 1u,
                            content_x - cur_x, line_h ? line_h : 16);
            cur_x = content_x;
            cur_y += line_h ? line_h : 16;
            line_h = ih;
          } else {
            if (ih > line_h) line_h = ih;
          }
          cur_x += iw + 4;
          if (cur_x - content_x > max_lw) max_lw = cur_x - content_x;
        } else {
          /* Inline element (<a>, <b>, <span>, etc.): recurse inline text. */
          int32_t iw = lpx_measure_intrinsic_w(c, ch, content_w);
          int32_t used_w = 0;
          int32_t ih;
          if (cs->display == CAPY_DISP_INLINE_BLOCK &&
              cur_x > content_x && cur_x + iw > content_x + content_w) {
            lpx_align_line(c->dl, line_first, cur_x - content_x, content_w, st->text_align);
            cur_x = content_x;
            cur_y += line_h ? line_h : (int32_t)lpx_lh(st);
            line_h = 0;
            line_first = c->dl->node_count;
          }
          ih = lpx_layout_node(c, ch, cur_x, cur_y,
                               (cs->display == CAPY_DISP_INLINE_BLOCK && iw > 0)
                                   ? iw
                                   : (content_x + content_w - cur_x),
                               &used_w, fixed_here, link_node);
          if (ih > line_h) line_h = ih;
          cur_x += used_w + (cs->display == CAPY_DISP_INLINE_BLOCK ? 4 : 0);
          if (cur_x - content_x > max_lw) max_lw = cur_x - content_x;
        }
      } else if (cn->type == CAPY_DOM_ELEMENT && cs->display != CAPY_DISP_NONE) {
        if (cur_x > content_x || line_h > 0) {
          lpx_align_line(c->dl, line_first, cur_x - content_x, content_w, st->text_align);
          cur_x = content_x;
          cur_y += line_h;
          line_h = 0;
          line_first = c->dl->node_count;
        }
        {
          int32_t uw = 0;
          cur_y += cs->margin[0];
          cur_y += lpx_layout_node(c, ch, content_x + cs->margin[3], cur_y,
                                   content_w - cs->margin[1] - cs->margin[3],
                                   &uw, fixed_here, link_node);
          cur_y += cs->margin[2];
          line_first = c->dl->node_count;
        }
      }
      ch = cn->next_sibling;
    }
    if (cur_x > content_x || line_h > 0) {
      lpx_align_line(c->dl, line_first, cur_x - content_x, content_w, st->text_align);
      cur_y += line_h;
    }
    content_h = cur_y - content_y;
    if (out_w) *out_w = (st->display == CAPY_DISP_INLINE || st->display == CAPY_DISP_INLINE_BLOCK)
                            ? (max_lw + pad_x + brd_x)
                            : box_w;
  }

  total_h = content_h + pad_y + brd_y;
  if (st->height.unit == CAPY_LEN_PX) {
    int32_t fh = st->height.value / 100 + (st->border_box ? 0 : pad_y + brd_y);
    if (fh > total_h) total_h = fh;
  }
  if (st->min_height.unit == CAPY_LEN_PX) {
    int32_t mh = st->min_height.value / 100;
    if (mh > total_h) total_h = mh;
  }
  if (bg_idx < c->dl->node_count && c->dl->nodes[bg_idx].kind == CAPY_DL_PX_RECT &&
      c->dl->nodes[bg_idx].dom_node == idx) {
    c->dl->nodes[bg_idx].h = total_h;
  }
  if (out_w && (st->display != CAPY_DISP_INLINE && st->display != CAPY_DISP_INLINE_BLOCK))
    *out_w = box_w;
  c->depth--;
  return total_h;
}

int capy_layout_px(const struct capy_dom_doc *dom,
                   const struct capy_style_tree *styles, const char *base_url,
                   int32_t viewport_w, int32_t viewport_h,
                   capy_measure_text_fn measure_fn, void *measure_ctx,
                   struct capy_dl_px *out) {
  struct lpx_ctx ctx;
  size_t body_idx = CAPY_DOM_NONE, i;
  int32_t h;
  if (!dom || !styles || !out || viewport_w <= 0 || viewport_h <= 0) return -1;
  memset(out, 0, sizeof(*out));
  out->viewport_w = viewport_w;
  out->viewport_h = viewport_h;
  out->page_bg = 0xFFFFFFFFu;

  ctx.dom = dom;
  ctx.styles = styles;
  ctx.base_url = base_url;
  ctx.vp_w = viewport_w;
  ctx.vp_h = viewport_h;
  ctx.measure = measure_fn;
  ctx.measure_ctx = measure_ctx;
  ctx.dl = out;
  ctx.depth = 0;

  /* Propagate body background/gradient to full viewport canvas. */
  for (i = 0u; i < dom->node_count; ++i) {
    if (dom->nodes[i].type == CAPY_DOM_ELEMENT &&
        strcmp(dom->nodes[i].name, "body") == 0) {
      body_idx = i;
      break;
    }
  }
  if (body_idx != CAPY_DOM_NONE) {
    const struct capy_style_computed *bst = &styles->styles[body_idx];
    if (((bst->bg_color >> 24) & 0xFFu) > 0u) out->page_bg = bst->bg_color;
    if (bst->has_gradient) {
      out->has_page_gradient = 1;
      out->page_grad_c0 = bst->grad_c0;
      out->page_grad_c1 = bst->grad_c1;
      out->page_grad_c2 = bst->grad_c2;
      out->page_grad_stops = bst->grad_stops;
      out->page_grad_angle_deg = bst->grad_angle_deg;
    }
    h = lpx_layout_node(&ctx, body_idx, 0, 0, viewport_w, NULL, 0, CAPY_DOM_NONE);
  } else {
    h = lpx_layout_node(&ctx, dom->root, 0, 0, viewport_w, NULL, 0, CAPY_DOM_NONE);
  }
  out->content_height = h > viewport_h ? h : viewport_h;
  return 0;
}
