/*
 * capy-browser-core: static block layout (Fase M3, part a).
 *
 * A vertical block flow over the styled DOM. Block boxes stack their children
 * and span the parent content width; text nodes collapse whitespace and
 * greedy-wrap to that width. `display: none` drops a subtree. Pure,
 * deterministic, allocation-free, fail-closed.
 */

#include "layout.h"

#include <string.h>

static void layout_warn(struct capy_layout_tree *t,
                        enum capy_layout_warning code) {
  size_t i;
  for (i = 0; i < t->warnings.count; i++) {
    if (t->warnings.codes[i] == code) {
      return;
    }
  }
  if (t->warnings.count < CAPY_LAYOUT_WARN_MAX) {
    t->warnings.codes[t->warnings.count++] = code;
  }
}

static int layout_is_space(unsigned char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

/*
 * Count the lines `len` bytes of text occupy when greedy-wrapped to `width`
 * columns, after collapsing ASCII whitespace runs and trimming. Each byte is
 * one column (monospace approximation). Returns 0 for whitespace-only text.
 */
static long layout_text_lines(const char *s, size_t len, long width) {
  long lines = 0;
  long col = 0;
  size_t i = 0;
  if (width < 1) {
    width = 1;
  }
  while (i < len) {
    size_t start;
    long wlen;
    while (i < len && layout_is_space((unsigned char)s[i])) {
      i++;
    }
    if (i >= len) {
      break;
    }
    start = i;
    while (i < len && !layout_is_space((unsigned char)s[i])) {
      i++;
    }
    wlen = (long)(i - start);
    if (lines == 0) {
      lines = 1;
      col = wlen;
    } else if (col + 1 + wlen <= width) {
      col += 1 + wlen;
    } else {
      lines++;
      col = wlen;
    }
  }
  return lines;
}

static int layout_value_eq(const struct capy_css_stylesheet *s, size_t off,
                           size_t len, const char *lit) {
  size_t n = strlen(lit);
  return len == n && memcmp(s->strings + off, lit, n) == 0;
}

struct layout_ctx {
  const struct capy_dom_doc *dom;
  const struct capy_css_stylesheet *sheet;
  const struct capy_css_cascade *casc;
  struct capy_layout_tree *out;
};

static int layout_is_display_none(const struct layout_ctx *c, size_t node) {
  const struct capy_css_computed *cs = &c->casc->styles[node];
  if (!cs->set[CAPY_CSS_PROP_DISPLAY]) {
    return 0;
  }
  return layout_value_eq(c->sheet, cs->value_off[CAPY_CSS_PROP_DISPLAY],
                         cs->value_len[CAPY_CSS_PROP_DISPLAY], "none");
}

/* HTML elements that never produce a CSS box in the static engine. Keep the
 * rule here, at the layout boundary: the DOM remains complete and inspectable,
 * while every renderer consuming the box tree gets the same safe behavior.
 * `head` and `template` suppress their complete subtrees. The metadata/rawtext
 * entries are also listed individually so malformed markup that places them in
 * the body cannot leak their contents into the visible page. */
static int layout_is_non_rendered_element(const struct capy_dom_node *node) {
  static const char *const hidden[] = {
      "base", "datalist", "head", "link",   "meta",
      "script", "source", "style", "template", "title", "track",
  };
  size_t i;
  for (i = 0; i < sizeof(hidden) / sizeof(hidden[0]); i++) {
    if (strcmp(node->name, hidden[i]) == 0) {
      return 1;
    }
  }
  return 0;
}

static size_t layout_new_box(struct capy_layout_tree *t,
                             enum capy_layout_box_kind kind, size_t dom_node) {
  struct capy_layout_box *b;
  if (t->box_count >= CAPY_LAYOUT_MAX_BOXES) {
    layout_warn(t, CAPY_LAYOUT_WARN_BOX_BUDGET);
    t->truncated = 1;
    return CAPY_LAYOUT_NONE;
  }
  b = &t->boxes[t->box_count];
  b->kind = kind;
  b->dom_node = dom_node;
  b->x = 0;
  b->y = 0;
  b->width = 0;
  b->height = 0;
  b->parent = CAPY_LAYOUT_NONE;
  b->first_child = CAPY_LAYOUT_NONE;
  b->last_child = CAPY_LAYOUT_NONE;
  b->next_sibling = CAPY_LAYOUT_NONE;
  return t->box_count++;
}

static void layout_append_child(struct capy_layout_tree *t, size_t parent,
                                size_t child) {
  struct capy_layout_box *p;
  if (parent >= t->box_count || child >= t->box_count) {
    return;
  }
  p = &t->boxes[parent];
  t->boxes[child].parent = parent;
  if (p->first_child == CAPY_LAYOUT_NONE) {
    p->first_child = child;
    p->last_child = child;
  } else {
    t->boxes[p->last_child].next_sibling = child;
    p->last_child = child;
  }
}

static long layout_parse_pos_attr(const struct capy_dom_doc *dom,
                                  const struct capy_dom_node *node,
                                  const char *attr) {
  size_t off = 0;
  size_t len = 0;
  size_t i = 0;
  long val = 0;
  int digits = 0;
  if (!capy_dom_find_attr(dom, node, attr, &off, &len) || len == 0) {
    return 0;
  }
  while (i < len && layout_is_space((unsigned char)dom->strings[off + i])) {
    i++;
  }
  while (i < len && dom->strings[off + i] >= '0' &&
         dom->strings[off + i] <= '9') {
    digits = 1;
    if (val < 100000L) {
      val = val * 10L + (long)(dom->strings[off + i] - '0');
    }
    i++;
  }
  return digits && val > 0 ? val : 0;
}

static int layout_attr_eq_ci(const struct capy_dom_doc *dom,
                             const struct capy_dom_node *node,
                             const char *attr, const char *lit) {
  size_t off = 0, len = 0, i, llen = strlen(lit);
  if (!capy_dom_find_attr(dom, node, attr, &off, &len)) return 0;
  while (len > 0 && layout_is_space((unsigned char)dom->strings[off])) {
    off++;
    len--;
  }
  while (len > 0 && layout_is_space((unsigned char)dom->strings[off + len - 1u])) {
    len--;
  }
  if (len != llen) return 0;
  for (i = 0; i < llen; i++) {
    char a = dom->strings[off + i];
    char b = lit[i];
    if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
    if (a != b) return 0;
  }
  return 1;
}

static int layout_is_replaced_leaf(const struct capy_dom_node *cn) {
  return strcmp(cn->name, "canvas") == 0 ||
         strcmp(cn->name, "textarea") == 0 ||
         strcmp(cn->name, "button") == 0;
}

static long layout_replaced_height(const struct capy_dom_doc *dom,
                                   const struct capy_dom_node *cn,
                                   long box_w, long *out_w) {
  long px_w = layout_parse_pos_attr(dom, cn, "width");
  long px_h = layout_parse_pos_attr(dom, cn, "height");
  int is_video = (strcmp(cn->name, "video") == 0);
  int is_canvas = (strcmp(cn->name, "canvas") == 0);
  int is_input = (strcmp(cn->name, "input") == 0);
  int is_button = (strcmp(cn->name, "button") == 0);
  int is_textarea = (strcmp(cn->name, "textarea") == 0);

  if (strcmp(cn->name, "hr") == 0) {
    return 1L;
  }

  if (is_canvas) {
    long cw = ((px_w > 0 ? px_w : 320L) + 7L) / 8L;
    long ch = ((px_h > 0 ? px_h : 200L) + 15L) / 16L;
    if (cw < 1L) cw = 1L;
    if (cw > box_w) cw = box_w;
    *out_w = cw;
    if (ch < 1L) ch = 1L;
    if (ch > 40L) ch = 40L;
    return ch;
  }

  if (is_input) {
    if (layout_attr_eq_ci(dom, cn, "type", "hidden")) {
      *out_w = 0L;
      return 0L;
    }
    if (layout_attr_eq_ci(dom, cn, "type", "checkbox") ||
        layout_attr_eq_ci(dom, cn, "type", "radio")) {
      *out_w = box_w < 2L ? box_w : 2L;
      return 1L;
    }
    if (layout_attr_eq_ci(dom, cn, "type", "submit") ||
        layout_attr_eq_ci(dom, cn, "type", "button") ||
        layout_attr_eq_ci(dom, cn, "type", "reset")) {
      size_t voff = 0, vlen = 0;
      long cw = px_w > 0 ? (px_w + 7L) / 8L : 16L;
      if (px_w == 0 && capy_dom_find_attr(dom, cn, "value", &voff, &vlen) &&
          vlen > 0) {
        cw = (long)vlen + 4L;
        if (cw < 10L) cw = 10L;
        if (cw > 32L) cw = 32L;
      }
      if (cw < 1L) cw = 1L;
      if (cw > box_w) cw = box_w;
      *out_w = cw;
      if (px_h > 0) {
        long ch = (px_h + 15L) / 16L;
        if (ch < 1L) ch = 1L;
        if (ch > 40L) ch = 40L;
        return ch;
      }
      return 2L;
    }
    {
      long sz = layout_parse_pos_attr(dom, cn, "size");
      long cw = px_w > 0 ? (px_w + 7L) / 8L : (sz > 0 ? sz : 40L);
      if (cw < 1L) cw = 1L;
      if (cw > box_w) cw = box_w;
      *out_w = cw;
      if (px_h > 0) {
        long ch = (px_h + 15L) / 16L;
        if (ch < 1L) ch = 1L;
        if (ch > 40L) ch = 40L;
        return ch;
      }
      return 2L;
    }
  }

  if (is_textarea) {
    long cols = layout_parse_pos_attr(dom, cn, "cols");
    long rows = layout_parse_pos_attr(dom, cn, "rows");
    long cw = px_w > 0 ? (px_w + 7L) / 8L : (cols > 0 ? cols : 40L);
    long ch = px_h > 0 ? (px_h + 15L) / 16L : (rows > 0 ? rows : 4L);
    if (cw < 1L) cw = 1L;
    if (cw > box_w) cw = box_w;
    *out_w = cw;
    if (ch < 2L) ch = 2L;
    if (ch > 16L) ch = 16L;
    return ch;
  }

  if (is_button) {
    long cw = px_w > 0 ? (px_w + 7L) / 8L : 24L;
    if (cw < 1L) cw = 1L;
    if (cw > box_w) cw = box_w;
    *out_w = cw;
    if (px_h > 0) {
      long ch = (px_h + 15L) / 16L;
      if (ch < 1L) ch = 1L;
      if (ch > 40L) ch = 40L;
      return ch;
    }
    return 2L;
  }

  if (px_w > 0) {
    long cw = (px_w + 7L) / 8L;
    if (cw < 1L) cw = 1L;
    if (cw < box_w) *out_w = cw;
  } else if (is_video) {
    *out_w = box_w < 40L ? box_w : 40L;
  }
  if (px_h > 0) {
    long ch = (px_h + 15L) / 16L;
    if (ch < 1L) ch = 1L;
    if (ch > 40L) ch = 40L;
    return ch;
  }
  if (strcmp(cn->name, "img") == 0 && px_w > 0) {
    /* Only compute height when width/height was explicitly authored, keeping
     * unsized <img> at h=0 for static text-flow fixture compatibility. */
    long ch = (px_w + 15L) / 16L;
    if (ch < 1L) ch = 1L;
    if (ch > 24L) ch = 24L;
    return ch;
  }
  if (is_video) {
    return 12L;
  }
  return 0;
}

/* Lay out the children of `parent_dom` as a vertical block flow stacked from
 * (x, top) within `width`. Returns the total stacked height. */
static long layout_children(struct layout_ctx *c, size_t parent_dom,
                            size_t parent_box, long x, long top, long width,
                            size_t depth) {
  long cursor = top;
  size_t child;

  if (depth >= CAPY_LAYOUT_MAX_DEPTH) {
    layout_warn(c->out, CAPY_LAYOUT_WARN_DEPTH_LIMIT);
    c->out->truncated = 1;
    return 0;
  }

  child = c->dom->nodes[parent_dom].first_child;
  while (child != CAPY_DOM_NONE) {
    const struct capy_dom_node *cn = &c->dom->nodes[child];
    if (cn->type == CAPY_DOM_ELEMENT) {
      if (!layout_is_non_rendered_element(cn) &&
          !layout_is_display_none(c, child)) {
        size_t b = layout_new_box(c->out, CAPY_LAYOUT_BLOCK, child);
        if (b != CAPY_LAYOUT_NONE) {
          long h = 0;
          long rw = width;
          long rh = layout_replaced_height(c->dom, cn, width, &rw);
          c->out->boxes[b].x = x;
          c->out->boxes[b].y = cursor;
          c->out->boxes[b].width = rw;
          layout_append_child(c->out, parent_box, b);
          if (!layout_is_replaced_leaf(cn)) {
            h = layout_children(c, child, b, x, cursor, rw, depth + 1);
          }
          if (rh > h) {
            h = rh;
          }
          c->out->boxes[b].height = h;
          cursor += h;
        }
      }
    } else if (cn->type == CAPY_DOM_TEXT) {
      long lines =
          layout_text_lines(c->dom->strings + cn->text_off, cn->text_len, width);
      if (lines > 0) {
        size_t b = layout_new_box(c->out, CAPY_LAYOUT_TEXT, child);
        if (b != CAPY_LAYOUT_NONE) {
          c->out->boxes[b].x = x;
          c->out->boxes[b].y = cursor;
          c->out->boxes[b].width = width;
          c->out->boxes[b].height = lines;
          layout_append_child(c->out, parent_box, b);
          cursor += lines;
        }
      }
    }
    child = c->dom->nodes[child].next_sibling;
  }
  return cursor - top;
}

int capy_layout(const struct capy_dom_doc *dom,
                const struct capy_css_stylesheet *sheet,
                const struct capy_css_cascade *casc, long viewport_width,
                struct capy_layout_tree *out) {
  size_t root;

  if (!dom || !sheet || !casc || !out) {
    return CAPY_LAYOUT_ERR_NULL;
  }
  out->box_count = 0;
  out->root = CAPY_LAYOUT_NONE;
  out->content_height = 0;
  out->truncated = 0;
  out->warnings.count = 0;
  if (viewport_width < 1) {
    viewport_width = 1;
  }
  out->viewport_width = viewport_width;

  root = layout_new_box(out, CAPY_LAYOUT_BLOCK, dom->root);
  out->root = root;
  if (root != CAPY_LAYOUT_NONE) {
    struct layout_ctx c;
    long h;
    out->boxes[root].x = 0;
    out->boxes[root].y = 0;
    out->boxes[root].width = viewport_width;
    c.dom = dom;
    c.sheet = sheet;
    c.casc = casc;
    c.out = out;
    h = layout_children(&c, dom->root, root, 0, 0, viewport_width, 0);
    out->boxes[root].height = h;
    out->content_height = h;
  }
  return CAPY_LAYOUT_OK;
}

const char *capy_layout_warning_name(enum capy_layout_warning w) {
  switch (w) {
    case CAPY_LAYOUT_WARN_BOX_BUDGET:
      return "BOX_BUDGET";
    case CAPY_LAYOUT_WARN_DEPTH_LIMIT:
      return "DEPTH_LIMIT";
  }
  return "UNKNOWN";
}
