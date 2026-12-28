/*
 * capy-browser-core: inline formatting, text wrapping, HTML5 image/media
 * source resolution (srcset, <picture>, <source>), and replaced elements.
 */
#include "layout_px_internal.h"

#include <string.h>

#include "display_list.h"
#include "url_parse.h"

size_t lpx_intern(struct capy_dl_px *dl, const char *s, size_t len) {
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

struct capy_dl_px_node *lpx_push_ctx(struct lpx_ctx *c,
                                     enum capy_dl_px_kind kind,
                                     int32_t z_index) {
  struct capy_dl_px *dl = c->dl;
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
  nd->z_index = z_index ? z_index : c->z_ctx;
  if (c->clip.active) {
    nd->has_clip = 1;
    nd->clip_x = c->clip.x;
    nd->clip_y = c->clip.y;
    nd->clip_w = c->clip.w;
    nd->clip_h = c->clip.h;
  }
  return nd;
}

uint32_t lpx_measure(struct lpx_ctx *c, const char *s, size_t len,
                     uint32_t fs, int bold) {
  if (len == 0u) return 0u;
  if (c->measure) return c->measure(s, len, fs, bold, c->measure_ctx);
  return (uint32_t)len * (fs >= 18u ? 10u : 7u);
}

uint32_t lpx_lh(const struct capy_style_computed *st) {
  if (st->line_height >= 10u) return st->line_height;
  return (st->font_size ? st->font_size : 14u) + 6u;
}

int32_t lpx_resolve_len(struct capy_len l, int32_t parent_px,
                        int32_t fallback) {
  if (l.unit == CAPY_LEN_PX) return l.value / 100;
  if (l.unit == CAPY_LEN_PCT) return (int32_t)(((int64_t)parent_px * l.value) / 10000);
  return fallback;
}

int32_t lpx_attr_px(const struct capy_dom_doc *dom,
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

size_t lpx_resolve_url(struct lpx_ctx *c, const char *raw, size_t rlen,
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

int lpx_is_replaced(const struct capy_dom_node *nd) {
  return strcmp(nd->name, "img") == 0 || strcmp(nd->name, "svg") == 0 ||
         strcmp(nd->name, "video") == 0 || strcmp(nd->name, "input") == 0 ||
         strcmp(nd->name, "button") == 0 || strcmp(nd->name, "canvas") == 0 ||
         strcmp(nd->name, "hr") == 0 || strcmp(nd->name, "textarea") == 0;
}

int lpx_is_hidden_input(const struct capy_dom_doc *dom, size_t idx) {
  const struct capy_dom_node *nd = &dom->nodes[idx];
  size_t off = 0u, len = 0u;
  if (nd->type != CAPY_DOM_ELEMENT) return 0;
  if (capy_dom_find_attr(dom, nd, "hidden", &off, &len) &&
      !(len == 11u && memcmp(dom->strings + off, "until-found", 11u) == 0))
    return 1;
  if (strcmp(nd->name, "input") != 0) return 0;
  return capy_dom_find_attr(dom, nd, "type", &off, &len) &&
         len == 6u && memcmp(dom->strings + off, "hidden", 6u) == 0;
}

int lpx_is_inline_like(const struct capy_dom_doc *dom,
                       const struct capy_style_tree *styles, size_t child_idx) {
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
      if (!in_ws) { buf[o++] = ' '; in_ws = 1; }
    } else {
      buf[o++] = ch;
      in_ws = 0;
    }
  }
  if (!pre && o == 1u && buf[0] == ' ') o = 0u;
  buf[o] = '\0';
  return o;
}

void lpx_align_line(struct capy_dl_px *dl, size_t first_node,
                    int32_t line_w, int32_t avail_w,
                    enum capy_text_align align) {
  lpx_align_span(dl, first_node, dl->node_count, line_w, avail_w, align);
}

void lpx_align_span(struct capy_dl_px *dl, size_t from, size_t end,
                    int32_t line_w, int32_t avail_w, enum capy_text_align align) {
  int32_t shift = 0;
  if (avail_w <= line_w) return;
  if (align == CAPY_TALIGN_CENTER) shift = (avail_w - line_w) / 2;
  else if (align == CAPY_TALIGN_RIGHT) shift = avail_w - line_w;
  lpx_shift_nodes(dl, from, end, shift, 0);
}

void lpx_shift_nodes(struct capy_dl_px *dl, size_t from, size_t end,
                     int32_t dx, int32_t dy) {
  size_t i;
  if (dx == 0 && dy == 0) return;
  for (i = from; i < end; ++i) {
    dl->nodes[i].x += dx;
    dl->nodes[i].y += dy;
  }
}

void lpx_emit_text_wrapped(struct lpx_ctx *c, size_t dom_node,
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
  if (*cur_x == x && !st->white_space_pre) {
    while (pos < blen && buf[pos] == ' ') pos++;
    if (pos >= blen) return;
  }
  if (avail_w < 16) avail_w = 16;
  if (lh > *line_h_io) *line_h_io = lh;

  while (pos < blen) {
    size_t line_s = pos, fit_end = pos, p = pos;
    int32_t line_px = 0;
    if (st->white_space_pre && !st->white_space_wrap) {
      while (p < blen && buf[p] != '\n') p++;
      fit_end = p;
      if (p < blen && buf[p] == '\n') p++;
      pos = p;
    } else if (st->white_space_pre && st->white_space_wrap) {
      int32_t rem = (x + avail_w) - *cur_x;
      size_t last_sp = line_s;
      if (rem < (int32_t)fs && *cur_x > x) {
        lpx_align_line(c->dl, *line_first_node, *cur_x - x, avail_w, st->text_align);
        *cur_x = x; *cur_y += *line_h_io; *line_h_io = lh;
        *line_first_node = c->dl->node_count; rem = avail_w;
      }
      while (p < blen && buf[p] != '\n') {
        size_t adv = 1u;
        int32_t w;
        while (p + adv < blen && ((unsigned char)buf[p + adv] & 0xC0u) == 0x80u) adv++;
        w = (int32_t)lpx_measure(c, buf + line_s, (p + adv) - line_s, fs, st->font_bold);
        if (w > rem && p > line_s) {
          fit_end = (last_sp > line_s) ? last_sp : p;
          break;
        }
        p += adv;
        if (buf[p - 1u] == ' ') last_sp = p;
        fit_end = p;
      }
      pos = fit_end;
      if (pos < blen && buf[pos] == '\n') pos++;
    } else if (st->white_space_nowrap) {
      fit_end = blen;
      pos = blen;
    } else {
      int32_t rem = (x + avail_w) - *cur_x;
      if (rem < (int32_t)fs && *cur_x > x) {
        lpx_align_line(c->dl, *line_first_node, *cur_x - x, avail_w, st->text_align);
        *cur_x = x;
        *cur_y += *line_h_io;
        *line_h_io = lh;
        *line_first_node = c->dl->node_count;
        rem = avail_w;
        while (pos < blen && buf[pos] == ' ') pos++;
        line_s = p = fit_end = pos;
      }
      while (p < blen) {
        size_t ws = p, we;
        int32_t ww;
        while (p < blen && buf[p] == ' ') p++;
        we = p;
        while (we < blen && buf[we] != ' ') we++;
        ww = (int32_t)lpx_measure(c, buf + ws, we - ws, fs, st->font_bold);
        if (fit_end > line_s && line_px + ww > rem) break;
        if (*cur_x > x && fit_end == line_s && line_px + ww > rem) {
          lpx_align_line(c->dl, *line_first_node, *cur_x - x, avail_w, st->text_align);
          *cur_x = x;
          *cur_y += *line_h_io;
          *line_h_io = lh;
          *line_first_node = c->dl->node_count;
          rem = avail_w;
          while (ws < blen && buf[ws] == ' ') ws++;
          line_s = p = fit_end = ws;
          line_px = 0;
          continue;
        }
        fit_end = we;
        line_px += ww;
        p = we;
        if (line_px > rem) break;
      }
      if (fit_end == line_s) {
        while (fit_end < blen && buf[fit_end] != ' ') fit_end++;
        if (fit_end == line_s && fit_end < blen) fit_end++;
      }
      pos = fit_end;
      while (pos < blen && buf[pos] == ' ') pos++;
    }
    {
      size_t run_len = fit_end - line_s;
      while (run_len > 0u && buf[line_s + run_len - 1u] == ' ' &&
             !st->white_space_pre && pos < blen)
        run_len--;
      if (run_len > 0u) {
        int32_t rw = (int32_t)lpx_measure(c, buf + line_s, run_len, fs, st->font_bold);
        struct capy_dl_px_node *tn = lpx_push_ctx(c, CAPY_DL_PX_TEXT, st->z_index);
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
          size_t hoff = 0u, hlen = 0u;
          if (capy_dom_find_attr(c->dom, &c->dom->nodes[link_node], "href",
                                 &hoff, &hlen)) {
            struct capy_dl_px_node *ln = lpx_push_ctx(c, CAPY_DL_PX_LINK, st->z_index);
            if (ln) {
              ln->x = *cur_x; ln->y = *cur_y; ln->w = rw; ln->h = lh;
              ln->dom_node = link_node;
              ln->url_off = lpx_resolve_url(c, c->dom->strings + hoff,
                                            hlen, &ln->url_len);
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

static int lpx_pick_srcset_url(const char *s, size_t len, const char **out_p,
                               size_t *out_len) {
  size_t pos = 0u, first_off = 0u, first_len = 0u;
  *out_p = NULL;
  *out_len = 0u;
  while (pos < len) {
    size_t ustart, uend, dstart, dend;
    while (pos < len && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n' ||
                         s[pos] == '\r' || s[pos] == ','))
      pos++;
    ustart = pos;
    while (pos < len && s[pos] != ' ' && s[pos] != '\t' && s[pos] != '\n' &&
           s[pos] != '\r' && s[pos] != ',')
      pos++;
    uend = pos;
    while (pos < len && (s[pos] == ' ' || s[pos] == '\t')) pos++;
    dstart = pos;
    while (pos < len && s[pos] != ',') pos++;
    dend = pos;
    while (dend > dstart && (s[dend - 1u] == ' ' || s[dend - 1u] == '\t' ||
                             s[dend - 1u] == '\n' || s[dend - 1u] == '\r'))
      dend--;
    if (uend > ustart) {
      if (first_len == 0u) { first_off = ustart; first_len = uend - ustart; }
      if (dend - dstart == 2u && s[dstart] == '1' &&
          (s[dstart + 1u] == 'x' || s[dstart + 1u] == 'X')) {
        *out_p = s + ustart;
        *out_len = uend - ustart;
        return 1;
      }
    }
    if (pos < len && s[pos] == ',') pos++;
  }
  if (first_len > 0u) { *out_p = s + first_off; *out_len = first_len; return 1; }
  return 0;
}

static int lpx_find_img_src(const struct capy_dom_doc *dom, size_t idx,
                            const char **out_p, size_t *out_len) {
  const struct capy_dom_node *nd = &dom->nodes[idx];
  size_t off = 0u, len = 0u;
  *out_p = NULL;
  *out_len = 0u;
  if (nd->parent != CAPY_DOM_NONE && nd->parent < dom->node_count &&
      strcmp(dom->nodes[nd->parent].name, "picture") == 0) {
    size_t ch = dom->nodes[nd->parent].first_child;
    while (ch != CAPY_DOM_NONE && ch < dom->node_count) {
      const struct capy_dom_node *cn = &dom->nodes[ch];
      if (cn->type == CAPY_DOM_ELEMENT && strcmp(cn->name, "source") == 0) {
        if (capy_dom_find_attr(dom, cn, "srcset", &off, &len) &&
            lpx_pick_srcset_url(dom->strings + off, len, out_p, out_len))
          return 1;
        if (capy_dom_find_attr(dom, cn, "src", &off, &len) && len > 0u) {
          *out_p = dom->strings + off; *out_len = len; return 1;
        }
      }
      ch = cn->next_sibling;
    }
  }
  if (capy_dom_find_attr(dom, nd, "src", &off, &len) && len > 0u) {
    *out_p = dom->strings + off; *out_len = len; return 1;
  }
  if (capy_dom_find_attr(dom, nd, "data-src", &off, &len) && len > 0u) {
    *out_p = dom->strings + off; *out_len = len; return 1;
  }
  if (capy_dom_find_attr(dom, nd, "srcset", &off, &len) &&
      lpx_pick_srcset_url(dom->strings + off, len, out_p, out_len))
    return 1;
  return 0;
}

static int lpx_type_supported(const char *s, size_t len) {
  size_t i;
  if (!s || len == 0u) return 1;
  for (i = 0u; i + 9u <= len; ++i) {
    if (memcmp(s + i, "video/mp4", 9u) == 0 ||
        memcmp(s + i, "audio/mp4", 9u) == 0 ||
        memcmp(s + i, "audio/aac", 9u) == 0 ||
        memcmp(s + i, "audio/ogg", 9u) == 0 ||
        memcmp(s + i, "audio/wav", 9u) == 0)
      return 1;
  }
  for (i = 0u; i + 10u <= len; ++i) {
    if (memcmp(s + i, "video/webm", 10u) == 0 ||
        memcmp(s + i, "video/h264", 10u) == 0)
      return 1;
  }
  return 0;
}

static int lpx_find_media_src(const struct capy_dom_doc *dom, size_t idx,
                              const char **out_p, size_t *out_len) {
  const struct capy_dom_node *nd = &dom->nodes[idx];
  size_t off = 0u, len = 0u, ch;
  const char *fb_p = NULL;
  size_t fb_len = 0u;
  *out_p = NULL;
  *out_len = 0u;
  if (capy_dom_find_attr(dom, nd, "src", &off, &len) && len > 0u) {
    *out_p = dom->strings + off; *out_len = len; return 1;
  }
  ch = nd->first_child;
  while (ch != CAPY_DOM_NONE && ch < dom->node_count) {
    const struct capy_dom_node *cn = &dom->nodes[ch];
    if (cn->type == CAPY_DOM_ELEMENT && strcmp(cn->name, "source") == 0 &&
        capy_dom_find_attr(dom, cn, "src", &off, &len) && len > 0u) {
      size_t toff = 0u, tlen = 0u;
      if (!fb_p) { fb_p = dom->strings + off; fb_len = len; }
      if (!capy_dom_find_attr(dom, cn, "type", &toff, &tlen) ||
          lpx_type_supported(dom->strings + toff, tlen)) {
        *out_p = dom->strings + off; *out_len = len; return 1;
      }
    }
    ch = cn->next_sibling;
  }
  if (fb_p) { *out_p = fb_p; *out_len = fb_len; return 1; }
  return 0;
}

int32_t lpx_layout_replaced(struct lpx_ctx *c, size_t idx, int32_t x,
                            int32_t y, int32_t avail_w, int32_t *out_w,
                            int is_fixed, size_t link_node) {
  const struct capy_dom_node *nd = &c->dom->nodes[idx];
  const struct capy_style_computed *st = &c->styles->styles[idx];
  size_t off = 0u, len = 0u;
  int32_t w = 0, h = 0;

  if (strcmp(nd->name, "hr") == 0) {
    struct capy_dl_px_node *hn = lpx_push_ctx(c, CAPY_DL_PX_HR, st->z_index);
    w = avail_w; h = 12;
    if (hn) {
      hn->x = x; hn->y = y + 6; hn->w = w; hn->h = 1;
      hn->color = st->border_color[0] ? st->border_color[0] : 0xFFCBD5E1u;
      hn->is_fixed = is_fixed;
    }
    if (out_w) *out_w = w;
    return h;
  }
  if (strcmp(nd->name, "img") == 0) {
    const char *src_p = NULL;
    size_t src_len = 0u, url_off = 0u, url_len = 0u;
    int has_w = (st->width.unit == CAPY_LEN_PX || st->width.unit == CAPY_LEN_PCT ||
                 lpx_attr_px(c->dom, nd, "width", -1) > 0);
    int has_h = (st->height.unit == CAPY_LEN_PX || st->height.unit == CAPY_LEN_PCT ||
                 lpx_attr_px(c->dom, nd, "height", -1) > 0);
    uint32_t nat_w = 0u, nat_h = 0u;
    if (lpx_find_img_src(c->dom, idx, &src_p, &src_len))
      url_off = lpx_resolve_url(c, src_p, src_len, &url_len);
    if ((!has_w || !has_h) && c->img_size && url_len > 0u) {
      if (!c->img_size(c->img_size_ctx, c->dl->strings + url_off, url_len,
                       &nat_w, &nat_h)) { nat_w = 0u; nat_h = 0u; }
    }
    w = lpx_resolve_len(st->width, avail_w,
                        lpx_attr_px(c->dom, nd, "width", nat_w > 0u ? (int32_t)nat_w : 120));
    h = lpx_resolve_len(st->height, avail_w,
                        lpx_attr_px(c->dom, nd, "height", nat_h > 0u ? (int32_t)nat_h : 80));
    if (has_w && !has_h && nat_w > 0u && nat_h > 0u && w > 0)
      h = (int32_t)(((int64_t)w * (int64_t)nat_h) / (int64_t)nat_w);
    if (has_h && !has_w && nat_w > 0u && nat_h > 0u && h > 0)
      w = (int32_t)(((int64_t)h * (int64_t)nat_w) / (int64_t)nat_h);
    if (w > avail_w && avail_w > 0) { h = (h * avail_w) / w; w = avail_w; }
    if (w <= 0) w = 120;
    if (h <= 0) h = 80;
    {
      struct capy_dl_px_node *in = lpx_push_ctx(c, CAPY_DL_PX_IMAGE, st->z_index);
      if (in) {
        in->x = x; in->y = y; in->w = w; in->h = h;
        in->dom_node = idx; in->radius = st->border_radius;
        in->opacity = st->opacity; in->is_fixed = is_fixed;
        in->url_off = url_off; in->url_len = url_len;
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
      struct capy_dl_px_node *sn = lpx_push_ctx(c, CAPY_DL_PX_SVG, st->z_index);
      if (sn) {
        sn->x = x; sn->y = y; sn->w = w; sn->h = h;
        sn->dom_node = idx; sn->opacity = st->opacity; sn->is_fixed = is_fixed;
      }
    }
  } else if (strcmp(nd->name, "video") == 0) {
    w = lpx_resolve_len(st->width, avail_w, lpx_attr_px(c->dom, nd, "width", 640));
    h = lpx_resolve_len(st->height, avail_w, lpx_attr_px(c->dom, nd, "height", 360));
    if (w > avail_w && avail_w > 0) { h = (h * avail_w) / w; w = avail_w; }
    {
      struct capy_dl_px_node *vn = lpx_push_ctx(c, CAPY_DL_PX_VIDEO, st->z_index);
      if (vn) {
        const char *msrc = NULL;
        size_t mlen = 0u;
        vn->x = x; vn->y = y; vn->w = w; vn->h = h;
        vn->dom_node = idx; vn->radius = st->border_radius ? st->border_radius : 8;
        vn->media_flags = CAPY_DL_MEDIA_CONTROLS; vn->is_fixed = is_fixed;
        if (lpx_find_media_src(c->dom, idx, &msrc, &mlen))
          vn->url_off = lpx_resolve_url(c, msrc, mlen, &vn->url_len);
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
      struct capy_dl_px_node *cn = lpx_push_ctx(c, CAPY_DL_PX_CANVAS, st->z_index);
      if (cn) {
        cn->x = x; cn->y = y; cn->w = w; cn->h = h;
        cn->dom_node = idx; cn->radius = st->border_radius;
        cn->border_color = st->border_color[0] ? st->border_color[0] : 0xFFCBD5E1u;
        cn->is_fixed = is_fixed;
      }
    }
  } else if (strcmp(nd->name, "input") == 0 || strcmp(nd->name, "textarea") == 0) {
    uint32_t flags = 0u;
    int is_submit = 0;
    size_t val_off = 0u, val_len = 0u;
    int has_val = 0;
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
    if (is_submit &&
        (st->opacity == 0u ||
         (st->width.unit == CAPY_LEN_PX && st->width.value <= 100 &&
          st->height.unit == CAPY_LEN_PX && st->height.value <= 100))) {
      if (out_w) *out_w = 0;
      return 0;
    }
    has_val = capy_dom_find_attr(c->dom, nd, "value", &val_off, &val_len);
    {
      int32_t def_w = 240;
      int32_t def_h = 34;
      int32_t pad_x = st->padding[1] + st->padding[3];
      int32_t pad_y = st->padding[0] + st->padding[2];
      if (strcmp(nd->name, "textarea") == 0) {
        size_t ro = 0u, rl = 0u;
        def_h = 72;
        if (capy_dom_find_attr(c->dom, nd, "rows", &ro, &rl) && rl > 0u) {
          int32_t rows = 0;
          size_t ri = 0u;
          while (ri < rl && c->dom->strings[ro + ri] >= '0' &&
                 c->dom->strings[ro + ri] <= '9') {
            if (rows < 100) rows = rows * 10 + (c->dom->strings[ro + ri] - '0');
            ri++;
          }
          if (rows > 0) {
            if (rows > 20) rows = 20;
            def_h = rows * (int32_t)lpx_lh(st) + pad_y;
            if (rows == 1 && def_h < 34) def_h = 34;
          }
        }
      }
      if (is_submit) {
        int32_t tw = has_val
                         ? (int32_t)lpx_measure(c, c->dom->strings + val_off,
                                                val_len, st->font_size,
                                                st->font_bold)
                         : 0;
        def_w = tw + pad_x + 24;
        if (def_w < 36) def_w = 36;
        def_h = (int32_t)lpx_lh(st) + pad_y;
        if (def_h < 32) def_h = 32;
      } else if (st->width.unit == CAPY_LEN_AUTO && st->flex_grow > 0 &&
                 avail_w > 240) {
        def_w = avail_w;
      } else if (avail_w < def_w) {
        def_w = avail_w;
      }
      w = lpx_resolve_len(st->width, avail_w, def_w);
      h = (st->height.unit == CAPY_LEN_PCT) ? def_h
                                            : lpx_resolve_len(st->height, avail_w, def_h);
    }
    if (is_submit && has_val) {
      int32_t min_w = (int32_t)lpx_measure(c, c->dom->strings + val_off, val_len,
                                           st->font_size, st->font_bold) + 20;
      if (w < min_w && min_w <= avail_w) w = min_w;
      if (h < (int32_t)lpx_lh(st) + 8) h = (int32_t)lpx_lh(st) + 8;
    }
    {
      struct capy_dl_px_node *fn = lpx_push_ctx(c, is_submit ? CAPY_DL_PX_BUTTON : CAPY_DL_PX_INPUT, st->z_index);
      if (fn) {
        fn->x = x; fn->y = y; fn->w = w; fn->h = h;
        fn->dom_node = idx; fn->media_flags = flags;
        fn->color = st->bg_color ? st->bg_color : (is_submit ? 0xFFF1F5F9u : 0xFFFFFFFFu);
        fn->fg_color = st->color;
        fn->border_color = st->border_none ? 0x00000000u
                         : (st->border_color_set ? st->border_color[0] : 0xFFCBD5E1u);
        fn->radius = st->border_radius ? st->border_radius : 8;
        fn->font_size = st->font_size ? st->font_size : 14u;
        fn->font_bold = st->font_bold;
        fn->is_fixed = is_fixed;
        if (has_val) {
          fn->text_off = lpx_intern(c->dl, c->dom->strings + val_off, val_len);
          fn->text_len = val_len;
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
    if (st->opacity == 0u ||
        (st->width.unit == CAPY_LEN_PX && st->width.value <= 100 &&
         st->height.unit == CAPY_LEN_PX && st->height.value <= 100)) {
      if (out_w) *out_w = 0;
      return 0;
    }
    w = lpx_resolve_len(st->width, avail_w, tw + pad_x + 20);
    h = (st->height.unit == CAPY_LEN_PCT) ? ((int32_t)lpx_lh(st) + pad_y)
                                          : lpx_resolve_len(st->height, avail_w, (int32_t)lpx_lh(st) + pad_y);
    if (tlen > 0u) {
      if (w < tw + 16 && tw + 16 <= avail_w) w = tw + 16;
      if (h < (int32_t)lpx_lh(st) + 8) h = (int32_t)lpx_lh(st) + 8;
    }
    if (w < 28) w = 28;
    if (h < 28) h = 28;
    {
      struct capy_dl_px_node *bn = lpx_push_ctx(c, CAPY_DL_PX_BUTTON, st->z_index);
      if (bn) {
        bn->x = x; bn->y = y; bn->w = w; bn->h = h;
        bn->dom_node = idx;
        bn->color = st->bg_color ? st->bg_color : (tlen > 0u ? 0xFFF1F5F9u : 0x00000000u);
        bn->fg_color = st->color;
        bn->border_color = st->border_none ? 0x00000000u
                         : (st->border_color_set ? st->border_color[0]
                         : (tlen > 0u ? 0xFFCBD5E1u : 0x00000000u));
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
      struct capy_dl_px_node *ln = lpx_push_ctx(c, CAPY_DL_PX_LINK, st->z_index);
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

static int32_t lpx_measure_words_w(struct lpx_ctx *c, const char *raw, size_t raw_len,
                                   const struct capy_style_computed *st, int keep_lead_sp) {
  char buf[256];
  size_t blen = lpx_collapse_ws(raw, raw_len, st->white_space_pre, buf, sizeof(buf));
  uint32_t fs = st->font_size ? st->font_size : 14u;
  size_t p = 0u;
  int32_t total = 0;
  if (blen == 0u) return 0;
  while (p < blen && !st->white_space_pre && !keep_lead_sp && buf[p] == ' ') p++;
  if ((st->white_space_pre && !st->white_space_wrap) || st->white_space_nowrap) {
    return (int32_t)lpx_measure(c, buf + p, blen - p, fs, st->font_bold);
  }
  /* Sum the exact same word chunks that lpx_emit_text_wrapped measures so
   * per-chunk rounding never underestimates line width by 1 px and wraps. */
  {
    int32_t whole = (int32_t)lpx_measure(c, buf + p, blen - p, fs, st->font_bold);
    while (p < blen) {
      size_t ws = p, we;
      while (p < blen && buf[p] == ' ') p++;
      we = p;
      while (we < blen && buf[we] != ' ') we++;
      total += (int32_t)lpx_measure(c, buf + ws, we - ws, fs, st->font_bold);
      p = we;
    }
    return whole > total ? whole : total;
  }
}

static int32_t lpx_measure_intrinsic_rec(struct lpx_ctx *c, size_t idx, int32_t max_w, int depth, int keep_lead_sp);

static int32_t lpx_measure_slot_w(struct lpx_ctx *c, size_t slot_idx,
                                  int32_t max_w, int depth, int *matched_out) {
  const struct capy_dom_node *snd = &c->dom->nodes[slot_idx];
  size_t host = c->shadow_host, s_off = 0u, s_len = 0u, ch;
  int has_name, matched = 0;
  int32_t total = 0;
  if (matched_out) *matched_out = 0;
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
    if (!has_name || s_len == 0u) is_match = (!has_cslot || c_len == 0u);
    else if (has_cslot && c_len == s_len)
      is_match = (memcmp(c->dom->strings + c_off, c->dom->strings + s_off, s_len) == 0);
    if (is_match && cs->display != CAPY_DISP_NONE) {
      matched = 1;
      total += lpx_measure_intrinsic_rec(c, ch, max_w, depth + 1, 0) +
               cs->margin[1] + cs->margin[3];
    }
    ch = cn->next_sibling;
  }
  c->shadow_host = host;
  if (matched_out) *matched_out = matched;
  return total;
}

static int32_t lpx_measure_intrinsic_rec(struct lpx_ctx *c, size_t idx, int32_t max_w, int depth, int keep_lead_sp) {
  const struct capy_dom_node *nd = &c->dom->nodes[idx];
  const struct capy_style_computed *st = &c->styles->styles[idx];
  int32_t extra_x = st->padding[1] + st->padding[3] + st->border_w[1] + st->border_w[3];
  int32_t min_w = 0;
  size_t sr_node;
  if (st->min_width.unit == CAPY_LEN_PX || st->min_width.unit == CAPY_LEN_PCT) {
    min_w = lpx_resolve_len(st->min_width, max_w, 0);
    if (!st->border_box) min_w += extra_x;
  }
  if (st->width.unit == CAPY_LEN_PX) {
    int32_t w = st->width.value / 100 + (st->border_box ? 0 : extra_x);
    return w > min_w ? w : min_w;
  }
  if (st->width.unit == CAPY_LEN_PCT) {
    int32_t w = lpx_resolve_len(st->width, max_w, max_w);
    return w > min_w ? w : min_w;
  }
  if (nd->type == CAPY_DOM_TEXT) return lpx_measure_words_w(c, c->dom->strings + nd->text_off, nd->text_len, st, keep_lead_sp);
  if (lpx_is_replaced(nd)) {
    if (strcmp(nd->name, "svg") == 0) return lpx_attr_px(c->dom, nd, "width", 32);
    if (strcmp(nd->name, "img") == 0) return lpx_attr_px(c->dom, nd, "width", 120);
    if (strcmp(nd->name, "canvas") == 0) return lpx_attr_px(c->dom, nd, "width", 300);
    if (strcmp(nd->name, "video") == 0) return lpx_attr_px(c->dom, nd, "width", 640);
    if (strcmp(nd->name, "button") == 0) {
      char txt[128];
      size_t tl = capy_dom_get_text(c->dom, idx, txt, sizeof(txt));
      int32_t w = (int32_t)lpx_measure(c, txt, tl, st->font_size, st->font_bold) + extra_x + 16;
      return w > min_w ? w : min_w;
    }
    if (strcmp(nd->name, "input") == 0) {
      size_t off = 0u, len = 0u;
      if (capy_dom_find_attr(c->dom, nd, "value", &off, &len) ||
          capy_dom_find_attr(c->dom, nd, "placeholder", &off, &len)) {
        int32_t iw = (int32_t)lpx_measure(c, c->dom->strings + off, len, st->font_size, st->font_bold) + extra_x + 24;
        if (iw > 180) return iw < max_w ? iw : max_w;
      }
    }
    return 180;
  }
  if (depth < 6 && nd->type == CAPY_DOM_ELEMENT &&
      strcmp(nd->name, "slot") == 0 && c->shadow_host != CAPY_DOM_NONE) {
    int matched = 0;
    int32_t sw = lpx_measure_slot_w(c, idx, max_w, depth, &matched);
    if (matched) return sw > min_w ? sw : min_w;
  }
  sr_node = (nd->type == CAPY_DOM_ELEMENT) ? lpx_find_shadow(c->dom, idx) : CAPY_DOM_NONE;
  if (depth < 6 && nd->type == CAPY_DOM_ELEMENT &&
      (sr_node != CAPY_DOM_NONE || nd->first_child != CAPY_DOM_NONE)) {
    size_t saved_sh = c->shadow_host;
    size_t ch = (sr_node != CAPY_DOM_NONE) ? c->dom->nodes[sr_node].first_child : nd->first_child;
    size_t count = 0u;
    int32_t sum = 0, mx = 0;
    int is_row_flex = (st->display == CAPY_DISP_FLEX || st->display == CAPY_DISP_INLINE_FLEX) &&
                      (st->flex_dir == CAPY_FLEX_ROW);
    int is_col_flex = (st->display == CAPY_DISP_FLEX || st->display == CAPY_DISP_INLINE_FLEX) &&
                      (st->flex_dir == CAPY_FLEX_COLUMN);
    int32_t line_w = 0, max_line = 0;
    if (sr_node != CAPY_DOM_NONE) c->shadow_host = idx;
    while (ch != CAPY_DOM_NONE && ch < c->dom->node_count) {
      const struct capy_style_computed *cs = &c->styles->styles[ch];
      const struct capy_dom_node *cn = &c->dom->nodes[ch];
      if (cs->display != CAPY_DISP_NONE && cs->position != CAPY_POS_ABSOLUTE &&
          cs->position != CAPY_POS_FIXED && !lpx_is_hidden_input(c->dom, ch)) {
        int32_t cw = lpx_measure_intrinsic_rec(c, ch, max_w, depth + 1,
                                               !is_row_flex && !is_col_flex && line_w > 0) +
                     cs->margin[1] + cs->margin[3];
        if (cn->type == CAPY_DOM_ELEMENT && strcmp(cn->name, "br") == 0) {
          if (line_w > max_line) max_line = line_w;
          line_w = 0;
        } else if (is_row_flex) {
          sum += cw;
          count++;
        } else if (is_col_flex) {
          if (cw > mx) mx = cw;
          count++;
        } else if (lpx_is_inline_like(c->dom, c->styles, ch)) {
          line_w += cw;
          if (line_w > max_line) max_line = line_w;
        } else {
          if (line_w > max_line) max_line = line_w;
          line_w = 0;
          if (cw > max_line) max_line = cw;
        }
      }
      ch = cn->next_sibling;
    }
    c->shadow_host = saved_sh;
    if (is_row_flex && count > 0u) {
      int32_t tot = sum + (int32_t)(count - 1u) * st->gap_x + extra_x;
      if (tot < min_w) tot = min_w;
      if (tot > max_w) tot = max_w;
      return tot > 0 ? tot : 0;
    }
    if (is_col_flex && count > 0u) {
      int32_t tot = mx + extra_x;
      if (tot < min_w) tot = min_w;
      if (tot > max_w) tot = max_w;
      return tot > 0 ? tot : 0;
    }
    if (max_line > 0) {
      int32_t tot = max_line + extra_x;
      if (tot < min_w) tot = min_w;
      if (tot > max_w) tot = max_w;
      return tot;
    }
  }
  {
    char txt[256];
    size_t tl = capy_dom_get_text(c->dom, idx, txt, sizeof(txt));
    int32_t tw = lpx_measure_words_w(c, txt, tl, st, keep_lead_sp);
    int32_t tot = tw + extra_x;
    if (tot < min_w) tot = min_w;
    if (tot > max_w) tot = max_w;
    return tot > 0 ? tot : 0;
  }
}

int32_t lpx_measure_intrinsic_w(struct lpx_ctx *c, size_t idx, int32_t max_w) {
  return lpx_measure_intrinsic_rec(c, idx, max_w, 0, 0);
}
