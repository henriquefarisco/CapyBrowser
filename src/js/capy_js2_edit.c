/*
 * CapyJS 2.0 (P17b, Etapa 16B): UTF-16 DOM offsets, Range/Selection across
 * multiple text nodes, Shift+Arrow selection extension, cancelable
 * beforeinput/input events, and bounded undo/redo stack for contentEditable.
 * Pure freestanding C11, zero host libc malloc/stdio.
 */
#include "capy_js2.h"

#include <string.h>

#define J2_EDIT_UNDO_MAX 32u
#define J2_EDIT_SNAP_MAX 2048u

struct j2_edit_snap {
  int valid;
  size_t host;
  size_t leaf;
  size_t offset;
  size_t len;
  char text[J2_EDIT_SNAP_MAX];
};

struct j2_edit_history {
  struct j2_edit_snap undo[J2_EDIT_UNDO_MAX];
  size_t undo_len;
  struct j2_edit_snap redo[J2_EDIT_UNDO_MAX];
  size_t redo_len;
};

/* ---- UTF-8 <-> UTF-16 offset conversion ---------------------------------- */

static size_t ed_utf8_step(const char *s, size_t len, size_t off, uint32_t *cp) {
  unsigned char b0;
  if (off >= len) { if (cp) *cp = 0u; return 0u; }
  b0 = (unsigned char)s[off];
  if (b0 < 0x80u) {
    if (cp) *cp = b0;
    return 1u;
  }
  if ((b0 & 0xE0u) == 0xC0u && off + 1u < len) {
    if (cp) *cp = ((uint32_t)(b0 & 0x1Fu) << 6) | ((uint32_t)s[off + 1u] & 0x3Fu);
    return 2u;
  }
  if ((b0 & 0xF0u) == 0xE0u && off + 2u < len) {
    if (cp)
      *cp = ((uint32_t)(b0 & 0x0Fu) << 12) |
            (((uint32_t)s[off + 1u] & 0x3Fu) << 6) |
            ((uint32_t)s[off + 2u] & 0x3Fu);
    return 3u;
  }
  if ((b0 & 0xF8u) == 0xF0u && off + 3u < len) {
    if (cp)
      *cp = ((uint32_t)(b0 & 0x07u) << 18) |
            (((uint32_t)s[off + 1u] & 0x3Fu) << 12) |
            (((uint32_t)s[off + 2u] & 0x3Fu) << 6) |
            ((uint32_t)s[off + 3u] & 0x3Fu);
    return 4u;
  }
  if (cp) *cp = 0xFFFDu;
  return 1u;
}

size_t j2_utf8_to_utf16_off(const char *s, size_t byte_len, size_t byte_off) {
  size_t p = 0u, u16 = 0u;
  if (!s) return 0u;
  if (byte_off > byte_len) byte_off = byte_len;
  while (p < byte_off) {
    uint32_t cp = 0u;
    size_t step = ed_utf8_step(s, byte_len, p, &cp);
    if (step == 0u) break;
    p += step;
    u16 += (cp >= 0x10000u) ? 2u : 1u;
  }
  return u16;
}

size_t j2_utf16_to_utf8_off(const char *s, size_t byte_len, size_t utf16_off) {
  size_t p = 0u, u16 = 0u;
  if (!s) return 0u;
  while (p < byte_len && u16 < utf16_off) {
    uint32_t cp = 0u;
    size_t step = ed_utf8_step(s, byte_len, p, &cp);
    size_t w16;
    if (step == 0u) break;
    w16 = (cp >= 0x10000u) ? 2u : 1u;
    if (u16 + w16 > utf16_off) break;
    p += step;
    u16 += w16;
  }
  return p;
}

size_t j2_utf16_len(const char *s, size_t byte_len) {
  return j2_utf8_to_utf16_off(s, byte_len, byte_len);
}

static size_t ed_utf8_prev(const char *s, size_t off) {
  size_t p;
  if (off == 0u) return 0u;
  p = off - 1u;
  while (p > 0u && (((unsigned char)s[p]) & 0xC0u) == 0x80u) p--;
  return p;
}

static size_t ed_utf8_next(const char *s, size_t len, size_t off) {
  size_t p;
  if (off >= len) return len;
  p = off + 1u;
  while (p < len && (((unsigned char)s[p]) & 0xC0u) == 0x80u) p++;
  return p;
}

/* ---- DOM tree text-leaf traversal helpers -------------------------------- */

static int ed_is_descendant(const struct capy_dom_doc *doc, size_t anc, size_t n) {
  size_t cur = n, depth = 0u;
  while (cur != CAPY_DOM_NONE && cur < doc->node_count && depth++ <= CAPY_DOM_MAX_DEPTH) {
    if (cur == anc) return 1;
    cur = doc->nodes[cur].parent;
  }
  return 0;
}

static size_t ed_first_leaf(const struct capy_dom_doc *doc, size_t root, size_t d) {
  size_t c;
  if (!doc || root == CAPY_DOM_NONE || root >= doc->node_count || d > CAPY_DOM_MAX_DEPTH)
    return CAPY_DOM_NONE;
  if (doc->nodes[root].type == CAPY_DOM_TEXT) return root;
  c = doc->nodes[root].first_child;
  while (c != CAPY_DOM_NONE && c < doc->node_count) {
    size_t f = ed_first_leaf(doc, c, d + 1u);
    if (f != CAPY_DOM_NONE) return f;
    c = doc->nodes[c].next_sibling;
  }
  return CAPY_DOM_NONE;
}

static size_t ed_last_leaf(const struct capy_dom_doc *doc, size_t root, size_t d) {
  size_t c, best = CAPY_DOM_NONE;
  if (!doc || root == CAPY_DOM_NONE || root >= doc->node_count || d > CAPY_DOM_MAX_DEPTH)
    return CAPY_DOM_NONE;
  if (doc->nodes[root].type == CAPY_DOM_TEXT) return root;
  c = doc->nodes[root].first_child;
  while (c != CAPY_DOM_NONE && c < doc->node_count) {
    size_t f = ed_last_leaf(doc, c, d + 1u);
    if (f != CAPY_DOM_NONE) best = f;
    c = doc->nodes[c].next_sibling;
  }
  return best;
}

static size_t ed_adj_leaf(const struct capy_dom_doc *doc, size_t scope,
                          size_t target, int want_next) {
  size_t cur = target, depth = 0u;
  while (cur != CAPY_DOM_NONE && cur != scope && cur < doc->node_count &&
         depth++ <= CAPY_DOM_MAX_DEPTH) {
    if (want_next) {
      size_t s = doc->nodes[cur].next_sibling;
      while (s != CAPY_DOM_NONE && s < doc->node_count) {
        size_t f = ed_first_leaf(doc, s, 0u);
        if (f != CAPY_DOM_NONE) return f;
        s = doc->nodes[s].next_sibling;
      }
    } else {
      size_t par = doc->nodes[cur].parent;
      if (par != CAPY_DOM_NONE && par < doc->node_count) {
        size_t c = doc->nodes[par].first_child, prev = CAPY_DOM_NONE;
        while (c != CAPY_DOM_NONE && c < doc->node_count && c != cur) {
          size_t l = ed_last_leaf(doc, c, 0u);
          if (l != CAPY_DOM_NONE) prev = l;
          c = doc->nodes[c].next_sibling;
        }
        if (prev != CAPY_DOM_NONE) return prev;
      }
    }
    cur = doc->nodes[cur].parent;
  }
  return CAPY_DOM_NONE;
}

/* Order compare of two text leaves in document order (<0, 0, >0). */
static void ed_doc_order_walk(const struct capy_dom_doc *doc, size_t cur,
                              size_t a, size_t b, int *pos_a, int *pos_b,
                              int *seq, size_t d) {
  size_t c;
  if (cur == CAPY_DOM_NONE || cur >= doc->node_count || d > CAPY_DOM_MAX_DEPTH) return;
  if (*pos_a >= 0 && *pos_b >= 0) return;
  if (cur == a) *pos_a = (*seq)++;
  if (cur == b) *pos_b = (*seq)++;
  c = doc->nodes[cur].first_child;
  while (c != CAPY_DOM_NONE && c < doc->node_count) {
    ed_doc_order_walk(doc, c, a, b, pos_a, pos_b, seq, d + 1u);
    c = doc->nodes[c].next_sibling;
  }
}

static void ed_norm_endpoints(const struct capy_dom_doc *doc,
                              size_t *sn, size_t *so, size_t *en, size_t *eo) {
  int pa = -1, pb = -1, seq = 0;
  ed_doc_order_walk(doc, doc->root, *sn, *en, &pa, &pb, &seq, 0u);
  if (pa > pb || (pa == pb && *so > *eo)) {
    size_t tn = *sn, to = *so;
    *sn = *en; *so = *eo;
    *en = tn; *eo = to;
  }
}

static void ed_collect_span_walk(const struct capy_dom_doc *doc, size_t cur,
                                 size_t sn, size_t so, size_t en, size_t eo,
                                 int *state, char *out, size_t cap,
                                 size_t *olen, int do_delete, size_t d) {
  size_t c;
  if (cur == CAPY_DOM_NONE || cur >= doc->node_count || d > CAPY_DOM_MAX_DEPTH || *state == 2)
    return;
  if (doc->nodes[cur].type == CAPY_DOM_TEXT) {
    struct capy_dom_node *nd = (struct capy_dom_node *)&doc->nodes[cur];
    if (nd->text_off <= doc->string_len && nd->text_len <= doc->string_len - nd->text_off) {
      const char *src = doc->strings + nd->text_off;
      size_t s0 = 0u, s1 = nd->text_len;
      int active = 0;
      if (*state == 0 && cur == sn) {
        s0 = so <= nd->text_len ? so : nd->text_len;
        *state = 1;
        active = 1;
      } else if (*state == 1) {
        active = 1;
      }
      if (*state == 1 && cur == en) {
        s1 = eo <= nd->text_len ? eo : nd->text_len;
        *state = 2;
      }
      if (active && s1 >= s0) {
        size_t take = s1 - s0;
        if (out && olen && cap > 0u) {
          size_t room = (*olen + 1u < cap) ? (cap - 1u - *olen) : 0u;
          size_t cp = take < room ? take : room;
          if (cp > 0u) { memcpy(out + *olen, src + s0, cp); *olen += cp; out[*olen] = '\0'; }
        }
        if (do_delete && take > 0u) {
          size_t nlen = s0 + (nd->text_len - s1);
          struct capy_dom_doc *mdoc = (struct capy_dom_doc *)doc;
          if (nlen == 0u) {
            nd->text_len = 0u;
          } else if (nlen <= CAPY_DOM_STRING_ARENA - mdoc->string_len) {
            char *dst = mdoc->strings + mdoc->string_len;
            if (s0 > 0u) memcpy(dst, src, s0);
            if (s1 < nd->text_len) memcpy(dst + s0, src + s1, nd->text_len - s1);
            nd->text_off = mdoc->string_len;
            nd->text_len = nlen;
            mdoc->string_len += nlen;
          }
        }
      }
    }
    return;
  }
  c = doc->nodes[cur].first_child;
  while (c != CAPY_DOM_NONE && c < doc->node_count) {
    ed_collect_span_walk(doc, c, sn, so, en, eo, state, out, cap, olen, do_delete, d + 1u);
    c = doc->nodes[c].next_sibling;
  }
}

static size_t ed_read_span(const struct capy_dom_doc *doc, size_t sn, size_t so,
                           size_t en, size_t eo, char *out, size_t cap) {
  int state = 0;
  size_t olen = 0u;
  if (out && cap > 0u) out[0] = '\0';
  if (!doc || sn == CAPY_DOM_NONE || en == CAPY_DOM_NONE) return 0u;
  ed_norm_endpoints(doc, &sn, &so, &en, &eo);
  ed_collect_span_walk(doc, doc->root, sn, so, en, eo, &state, out, cap, &olen, 0, 0u);
  return olen;
}

static void ed_sync_sel_text(struct j2_vm *vm) {
  if (!vm || !vm->doc || !vm->sel_has_range) {
    if (vm) vm->selection_text[0] = '\0';
    return;
  }
  (void)ed_read_span(vm->doc, vm->sel_start_node, vm->sel_start_off,
                     vm->sel_end_node, vm->sel_end_off,
                     vm->selection_text, sizeof(vm->selection_text));
}

/* ---- Undo / Redo history ------------------------------------------------- */

static struct j2_edit_history *ed_hist(struct j2_vm *vm) {
  if (!vm->edit_hist) {
    vm->edit_hist = (struct j2_edit_history *)j2_raw_alloc(vm, sizeof(*vm->edit_hist));
    if (vm->edit_hist) memset(vm->edit_hist, 0, sizeof(*vm->edit_hist));
  }
  return vm->edit_hist;
}

void j2_edit_history_destroy(struct j2_vm *vm) {
  if (!vm || !vm->edit_hist) return;
  j2_raw_free(vm, vm->edit_hist, sizeof(*vm->edit_hist));
  vm->edit_hist = NULL;
}

static int ed_capture_snap(const struct j2_vm *vm, size_t host, size_t leaf,
                           size_t off, struct j2_edit_snap *sn) {
  memset(sn, 0, sizeof(*sn));
  if (!vm->doc || leaf == CAPY_DOM_NONE || leaf >= vm->doc->node_count) return 0;
  {
    const struct capy_dom_node *nd = &vm->doc->nodes[leaf];
    if (nd->type != CAPY_DOM_TEXT || nd->text_off > vm->doc->string_len ||
        nd->text_len > vm->doc->string_len - nd->text_off ||
        nd->text_len > J2_EDIT_SNAP_MAX)
      return 0;
    sn->valid = 1;
    sn->host = host;
    sn->leaf = leaf;
    sn->offset = off <= nd->text_len ? off : nd->text_len;
    sn->len = nd->text_len;
    if (nd->text_len > 0u) memcpy(sn->text, vm->doc->strings + nd->text_off, nd->text_len);
  }
  return 1;
}

static void ed_push_undo(struct j2_vm *vm, size_t host, size_t leaf, size_t off) {
  struct j2_edit_history *h = ed_hist(vm);
  struct j2_edit_snap sn;
  if (!h || !ed_capture_snap(vm, host, leaf, off, &sn)) return;
  if (h->undo_len >= J2_EDIT_UNDO_MAX) {
    memmove(&h->undo[0], &h->undo[1], (J2_EDIT_UNDO_MAX - 1u) * sizeof(sn));
    h->undo_len = J2_EDIT_UNDO_MAX - 1u;
  }
  h->undo[h->undo_len++] = sn;
  h->redo_len = 0u;
}

static int ed_fire_input_ev(struct j2_vm *vm, const char *ev_name, size_t host,
                            const char *input_type, const char *data, size_t dlen,
                            int cancelable) {
  struct j2_obj *ev = j2_obj_new(vm, NULL);
  if (!ev) return 0;
  ev->ev_bubbles = 1u;
  j2_obj_set_c(vm, ev, "cancelable", j2_v_bool(cancelable));
  j2_obj_set_c(vm, ev, "inputType", j2_v_str(j2_str_c(vm, input_type ? input_type : "insertText")));
  j2_obj_set_c(vm, ev, "data", (data && dlen > 0u) ? j2_v_str(j2_str_new(vm, data, dlen)) : j2_v_null());
  (void)j2_dispatch_event_obj(vm, ev_name, host, ev);
  return ev->ev_prevented ? 1 : 0;
}

static int ed_apply_snap(struct j2_vm *vm, const struct j2_edit_snap *sn,
                         const char *input_type) {
  struct capy_dom_doc *doc = vm->doc;
  struct capy_dom_node *tn;
  if (!sn->valid || sn->leaf >= doc->node_count || doc->nodes[sn->leaf].type != CAPY_DOM_TEXT)
    return 0;
  if (ed_fire_input_ev(vm, "beforeinput", sn->host, input_type, NULL, 0u, 1))
    return 0;
  tn = &doc->nodes[sn->leaf];
  if (sn->len == 0u) {
    tn->text_len = 0u;
  } else {
    if (sn->len > CAPY_DOM_STRING_ARENA - doc->string_len) return 0;
    memcpy(doc->strings + doc->string_len, sn->text, sn->len);
    tn->text_off = doc->string_len;
    tn->text_len = sn->len;
    doc->string_len += sn->len;
  }
  vm->active_edit_node = sn->host;
  vm->edit_text_node = sn->leaf;
  vm->edit_offset = sn->offset;
  vm->dom_dirty = 1;
  vm->style_dirty = 1;
  vm->edit_busy = 1;
  j2_notify_mutation(vm, sn->host);
  (void)ed_fire_input_ev(vm, "input", sn->host, input_type, NULL, 0u, 0);
  vm->edit_busy = 0;
  return 1;
}

int j2_edit_undo(struct j2_vm *vm) {
  struct j2_edit_history *h;
  struct j2_edit_snap prev, cur;
  if (!vm || !vm->doc || vm->edit_busy || !vm->edit_hist || vm->edit_hist->undo_len == 0u)
    return 0;
  h = vm->edit_hist;
  prev = h->undo[h->undo_len - 1u];
  (void)ed_capture_snap(vm, prev.host, prev.leaf, vm->edit_offset, &cur);
  if (!ed_apply_snap(vm, &prev, "historyUndo")) return 0;
  h->undo_len--;
  if (cur.valid && h->redo_len < J2_EDIT_UNDO_MAX)
    h->redo[h->redo_len++] = cur;
  return 1;
}

int j2_edit_redo(struct j2_vm *vm) {
  struct j2_edit_history *h;
  struct j2_edit_snap nxt, cur;
  if (!vm || !vm->doc || vm->edit_busy || !vm->edit_hist || vm->edit_hist->redo_len == 0u)
    return 0;
  h = vm->edit_hist;
  nxt = h->redo[h->redo_len - 1u];
  (void)ed_capture_snap(vm, nxt.host, nxt.leaf, vm->edit_offset, &cur);
  if (!ed_apply_snap(vm, &nxt, "historyRedo")) return 0;
  h->redo_len--;
  if (cur.valid && h->undo_len < J2_EDIT_UNDO_MAX)
    h->undo[h->undo_len++] = cur;
  return 1;
}

size_t j2_edit_get_utf16_offset(const struct j2_vm *vm) {
  const struct capy_dom_node *tn;
  if (!vm || !vm->doc || vm->edit_text_node == CAPY_DOM_NONE ||
      vm->edit_text_node >= vm->doc->node_count)
    return 0u;
  tn = &vm->doc->nodes[vm->edit_text_node];
  if (tn->type != CAPY_DOM_TEXT || tn->text_off > vm->doc->string_len ||
      tn->text_len > vm->doc->string_len - tn->text_off)
    return 0u;
  return j2_utf8_to_utf16_off(vm->doc->strings + tn->text_off, tn->text_len,
                              vm->edit_offset);
}

int j2_edit_set_utf16_offset(struct j2_vm *vm, size_t utf16_off) {
  const struct capy_dom_node *tn;
  if (!vm || !vm->doc || vm->edit_text_node == CAPY_DOM_NONE ||
      vm->edit_text_node >= vm->doc->node_count)
    return 0;
  tn = &vm->doc->nodes[vm->edit_text_node];
  if (tn->type != CAPY_DOM_TEXT || tn->text_off > vm->doc->string_len ||
      tn->text_len > vm->doc->string_len - tn->text_off)
    return 0;
  vm->edit_offset = j2_utf16_to_utf8_off(vm->doc->strings + tn->text_off,
                                         tn->text_len, utf16_off);
  return 1;
}

int j2_edit_text_ex(struct j2_vm *vm, const char *text, size_t len,
                    int backspace, const char *input_type, int record_undo) {
  struct capy_dom_doc *doc;
  size_t host, leaf;
  const char *itype = input_type
                          ? input_type
                          : (backspace ? "deleteContentBackward" : "insertText");
  if (!vm || !vm->doc || vm->edit_busy) return 0;
  doc = vm->doc;
  host = j2_edit_host(vm, vm->active_edit_node);
  if (host == CAPY_DOM_NONE) return 0;
  if (ed_fire_input_ev(vm, "beforeinput", host, itype, backspace ? NULL : text,
                       backspace ? 0u : len, 1))
    return 0;

  leaf = vm->edit_text_node;
  if (leaf == CAPY_DOM_NONE || leaf >= doc->node_count ||
      doc->nodes[leaf].type != CAPY_DOM_TEXT ||
      !ed_is_descendant(doc, host, leaf) || j2_edit_host(vm, leaf) != host) {
    leaf = ed_last_leaf(doc, host, 0u);
    vm->edit_text_node = leaf;
    vm->edit_offset = (leaf != CAPY_DOM_NONE) ? doc->nodes[leaf].text_len : 0u;
  }
  if (leaf == CAPY_DOM_NONE) {
    size_t ti;
    if (backspace || !text || len == 0u) return 0;
    if (doc->node_count >= CAPY_DOM_MAX_NODES ||
        len > CAPY_DOM_STRING_ARENA - doc->string_len)
      return 0;
    ti = doc->node_count++;
    memset(&doc->nodes[ti], 0, sizeof(doc->nodes[ti]));
    doc->nodes[ti].type = CAPY_DOM_TEXT;
    doc->nodes[ti].text_off = doc->string_len;
    doc->nodes[ti].text_len = len;
    doc->nodes[ti].parent = CAPY_DOM_NONE;
    doc->nodes[ti].first_child = CAPY_DOM_NONE;
    doc->nodes[ti].last_child = CAPY_DOM_NONE;
    doc->nodes[ti].next_sibling = CAPY_DOM_NONE;
    memcpy(doc->strings + doc->string_len, text, len);
    doc->string_len += len;
    (void)capy_dom_attach_child(doc, host, ti);
    vm->edit_text_node = ti;
    vm->edit_offset = len;
  } else {
    struct capy_dom_node *tn = &doc->nodes[leaf];
    char buf[J2_EDIT_SNAP_MAX];
    const char *src;
    size_t cur_len = tn->text_len, off = vm->edit_offset, out_len = 0u, new_off = 0u;
    if (tn->text_off > doc->string_len || cur_len > doc->string_len - tn->text_off)
      return 0;
    src = doc->strings + tn->text_off;
    if (off > cur_len) off = cur_len;
    if (record_undo) ed_push_undo(vm, host, leaf, off);
    if (backspace) {
      size_t prev;
      if (off == 0u) return 0;
      prev = ed_utf8_prev(src, off);
      if (cur_len - (off - prev) > sizeof(buf)) return 0;
      if (prev > 0u) memcpy(buf, src, prev);
      if (cur_len > off) memcpy(buf + prev, src + off, cur_len - off);
      out_len = prev + (cur_len - off);
      new_off = prev;
    } else {
      size_t avail, take;
      if (!text || len == 0u || cur_len >= sizeof(buf)) return 0;
      avail = sizeof(buf) - cur_len;
      take = len < avail ? len : avail;
      if (off > 0u) memcpy(buf, src, off);
      memcpy(buf + off, text, take);
      if (cur_len > off) memcpy(buf + off + take, src + off, cur_len - off);
      out_len = cur_len + take;
      new_off = off + take;
    }
    if (out_len == 0u) {
      tn->text_len = 0u;
    } else {
      if (out_len > CAPY_DOM_STRING_ARENA - doc->string_len) return 0;
      memcpy(doc->strings + doc->string_len, buf, out_len);
      tn->text_off = doc->string_len;
      tn->text_len = out_len;
      doc->string_len += out_len;
    }
    vm->edit_offset = new_off;
  }
  vm->dom_dirty = 1;
  vm->style_dirty = 1;
  vm->edit_busy = 1;
  j2_notify_mutation(vm, host);
  (void)ed_fire_input_ev(vm, "input", host, itype, backspace ? NULL : text,
                         backspace ? 0u : len, 0);
  vm->edit_busy = 0;
  return 1;
}

int j2_edit_shift_arrow(struct j2_vm *vm, int right) {
  size_t host, leaf, next_leaf;
  const struct capy_dom_node *tn;
  if (!vm || !vm->doc) return 0;
  host = j2_edit_host(vm, vm->active_edit_node);
  if (host == CAPY_DOM_NONE) return 0;
  leaf = vm->edit_text_node;
  if (leaf == CAPY_DOM_NONE || leaf >= vm->doc->node_count ||
      vm->doc->nodes[leaf].type != CAPY_DOM_TEXT)
    return 0;
  if (!vm->sel_has_range) {
    vm->sel_has_range = 1;
    vm->sel_start_node = leaf;
    vm->sel_start_off = vm->edit_offset;
    vm->sel_end_node = leaf;
    vm->sel_end_off = vm->edit_offset;
  }
  tn = &vm->doc->nodes[leaf];
  if (tn->text_off <= vm->doc->string_len && tn->text_len <= vm->doc->string_len - tn->text_off) {
    const char *src = vm->doc->strings + tn->text_off;
    if (right) {
      if (vm->edit_offset < tn->text_len) {
        vm->edit_offset = ed_utf8_next(src, tn->text_len, vm->edit_offset);
      } else {
        next_leaf = ed_adj_leaf(vm->doc, host, leaf, 1);
        if (next_leaf != CAPY_DOM_NONE) {
          vm->edit_text_node = next_leaf;
          vm->edit_offset = 0u;
        }
      }
    } else {
      if (vm->edit_offset > 0u) {
        vm->edit_offset = ed_utf8_prev(src, vm->edit_offset);
      } else {
        next_leaf = ed_adj_leaf(vm->doc, host, leaf, 0);
        if (next_leaf != CAPY_DOM_NONE) {
          vm->edit_text_node = next_leaf;
          vm->edit_offset = vm->doc->nodes[next_leaf].text_len;
        }
      }
    }
  }
  vm->sel_end_node = vm->edit_text_node;
  vm->sel_end_off = vm->edit_offset;
  ed_sync_sel_text(vm);
  return 1;
}

/* ---- DOM Range & Selection helpers --------------------------------------- */

static size_t ed_resolve_offset(const struct capy_dom_doc *doc, size_t node,
                                size_t utf16_off, size_t *out_leaf) {
  if (!doc || node == CAPY_DOM_NONE || node >= doc->node_count) {
    if (out_leaf) *out_leaf = CAPY_DOM_NONE;
    return 0u;
  }
  if (doc->nodes[node].type == CAPY_DOM_TEXT) {
    const struct capy_dom_node *nd = &doc->nodes[node];
    if (out_leaf) *out_leaf = node;
    if (nd->text_off <= doc->string_len && nd->text_len <= doc->string_len - nd->text_off)
      return j2_utf16_to_utf8_off(doc->strings + nd->text_off, nd->text_len, utf16_off);
    return 0u;
  }
  {
    size_t leaf = ed_first_leaf(doc, node, 0u);
    if (out_leaf) *out_leaf = leaf;
    if (leaf != CAPY_DOM_NONE) {
      const struct capy_dom_node *nd = &doc->nodes[leaf];
      if (nd->text_off <= doc->string_len && nd->text_len <= doc->string_len - nd->text_off)
        return j2_utf16_to_utf8_off(doc->strings + nd->text_off, nd->text_len, utf16_off);
    }
  }
  return 0u;
}

static size_t ed_obj_u16_off(const struct j2_vm *vm, size_t leaf, size_t boff) {
  if (!vm->doc || leaf == CAPY_DOM_NONE || leaf >= vm->doc->node_count) return 0u;
  {
    const struct capy_dom_node *nd = &vm->doc->nodes[leaf];
    if (nd->type == CAPY_DOM_TEXT && nd->text_off <= vm->doc->string_len &&
        nd->text_len <= vm->doc->string_len - nd->text_off)
      return j2_utf8_to_utf16_off(vm->doc->strings + nd->text_off, nd->text_len, boff);
  }
  return 0u;
}

static void ed_sync_range_obj(struct j2_vm *vm, struct j2_obj *r,
                              size_t sn, size_t so, size_t en, size_t eo) {
  char buf[1024];
  size_t n = ed_read_span(vm->doc, sn, so, en, eo, buf, sizeof(buf));
  j2_obj_set_c(vm, r, "_sn", j2_v_num((double)sn));
  j2_obj_set_c(vm, r, "_so", j2_v_num((double)so));
  j2_obj_set_c(vm, r, "_en", j2_v_num((double)en));
  j2_obj_set_c(vm, r, "_eo", j2_v_num((double)eo));
  j2_obj_set_c(vm, r, "_text", j2_v_str(j2_str_new(vm, buf, n)));
  j2_obj_set_c(vm, r, "startOffset", j2_v_num((double)ed_obj_u16_off(vm, sn, so)));
  j2_obj_set_c(vm, r, "endOffset", j2_v_num((double)ed_obj_u16_off(vm, en, eo)));
  j2_obj_set_c(vm, r, "collapsed", j2_v_bool(sn == en && so == eo));
  j2_obj_set_c(vm, r, "startContainer", j2_dom_wrap_elem(vm, sn));
  j2_obj_set_c(vm, r, "endContainer", j2_dom_wrap_elem(vm, en));
}

void j2_range_init_obj(struct j2_vm *vm, struct j2_obj *rng) {
  rng->is_range = 1u;
  j2_obj_set_c(vm, rng, "collapsed", j2_v_bool(1));
  j2_obj_set_c(vm, rng, "startOffset", j2_v_num(0.0));
  j2_obj_set_c(vm, rng, "endOffset", j2_v_num(0.0));
  j2_obj_set_c(vm, rng, "_sn", j2_v_num((double)CAPY_DOM_NONE));
  j2_obj_set_c(vm, rng, "_so", j2_v_num(0.0));
  j2_obj_set_c(vm, rng, "_en", j2_v_num((double)CAPY_DOM_NONE));
  j2_obj_set_c(vm, rng, "_eo", j2_v_num(0.0));
}

static void ed_get_range_pts(struct j2_obj *r, size_t *sn, size_t *so,
                             size_t *en, size_t *eo) {
  struct j2_val v;
  *sn = j2_obj_get_raw(r, "_sn", 3u, &v, NULL) ? (size_t)j2_to_num(v) : CAPY_DOM_NONE;
  *so = j2_obj_get_raw(r, "_so", 3u, &v, NULL) ? (size_t)j2_to_num(v) : 0u;
  *en = j2_obj_get_raw(r, "_en", 3u, &v, NULL) ? (size_t)j2_to_num(v) : CAPY_DOM_NONE;
  *eo = j2_obj_get_raw(r, "_eo", 3u, &v, NULL) ? (size_t)j2_to_num(v) : 0u;
}

int j2_range_call_method(struct j2_vm *vm, struct j2_obj *o,
                         const char *m, size_t mlen,
                         const struct j2_val *args, size_t argc,
                         struct j2_val *out) {
  size_t sn, so, en, eo;
  ed_get_range_pts(o, &sn, &so, &en, &eo);
  if (j2_mem_eq_ci(m, mlen, "selectnodecontents") && argc && args[0].kind == J2_OBJ) {
    struct j2_obj *el = (struct j2_obj *)args[0].u.ptr;
    size_t fl = ed_first_leaf(vm->doc, el->dom_node, 0u);
    size_t ll = ed_last_leaf(vm->doc, el->dom_node, 0u);
    size_t lo = (ll != CAPY_DOM_NONE) ? vm->doc->nodes[ll].text_len : 0u;
    ed_sync_range_obj(vm, o, fl, 0u, ll, lo);
    *out = j2_v_undef();
    return 1;
  }
  if (j2_mem_eq_ci(m, mlen, "setstart") && argc >= 2u && args[0].kind == J2_OBJ) {
    size_t leaf = CAPY_DOM_NONE;
    size_t boff = ed_resolve_offset(vm->doc, ((struct j2_obj *)args[0].u.ptr)->dom_node,
                                    (size_t)j2_to_num(args[1]), &leaf);
    if (en == CAPY_DOM_NONE) { en = leaf; eo = boff; }
    ed_sync_range_obj(vm, o, leaf, boff, en, eo);
    *out = j2_v_undef();
    return 1;
  }
  if (j2_mem_eq_ci(m, mlen, "setend") && argc >= 2u && args[0].kind == J2_OBJ) {
    size_t leaf = CAPY_DOM_NONE;
    size_t boff = ed_resolve_offset(vm->doc, ((struct j2_obj *)args[0].u.ptr)->dom_node,
                                    (size_t)j2_to_num(args[1]), &leaf);
    if (sn == CAPY_DOM_NONE) { sn = leaf; so = boff; }
    ed_sync_range_obj(vm, o, sn, so, leaf, boff);
    *out = j2_v_undef();
    return 1;
  }
  if (j2_mem_eq_ci(m, mlen, "collapse")) {
    int to_start = (argc > 0u) ? j2_to_bool(args[0]) : 0;
    if (to_start) ed_sync_range_obj(vm, o, sn, so, sn, so);
    else ed_sync_range_obj(vm, o, en, eo, en, eo);
    *out = j2_v_undef();
    return 1;
  }
  if (j2_mem_eq_ci(m, mlen, "deletecontents") && sn != CAPY_DOM_NONE && en != CAPY_DOM_NONE) {
    int state = 0;
    ed_norm_endpoints(vm->doc, &sn, &so, &en, &eo);
    ed_collect_span_walk(vm->doc, vm->doc->root, sn, so, en, eo, &state, NULL, 0u, NULL, 1, 0u);
    ed_sync_range_obj(vm, o, sn, so, sn, so);
    vm->dom_dirty = 1;
    vm->style_dirty = 1;
    *out = j2_v_undef();
    return 1;
  }
  if (j2_mem_eq_ci(m, mlen, "tostring")) {
    struct j2_val tv;
    *out = j2_obj_get_raw(o, "_text", 5u, &tv, NULL) ? tv : j2_v_str(j2_str_c(vm, ""));
    return 1;
  }
  return 0;
}

int j2_sel_call_method(struct j2_vm *vm, struct j2_obj *o,
                       const char *m, size_t mlen,
                       const struct j2_val *args, size_t argc,
                       struct j2_val *out) {
  (void)o;
  if (j2_mem_eq_ci(m, mlen, "tostring")) {
    *out = j2_v_str(j2_str_c(vm, vm->selection_text));
    return 1;
  }
  if (j2_mem_eq_ci(m, mlen, "removeallranges")) {
    vm->selection_text[0] = '\0';
    vm->sel_has_range = 0;
    vm->sel_start_node = vm->sel_end_node = CAPY_DOM_NONE;
    vm->sel_start_off = vm->sel_end_off = 0u;
    *out = j2_v_undef();
    return 1;
  }
  if (j2_mem_eq_ci(m, mlen, "addrange") && argc && args[0].kind == J2_OBJ) {
    struct j2_obj *r = (struct j2_obj *)args[0].u.ptr;
    size_t sn, so, en, eo;
    ed_get_range_pts(r, &sn, &so, &en, &eo);
    if (sn != CAPY_DOM_NONE && en != CAPY_DOM_NONE) {
      vm->sel_has_range = 1;
      vm->sel_start_node = sn; vm->sel_start_off = so;
      vm->sel_end_node = en; vm->sel_end_off = eo;
      ed_sync_sel_text(vm);
    } else {
      struct j2_val tv;
      if (j2_obj_get_raw(r, "_text", 5u, &tv, NULL) && tv.kind == J2_STR) {
        struct j2_str *s = (struct j2_str *)tv.u.ptr;
        size_t n = s->len < sizeof(vm->selection_text) - 1u ? s->len : sizeof(vm->selection_text) - 1u;
        memcpy(vm->selection_text, s->data, n);
        vm->selection_text[n] = '\0';
      }
    }
    *out = j2_v_undef();
    return 1;
  }
  if (j2_mem_eq_ci(m, mlen, "collapse") && argc >= 1u && args[0].kind == J2_OBJ) {
    size_t leaf = CAPY_DOM_NONE;
    size_t u16 = argc >= 2u ? (size_t)j2_to_num(args[1]) : 0u;
    size_t boff = ed_resolve_offset(vm->doc, ((struct j2_obj *)args[0].u.ptr)->dom_node, u16, &leaf);
    vm->sel_has_range = (leaf != CAPY_DOM_NONE);
    vm->sel_start_node = vm->sel_end_node = leaf;
    vm->sel_start_off = vm->sel_end_off = boff;
    vm->selection_text[0] = '\0';
    *out = j2_v_undef();
    return 1;
  }
  if (j2_mem_eq_ci(m, mlen, "extend") && argc >= 1u && args[0].kind == J2_OBJ) {
    size_t leaf = CAPY_DOM_NONE;
    size_t u16 = argc >= 2u ? (size_t)j2_to_num(args[1]) : 0u;
    size_t boff = ed_resolve_offset(vm->doc, ((struct j2_obj *)args[0].u.ptr)->dom_node, u16, &leaf);
    if (!vm->sel_has_range) {
      vm->sel_start_node = leaf;
      vm->sel_start_off = boff;
      vm->sel_has_range = (leaf != CAPY_DOM_NONE);
    }
    vm->sel_end_node = leaf;
    vm->sel_end_off = boff;
    ed_sync_sel_text(vm);
    *out = j2_v_undef();
    return 1;
  }
  if (j2_mem_eq_ci(m, mlen, "getrangeat")) {
    struct j2_obj *r = j2_obj_new(vm, NULL);
    j2_range_init_obj(vm, r);
    if (vm->sel_has_range)
      ed_sync_range_obj(vm, r, vm->sel_start_node, vm->sel_start_off,
                        vm->sel_end_node, vm->sel_end_off);
    *out = j2_v_obj(r);
    return 1;
  }
  if (j2_mem_eq_ci(m, mlen, "deletefromdocument") && vm->sel_has_range) {
    size_t sn = vm->sel_start_node, so = vm->sel_start_off;
    size_t en = vm->sel_end_node, eo = vm->sel_end_off;
    int state = 0;
    ed_norm_endpoints(vm->doc, &sn, &so, &en, &eo);
    ed_collect_span_walk(vm->doc, vm->doc->root, sn, so, en, eo, &state, NULL, 0u, NULL, 1, 0u);
    vm->sel_start_node = vm->sel_end_node = sn;
    vm->sel_start_off = vm->sel_end_off = so;
    vm->selection_text[0] = '\0';
    vm->dom_dirty = 1;
    vm->style_dirty = 1;
    *out = j2_v_undef();
    return 1;
  }
  return 0;
}

struct j2_val j2_sel_get_prop(struct j2_vm *vm, struct j2_obj *o,
                              const char *k, size_t klen) {
  (void)o;
  if (j2_mem_eq_ci(k, klen, "rangecount"))
    return j2_v_num((vm->sel_has_range || vm->selection_text[0]) ? 1.0 : 0.0);
  if (j2_mem_eq_ci(k, klen, "iscollapsed"))
    return j2_v_bool(!vm->sel_has_range ||
                     (vm->sel_start_node == vm->sel_end_node &&
                      vm->sel_start_off == vm->sel_end_off));
  if (j2_mem_eq_ci(k, klen, "anchornode"))
    return j2_dom_wrap_elem(vm, vm->sel_has_range ? vm->sel_start_node : CAPY_DOM_NONE);
  if (j2_mem_eq_ci(k, klen, "focusnode"))
    return j2_dom_wrap_elem(vm, vm->sel_has_range ? vm->sel_end_node : CAPY_DOM_NONE);
  if (j2_mem_eq_ci(k, klen, "anchoroffset"))
    return j2_v_num((double)ed_obj_u16_off(vm, vm->sel_start_node, vm->sel_start_off));
  if (j2_mem_eq_ci(k, klen, "focusoffset"))
    return j2_v_num((double)ed_obj_u16_off(vm, vm->sel_end_node, vm->sel_end_off));
  return j2_v_undef();
}

struct j2_val j2_range_get_prop(struct j2_vm *vm, struct j2_obj *o,
                                const char *k, size_t klen) {
  size_t sn, so, en, eo;
  ed_get_range_pts(o, &sn, &so, &en, &eo);
  if (j2_mem_eq_ci(k, klen, "startoffset"))
    return j2_v_num((double)ed_obj_u16_off(vm, sn, so));
  if (j2_mem_eq_ci(k, klen, "endoffset"))
    return j2_v_num((double)ed_obj_u16_off(vm, en, eo));
  if (j2_mem_eq_ci(k, klen, "collapsed"))
    return j2_v_bool(sn == en && so == eo);
  if (j2_mem_eq_ci(k, klen, "startcontainer"))
    return j2_dom_wrap_elem(vm, sn);
  if (j2_mem_eq_ci(k, klen, "endcontainer"))
    return j2_dom_wrap_elem(vm, en);
  return j2_v_undef();
}
