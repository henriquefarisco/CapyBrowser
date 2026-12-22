/*
 * capy-browser-core: display-list emitter (Fase M3, part b).
 *
 * Pre-order walk of the M3a box tree emitting versioned draw nodes: background
 * rectangles, image placeholders and link bounds (per element, in that order),
 * then the element's children; text boxes emit a text run. Link hrefs are
 * resolved through the Fase C1 URL core. Pure, deterministic, fail-closed.
 */

#include "display_list.h"

#include "url_parse.h"

#include <string.h>

#define DL_NONE ((size_t)-1)

static void dl_warn(struct capy_dl *o, enum capy_dl_warning code) {
  size_t i;
  for (i = 0; i < o->warnings.count; i++) {
    if (o->warnings.codes[i] == code) {
      return;
    }
  }
  if (o->warnings.count < CAPY_DL_WARN_MAX) {
    o->warnings.codes[o->warnings.count++] = code;
  }
}

static int dl_is_space(unsigned char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static int dl_put(struct capy_dl *o, char ch) {
  if (o->string_len >= CAPY_DL_STRING_ARENA) {
    dl_warn(o, CAPY_DL_WARN_STRING_BUDGET);
    o->truncated = 1;
    return 0;
  }
  o->strings[o->string_len++] = ch;
  return 1;
}

/* Copy bytes verbatim into the arena. Sets off/out_len. */
static void dl_intern_raw(struct capy_dl *o, const char *s, size_t len,
                          size_t *off, size_t *out_len) {
  size_t start = o->string_len;
  size_t i;
  for (i = 0; i < len; i++) {
    if (!dl_put(o, s[i])) {
      break;
    }
  }
  *off = start;
  *out_len = o->string_len - start;
}

/* Intern text with ASCII whitespace runs collapsed to single spaces, trimmed. */
static void dl_intern_text(struct capy_dl *o, const char *s, size_t len,
                           size_t *off, size_t *out_len) {
  size_t start = o->string_len;
  size_t i;
  int pending = 0;
  int wrote = 0;
  for (i = 0; i < len; i++) {
    unsigned char c = (unsigned char)s[i];
    if (dl_is_space(c)) {
      if (wrote) {
        pending = 1;
      }
      continue;
    }
    if (pending) {
      if (!dl_put(o, ' ')) {
        break;
      }
      pending = 0;
    }
    if (!dl_put(o, (char)c)) {
      break;
    }
    wrote = 1;
  }
  *off = start;
  *out_len = o->string_len - start;
}

static size_t dl_new_node(struct capy_dl *o, enum capy_dl_node_kind kind, long x,
                          long y, long w, long h) {
  struct capy_dl_node *n;
  if (o->node_count >= CAPY_DL_MAX_NODES) {
    dl_warn(o, CAPY_DL_WARN_NODE_BUDGET);
    o->truncated = 1;
    return DL_NONE;
  }
  n = &o->nodes[o->node_count];
  n->kind = kind;
  n->x = x;
  n->y = y;
  n->width = w;
  n->height = h;
  n->text_off = 0;
  n->text_len = 0;
  n->color_off = 0;
  n->color_len = 0;
  n->url_off = 0;
  n->url_len = 0;
  n->label_off = 0;
  n->label_len = 0;
  n->poster_off = 0;
  n->poster_len = 0;
  n->media_flags = 0u;
  n->dom_node = CAPY_DOM_NONE;
  return o->node_count++;
}

struct dl_ctx {
  const struct capy_dom_doc *dom;
  const struct capy_css_stylesheet *sheet;
  const struct capy_css_cascade *casc;
  const struct capy_layout_tree *layout;
  const char *base_url;
  struct capy_dl *out;
};

static void dl_emit_text(struct dl_ctx *c, const struct capy_layout_box *box) {
  const struct capy_dom_node *tn = &c->dom->nodes[box->dom_node];
  const struct capy_css_computed *cs = &c->casc->styles[box->dom_node];
  size_t toff = 0;
  size_t tlen = 0;
  size_t nidx;
  dl_intern_text(c->out, c->dom->strings + tn->text_off, tn->text_len, &toff,
                 &tlen);
  nidx = dl_new_node(c->out, CAPY_DL_TEXT, box->x, box->y, box->width,
                     box->height);
  if (nidx == DL_NONE) {
    return;
  }
  c->out->nodes[nidx].text_off = toff;
  c->out->nodes[nidx].text_len = tlen;
  if (cs->set[CAPY_CSS_PROP_COLOR]) {
    size_t coff = 0;
    size_t clen = 0;
    dl_intern_raw(c->out, c->sheet->strings + cs->value_off[CAPY_CSS_PROP_COLOR],
                  cs->value_len[CAPY_CSS_PROP_COLOR], &coff, &clen);
    c->out->nodes[nidx].color_off = coff;
    c->out->nodes[nidx].color_len = clen;
  }
}

static int dl_ascii_starts_with_ci(const char *s, size_t len, const char *pfx) {
  size_t i;
  size_t plen = strlen(pfx);
  if (len < plen) {
    return 0;
  }
  for (i = 0; i < plen; i++) {
    char a = s[i];
    char b = pfx[i];
    if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
    if (a != b) {
      return 0;
    }
  }
  return 1;
}

static void dl_resolve_media_url(struct dl_ctx *c, const char *raw,
                                 size_t raw_len, size_t *uoff, size_t *ulen) {
  char sbuf[CAPY_URL_MAX_LEN + 1];
  struct capy_url url;
  *uoff = 0;
  *ulen = 0;
  while (raw_len > 0 && (unsigned char)raw[0] <= 0x20u) {
    raw++;
    raw_len--;
  }
  while (raw_len > 0 && (unsigned char)raw[raw_len - 1] <= 0x20u) {
    raw_len--;
  }
  if (raw_len == 0) {
    return;
  }
  if (dl_ascii_starts_with_ci(raw, raw_len, "data:image/") ||
      dl_ascii_starts_with_ci(raw, raw_len, "data:video/") ||
      dl_ascii_starts_with_ci(raw, raw_len, "data:audio/") ||
      dl_ascii_starts_with_ci(raw, raw_len, "blob:https://") ||
      dl_ascii_starts_with_ci(raw, raw_len, "blob:http://")) {
    dl_intern_raw(c->out, raw, raw_len, uoff, ulen);
    return;
  }
  if (raw_len > CAPY_URL_MAX_LEN) {
    return;
  }
  memcpy(sbuf, raw, raw_len);
  sbuf[raw_len] = '\0';
  if (capy_url_parse(sbuf, c->base_url, &url, NULL) == CAPY_URL_OK) {
    char ubuf[CAPY_URL_MAX_LEN + 1];
    int sl = capy_url_serialize(&url, ubuf, sizeof(ubuf));
    if (sl >= 0) {
      dl_intern_raw(c->out, ubuf, (size_t)sl, uoff, ulen);
    }
  }
}

static int dl_find_video_src(const struct capy_dom_doc *dom,
                             const struct capy_dom_node *en, size_t *soff,
                             size_t *slen) {
  size_t child;
  if (capy_dom_find_attr(dom, en, "src", soff, slen) && *slen > 0) {
    return 1;
  }
  child = en->first_child;
  while (child != CAPY_DOM_NONE && child < dom->node_count) {
    const struct capy_dom_node *cn = &dom->nodes[child];
    if (cn->type == CAPY_DOM_ELEMENT && strcmp(cn->name, "source") == 0 &&
        capy_dom_find_attr(dom, cn, "src", soff, slen) && *slen > 0) {
      return 1;
    }
    child = cn->next_sibling;
  }
  return 0;
}

static int dl_ascii_eq_ci(const char *s, size_t len, const char *lit) {
  size_t i, n = strlen(lit);
  if (len != n) return 0;
  for (i = 0; i < n; i++) {
    char a = s[i], b = lit[i];
    if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
    if (a != b) return 0;
  }
  return 1;
}

static void dl_resolve_form_action(struct dl_ctx *c, size_t dom_node,
                                   size_t *uoff, size_t *ulen,
                                   uint32_t *flags_out) {
  size_t form_idx = capy_dom_find_enclosing_form(c->dom, dom_node);
  const struct capy_dom_node *fn;
  size_t aoff = 0, alen = 0, moff = 0, mlen = 0;
  const char *raw = NULL;
  size_t raw_len = 0;
  *uoff = 0;
  *ulen = 0;
  if (form_idx == CAPY_DOM_NONE) return;
  fn = &c->dom->nodes[form_idx];
  if (capy_dom_find_attr(c->dom, fn, "method", &moff, &mlen)) {
    const char *m = c->dom->strings + moff;
    while (mlen > 0 && dl_is_space((unsigned char)m[0])) { m++; mlen--; }
    while (mlen > 0 && dl_is_space((unsigned char)m[mlen - 1u])) mlen--;
    if (dl_ascii_eq_ci(m, mlen, "post") && flags_out) {
      *flags_out |= CAPY_DL_NODE_FLAG_POST;
    }
  }
  if (capy_dom_find_attr(c->dom, fn, "action", &aoff, &alen) && alen > 0) {
    raw = c->dom->strings + aoff;
    raw_len = alen;
  } else if (c->base_url && c->base_url[0] != '\0') {
    raw = c->base_url;
    raw_len = strlen(c->base_url);
  }
  if (!raw || raw_len == 0) return;
  while (raw_len > 0 && (unsigned char)raw[0] <= 0x20u) { raw++; raw_len--; }
  while (raw_len > 0 && (unsigned char)raw[raw_len - 1u] <= 0x20u) raw_len--;
  if (raw_len == 0 || raw_len > CAPY_URL_MAX_LEN) return;
  if (dl_ascii_starts_with_ci(raw, raw_len, "javascript:") ||
      dl_ascii_starts_with_ci(raw, raw_len, "vbscript:") ||
      dl_ascii_starts_with_ci(raw, raw_len, "data:") ||
      dl_ascii_starts_with_ci(raw, raw_len, "file:") ||
      dl_ascii_starts_with_ci(raw, raw_len, "blob:")) {
    return;
  }
  {
    char sbuf[CAPY_URL_MAX_LEN + 1];
    struct capy_url url;
    memcpy(sbuf, raw, raw_len);
    sbuf[raw_len] = '\0';
    if (capy_url_parse(sbuf, c->base_url, &url, NULL) == CAPY_URL_OK) {
      char ubuf[CAPY_URL_MAX_LEN + 1];
      int sl = capy_url_serialize(&url, ubuf, sizeof(ubuf));
      if (sl >= 0) dl_intern_raw(c->out, ubuf, (size_t)sl, uoff, ulen);
    }
  }
}

static void dl_emit_input_or_button(struct dl_ctx *c,
                                    const struct capy_layout_box *box,
                                    const struct capy_dom_node *en) {
  size_t toff = 0, tlen = 0, voff = 0, vlen = 0, loff = 0, llen = 0;
  size_t uoff = 0, ulen = 0;
  uint32_t flags = 0u;
  int is_input = (strcmp(en->name, "input") == 0);
  int is_textarea = (strcmp(en->name, "textarea") == 0);
  int is_button = (strcmp(en->name, "button") == 0);

  if (is_input) {
    const char *tp = "text";
    size_t tpl = 4u;
    int emit_btn = 0;
    if (capy_dom_find_attr(c->dom, en, "type", &toff, &tlen) && tlen > 0) {
      tp = c->dom->strings + toff;
      tpl = tlen;
      while (tpl > 0 && dl_is_space((unsigned char)tp[0])) { tp++; tpl--; }
      while (tpl > 0 && dl_is_space((unsigned char)tp[tpl - 1u])) tpl--;
    }
    if (dl_ascii_eq_ci(tp, tpl, "submit")) {
      flags |= CAPY_DL_INPUT_SUBMIT | CAPY_DL_NODE_FLAG_SUBMIT;
      emit_btn = 1;
    } else if (dl_ascii_eq_ci(tp, tpl, "button") ||
               dl_ascii_eq_ci(tp, tpl, "reset")) {
      emit_btn = 1;
    } else if (dl_ascii_eq_ci(tp, tpl, "search")) {
      flags |= CAPY_DL_INPUT_SEARCH;
    } else if (dl_ascii_eq_ci(tp, tpl, "password")) {
      flags |= CAPY_DL_INPUT_PASSWORD;
    } else if (dl_ascii_eq_ci(tp, tpl, "hidden")) {
      flags |= CAPY_DL_INPUT_HIDDEN;
    } else if (dl_ascii_eq_ci(tp, tpl, "checkbox")) {
      flags |= CAPY_DL_INPUT_CHECKBOX;
    } else if (dl_ascii_eq_ci(tp, tpl, "radio")) {
      flags |= CAPY_DL_INPUT_RADIO;
    } else {
      flags |= CAPY_DL_INPUT_TEXT;
    }
    if (capy_dom_find_attr(c->dom, en, "checked", NULL, NULL)) {
      flags |= CAPY_DL_INPUT_CHECKED;
    }
    if (capy_dom_find_attr(c->dom, en, "disabled", NULL, NULL)) {
      flags |= CAPY_DL_INPUT_DISABLED;
    }
    dl_resolve_form_action(c, box->dom_node, &uoff, &ulen, &flags);

    if (emit_btn) {
      size_t nidx = dl_new_node(c->out, CAPY_DL_BUTTON, box->x, box->y,
                                box->width, box->height);
      if (nidx == DL_NONE) return;
      c->out->nodes[nidx].dom_node = box->dom_node;
      c->out->nodes[nidx].url_off = uoff;
      c->out->nodes[nidx].url_len = ulen;
      c->out->nodes[nidx].media_flags = flags;
      if (capy_dom_find_attr(c->dom, en, "value", &voff, &vlen) && vlen > 0) {
        size_t o = 0, l = 0;
        dl_intern_raw(c->out, c->dom->strings + voff, vlen, &o, &l);
        c->out->nodes[nidx].text_off = o;
        c->out->nodes[nidx].text_len = l;
      } else {
        const char *def = (flags & CAPY_DL_INPUT_SUBMIT) ? "Submit" : "Button";
        size_t o = 0, l = 0;
        dl_intern_raw(c->out, def, strlen(def), &o, &l);
        c->out->nodes[nidx].text_off = o;
        c->out->nodes[nidx].text_len = l;
      }
      if (capy_dom_find_attr(c->dom, en, "name", &loff, &llen) && llen > 0) {
        size_t o = 0, l = 0;
        dl_intern_raw(c->out, c->dom->strings + loff, llen, &o, &l);
        c->out->nodes[nidx].label_off = o;
        c->out->nodes[nidx].label_len = l;
      }
      return;
    }
    {
      size_t nidx = dl_new_node(c->out, CAPY_DL_INPUT, box->x, box->y,
                                box->width, box->height);
      if (nidx == DL_NONE) return;
      c->out->nodes[nidx].dom_node = box->dom_node;
      c->out->nodes[nidx].url_off = uoff;
      c->out->nodes[nidx].url_len = ulen;
      c->out->nodes[nidx].media_flags = flags;
      if ((capy_dom_find_attr(c->dom, en, "placeholder", &loff, &llen) &&
           llen > 0) ||
          (capy_dom_find_attr(c->dom, en, "aria-label", &loff, &llen) &&
           llen > 0) ||
          (capy_dom_find_attr(c->dom, en, "name", &loff, &llen) && llen > 0)) {
        size_t o = 0, l = 0;
        dl_intern_raw(c->out, c->dom->strings + loff, llen, &o, &l);
        c->out->nodes[nidx].label_off = o;
        c->out->nodes[nidx].label_len = l;
      }
      if (capy_dom_find_attr(c->dom, en, "value", &voff, &vlen) && vlen > 0) {
        size_t o = 0, l = 0;
        dl_intern_raw(c->out, c->dom->strings + voff, vlen, &o, &l);
        c->out->nodes[nidx].text_off = o;
        c->out->nodes[nidx].text_len = l;
      }
      return;
    }
  }

  if (is_textarea) {
    char tbuf[512];
    size_t nidx;
    flags = CAPY_DL_INPUT_TEXTAREA;
    if (capy_dom_find_attr(c->dom, en, "disabled", NULL, NULL)) {
      flags |= CAPY_DL_INPUT_DISABLED;
    }
    dl_resolve_form_action(c, box->dom_node, &uoff, &ulen, &flags);
    nidx = dl_new_node(c->out, CAPY_DL_INPUT, box->x, box->y, box->width,
                       box->height);
    if (nidx == DL_NONE) return;
    c->out->nodes[nidx].dom_node = box->dom_node;
    c->out->nodes[nidx].url_off = uoff;
    c->out->nodes[nidx].url_len = ulen;
    c->out->nodes[nidx].media_flags = flags;
    if ((capy_dom_find_attr(c->dom, en, "placeholder", &loff, &llen) &&
         llen > 0) ||
        (capy_dom_find_attr(c->dom, en, "name", &loff, &llen) && llen > 0)) {
      size_t o = 0, l = 0;
      dl_intern_raw(c->out, c->dom->strings + loff, llen, &o, &l);
      c->out->nodes[nidx].label_off = o;
      c->out->nodes[nidx].label_len = l;
    }
    if (capy_dom_find_attr(c->dom, en, "value", &voff, &vlen) && vlen > 0) {
      size_t o = 0, l = 0;
      dl_intern_raw(c->out, c->dom->strings + voff, vlen, &o, &l);
      c->out->nodes[nidx].text_off = o;
      c->out->nodes[nidx].text_len = l;
    } else {
      size_t got = capy_dom_get_text(c->dom, box->dom_node, tbuf, sizeof(tbuf));
      if (got > 0) {
        size_t o = 0, l = 0;
        dl_intern_raw(c->out, tbuf, got, &o, &l);
        c->out->nodes[nidx].text_off = o;
        c->out->nodes[nidx].text_len = l;
      }
    }
    return;
  }

  if (is_button) {
    char tbuf[256];
    size_t got, nidx;
    int is_sub = 1;
    if (capy_dom_find_attr(c->dom, en, "type", &toff, &tlen) && tlen > 0) {
      if (!dl_ascii_eq_ci(c->dom->strings + toff, tlen, "submit")) is_sub = 0;
    }
    if (is_sub) flags |= CAPY_DL_NODE_FLAG_SUBMIT;
    if (capy_dom_find_attr(c->dom, en, "disabled", NULL, NULL)) {
      flags |= CAPY_DL_INPUT_DISABLED;
    }
    dl_resolve_form_action(c, box->dom_node, &uoff, &ulen, &flags);
    nidx = dl_new_node(c->out, CAPY_DL_BUTTON, box->x, box->y, box->width,
                       box->height);
    if (nidx == DL_NONE) return;
    c->out->nodes[nidx].dom_node = box->dom_node;
    c->out->nodes[nidx].url_off = uoff;
    c->out->nodes[nidx].url_len = ulen;
    c->out->nodes[nidx].media_flags = flags;
    got = capy_dom_get_text(c->dom, box->dom_node, tbuf, sizeof(tbuf));
    if (got > 0) {
      size_t o = 0, l = 0;
      dl_intern_text(c->out, tbuf, got, &o, &l);
      c->out->nodes[nidx].text_off = o;
      c->out->nodes[nidx].text_len = l;
    } else if ((capy_dom_find_attr(c->dom, en, "value", &voff, &vlen) &&
                vlen > 0) ||
               (capy_dom_find_attr(c->dom, en, "aria-label", &voff, &vlen) &&
                vlen > 0)) {
      size_t o = 0, l = 0;
      dl_intern_raw(c->out, c->dom->strings + voff, vlen, &o, &l);
      c->out->nodes[nidx].text_off = o;
      c->out->nodes[nidx].text_len = l;
    }
    if (capy_dom_find_attr(c->dom, en, "name", &loff, &llen) && llen > 0) {
      size_t o = 0, l = 0;
      dl_intern_raw(c->out, c->dom->strings + loff, llen, &o, &l);
      c->out->nodes[nidx].label_off = o;
      c->out->nodes[nidx].label_len = l;
    }
  }
}

static void dl_emit_element(struct dl_ctx *c, const struct capy_layout_box *box,
                            const struct capy_dom_node *en) {
  const struct capy_css_computed *cs = &c->casc->styles[box->dom_node];

  if (cs->set[CAPY_CSS_PROP_BACKGROUND_COLOR]) {
    size_t coff = 0;
    size_t clen = 0;
    size_t nidx;
    dl_intern_raw(c->out,
                  c->sheet->strings + cs->value_off[CAPY_CSS_PROP_BACKGROUND_COLOR],
                  cs->value_len[CAPY_CSS_PROP_BACKGROUND_COLOR], &coff, &clen);
    nidx = dl_new_node(c->out, CAPY_DL_RECT, box->x, box->y, box->width,
                       box->height);
    if (nidx != DL_NONE) {
      c->out->nodes[nidx].color_off = coff;
      c->out->nodes[nidx].color_len = clen;
      c->out->nodes[nidx].dom_node = box->dom_node;
    }
  }

  if (strcmp(en->name, "input") == 0 || strcmp(en->name, "textarea") == 0 ||
      strcmp(en->name, "button") == 0) {
    dl_emit_input_or_button(c, box, en);
    return;
  }

  if (strcmp(en->name, "canvas") == 0) {
    size_t nidx = dl_new_node(c->out, CAPY_DL_CANVAS, box->x, box->y,
                              box->width, box->height);
    if (nidx != DL_NONE) {
      size_t loff = 0, llen = 0;
      c->out->nodes[nidx].dom_node = box->dom_node;
      if ((capy_dom_find_attr(c->dom, en, "id", &loff, &llen) && llen > 0) ||
          (capy_dom_find_attr(c->dom, en, "aria-label", &loff, &llen) &&
           llen > 0)) {
        size_t o = 0, l = 0;
        dl_intern_raw(c->out, c->dom->strings + loff, llen, &o, &l);
        c->out->nodes[nidx].label_off = o;
        c->out->nodes[nidx].label_len = l;
      }
    }
    return;
  }

  if (strcmp(en->name, "hr") == 0) {
    size_t nidx = dl_new_node(c->out, CAPY_DL_HR, box->x, box->y, box->width,
                              box->height);
    if (nidx != DL_NONE) {
      c->out->nodes[nidx].dom_node = box->dom_node;
    }
    return;
  }

  if (strcmp(en->name, "img") == 0) {
    size_t nidx = dl_new_node(c->out, CAPY_DL_IMAGE, box->x, box->y, box->width,
                              box->height);
    if (nidx != DL_NONE) {
      size_t aoff = 0;
      size_t alen = 0;
      size_t soff = 0;
      size_t slen = 0;
      c->out->nodes[nidx].dom_node = box->dom_node;
      if (capy_dom_find_attr(c->dom, en, "alt", &aoff, &alen) && alen > 0) {
        size_t loff = 0;
        size_t llen = 0;
        dl_intern_raw(c->out, c->dom->strings + aoff, alen, &loff, &llen);
        c->out->nodes[nidx].label_off = loff;
        c->out->nodes[nidx].label_len = llen;
      }
      /* Resolve src (or lazy data-src fallback) or pass through data:image/. */
      if ((capy_dom_find_attr(c->dom, en, "src", &soff, &slen) && slen > 0) ||
          (capy_dom_find_attr(c->dom, en, "data-src", &soff, &slen) &&
           slen > 0)) {
        size_t uoff = 0;
        size_t ulen = 0;
        dl_resolve_media_url(c, c->dom->strings + soff, slen, &uoff, &ulen);
        c->out->nodes[nidx].url_off = uoff;
        c->out->nodes[nidx].url_len = ulen;
      }
    }
  }

  if (strcmp(en->name, "video") == 0) {
    size_t nidx = dl_new_node(c->out, CAPY_DL_VIDEO, box->x, box->y, box->width,
                              box->height);
    if (nidx != DL_NONE) {
      size_t soff = 0;
      size_t slen = 0;
      size_t poff = 0;
      size_t plen = 0;
      size_t loff = 0;
      size_t llen = 0;
      uint32_t mflags = 0u;
      c->out->nodes[nidx].dom_node = box->dom_node;
      if (dl_find_video_src(c->dom, en, &soff, &slen)) {
        size_t uoff = 0;
        size_t ulen = 0;
        dl_resolve_media_url(c, c->dom->strings + soff, slen, &uoff, &ulen);
        c->out->nodes[nidx].url_off = uoff;
        c->out->nodes[nidx].url_len = ulen;
      }
      if (capy_dom_find_attr(c->dom, en, "poster", &poff, &plen) && plen > 0) {
        size_t puoff = 0;
        size_t pulen = 0;
        dl_resolve_media_url(c, c->dom->strings + poff, plen, &puoff, &pulen);
        c->out->nodes[nidx].poster_off = puoff;
        c->out->nodes[nidx].poster_len = pulen;
      }
      if ((capy_dom_find_attr(c->dom, en, "aria-label", &loff, &llen) &&
           llen > 0) ||
          (capy_dom_find_attr(c->dom, en, "title", &loff, &llen) && llen > 0)) {
        size_t out_off = 0;
        size_t out_len = 0;
        dl_intern_raw(c->out, c->dom->strings + loff, llen, &out_off, &out_len);
        c->out->nodes[nidx].label_off = out_off;
        c->out->nodes[nidx].label_len = out_len;
      }
      if (capy_dom_find_attr(c->dom, en, "controls", NULL, NULL)) {
        mflags |= CAPY_DL_MEDIA_CONTROLS;
      }
      if (capy_dom_find_attr(c->dom, en, "autoplay", NULL, NULL)) {
        mflags |= CAPY_DL_MEDIA_AUTOPLAY;
      }
      if (capy_dom_find_attr(c->dom, en, "loop", NULL, NULL)) {
        mflags |= CAPY_DL_MEDIA_LOOP;
      }
      if (capy_dom_find_attr(c->dom, en, "muted", NULL, NULL)) {
        mflags |= CAPY_DL_MEDIA_MUTED;
      }
      c->out->nodes[nidx].media_flags = mflags;
    }
  }

  if (strcmp(en->name, "a") == 0) {
    size_t hoff = 0;
    size_t hlen = 0;
    if (capy_dom_find_attr(c->dom, en, "href", &hoff, &hlen) && hlen > 0 &&
        hlen <= CAPY_URL_MAX_LEN) {
      char hbuf[CAPY_URL_MAX_LEN + 1];
      struct capy_url url;
      memcpy(hbuf, c->dom->strings + hoff, hlen);
      hbuf[hlen] = '\0';
      int is_capy_scheme = dl_ascii_starts_with_ci(hbuf, hlen, "capy://");
      int allow_capy = 0;
      if (is_capy_scheme && c->base_url) {
        size_t blen = strlen(c->base_url);
        if (dl_ascii_starts_with_ci(c->base_url, blen, "capy://") ||
            dl_ascii_starts_with_ci(c->base_url, blen, "http://start.capyos/") ||
            dl_ascii_starts_with_ci(c->base_url, blen, "https://start.capyos/")) {
          allow_capy = 1;
        }
      }
      if (is_capy_scheme && !allow_capy) {
        /* External origins cannot link to privileged internal capy:// actions. */
      } else if (dl_ascii_starts_with_ci(hbuf, hlen, "javascript:") ||
                 dl_ascii_starts_with_ci(hbuf, hlen, "vbscript:") ||
                 dl_ascii_starts_with_ci(hbuf, hlen, "data:") ||
                 dl_ascii_starts_with_ci(hbuf, hlen, "file:")) {
        /* Block dangerous link schemes at display-list emission. */
      } else if (allow_capy ||
                 capy_url_parse(hbuf, c->base_url, &url, NULL) == CAPY_URL_OK) {
        char ubuf[CAPY_URL_MAX_LEN + 1];
        int sl;
        if (allow_capy) {
          memcpy(ubuf, hbuf, hlen + 1u);
          sl = (int)hlen;
        } else {
          sl = capy_url_serialize(&url, ubuf, sizeof(ubuf));
        }
        if (sl >= 0) {
          size_t uoff = 0;
          size_t ulen = 0;
          size_t nidx;
          dl_intern_raw(c->out, ubuf, (size_t)sl, &uoff, &ulen);
          nidx = dl_new_node(c->out, CAPY_DL_LINK, box->x, box->y, box->width,
                             box->height);
          if (nidx != DL_NONE) {
            size_t doff = 0, dlen = 0;
            c->out->nodes[nidx].url_off = uoff;
            c->out->nodes[nidx].url_len = ulen;
            c->out->nodes[nidx].dom_node = box->dom_node;
            if (capy_dom_find_attr(c->dom, en, "download", &doff, &dlen)) {
              c->out->nodes[nidx].media_flags |= CAPY_DL_NODE_FLAG_DOWNLOAD;
              if (dlen > 0) {
                size_t lo = 0, ll = 0;
                dl_intern_raw(c->out, c->dom->strings + doff, dlen, &lo, &ll);
                c->out->nodes[nidx].label_off = lo;
                c->out->nodes[nidx].label_len = ll;
              }
            }
          }
        }
      }
    }
  }
}

static void dl_emit_box(struct dl_ctx *c, size_t box_idx) {
  const struct capy_layout_box *box = &c->layout->boxes[box_idx];
  size_t child;

  if (box->kind == CAPY_LAYOUT_TEXT) {
    dl_emit_text(c, box);
    return;
  }

  {
    const struct capy_dom_node *en = &c->dom->nodes[box->dom_node];
    if (en->type == CAPY_DOM_ELEMENT) {
      dl_emit_element(c, box, en);
    }
  }

  child = box->first_child;
  while (child != CAPY_LAYOUT_NONE) {
    dl_emit_box(c, child);
    child = c->layout->boxes[child].next_sibling;
  }
}

int capy_displaylist(const struct capy_dom_doc *dom,
                     const struct capy_css_stylesheet *sheet,
                     const struct capy_css_cascade *casc,
                     const struct capy_layout_tree *layout, const char *base_url,
                     struct capy_dl *out) {
  if (!dom || !sheet || !casc || !layout || !out) {
    return CAPY_DL_ERR_NULL;
  }
  out->version = CAPY_DL_VERSION;
  out->node_count = 0;
  out->string_len = 0;
  out->truncated = 0;
  out->warnings.count = 0;
  out->content_width = layout->viewport_width;
  out->content_height = layout->content_height;

  if (layout->root != CAPY_LAYOUT_NONE) {
    struct dl_ctx c;
    c.dom = dom;
    c.sheet = sheet;
    c.casc = casc;
    c.layout = layout;
    c.base_url = base_url;
    c.out = out;
    dl_emit_box(&c, layout->root);
  }
  return CAPY_DL_OK;
}

const char *capy_dl_node_kind_name(enum capy_dl_node_kind k) {
  switch (k) {
    case CAPY_DL_TEXT:
      return "text";
    case CAPY_DL_RECT:
      return "rect";
    case CAPY_DL_IMAGE:
      return "image";
    case CAPY_DL_LINK:
      return "link";
    case CAPY_DL_VIDEO:
      return "video";
    case CAPY_DL_INPUT:
      return "input";
    case CAPY_DL_BUTTON:
      return "button";
    case CAPY_DL_CANVAS:
      return "canvas";
    case CAPY_DL_HR:
      return "hr";
  }
  return "unknown";
}

const char *capy_dl_warning_name(enum capy_dl_warning w) {
  switch (w) {
    case CAPY_DL_WARN_NODE_BUDGET:
      return "NODE_BUDGET";
    case CAPY_DL_WARN_STRING_BUDGET:
      return "STRING_BUDGET";
  }
  return "UNKNOWN";
}
