/*
 * CapyJS 2.0: Web & DOM APIs — window, document (querySelector/All via CSS3
 * hook), innerHTML fragment parser (reusing capy_html_parse), classList, style
 * proxy, dataset, bubbling events (preventDefault/stopPropagation), fetch(),
 * XMLHttpRequest, localStorage/sessionStorage, history, navigator, timers,
 * rAF, and Canvas 2D software renderer.
 */
#include "capy_js2.h"

#include <string.h>

#include "css_style.h"

static void j2d_copy(char *dst, size_t cap, const char *src, size_t len) {
  size_t i;
  if (!dst || cap == 0u) return;
  for (i = 0u; i < len && i + 1u < cap; ++i) dst[i] = src[i];
  dst[i] = '\0';
}

/* ---- Canvas 2D helper (self-contained in j2_vm->canvases) --------------- */

static size_t j2d_canvas_get(struct j2_vm *vm, size_t dom_node) {
  size_t i;
  for (i = 0u; i < CAPY_JS_MAX_CANVASES; ++i)
    if (vm->canvases[i].in_use && vm->canvases[i].dom_node == dom_node) return i;
  for (i = 0u; i < CAPY_JS_MAX_CANVASES; ++i) {
    if (!vm->canvases[i].in_use) {
      uint32_t w = 300u, h = 150u;
      size_t off = 0u, len = 0u;
      if (vm->doc && dom_node < vm->doc->node_count) {
        double d = 0.0;
        if (capy_dom_find_attr(vm->doc, &vm->doc->nodes[dom_node], "width", &off, &len) &&
            j2_parse_num(vm->doc->strings + off, len, &d) && d > 0.0) w = (uint32_t)d;
        if (capy_dom_find_attr(vm->doc, &vm->doc->nodes[dom_node], "height", &off, &len) &&
            j2_parse_num(vm->doc->strings + off, len, &d) && d > 0.0) h = (uint32_t)d;
      }
      capy_js_canvas2d_init(&vm->canvases[i], dom_node, w, h);
      return i;
    }
  }
  return 0u;
}

static int j2d_is_tag(const struct j2_vm *vm, size_t node, const char *tag) {
  if (!vm->doc || node >= vm->doc->node_count) return 0;
  return vm->doc->nodes[node].type == CAPY_DOM_ELEMENT &&
         j2_mem_eq_ci(vm->doc->nodes[node].name, j2_cstr_len(vm->doc->nodes[node].name), tag);
}

static void j2d_check_media_script(struct j2_vm *vm, size_t node) {
  size_t off = 0u, len = 0u;
  if (!vm->doc || node >= vm->doc->node_count) return;
  if (j2d_is_tag(vm, node, "script") &&
      capy_dom_find_attr(vm->doc, &vm->doc->nodes[node], "src", &off, &len) && len > 0u) {
    j2_queue_pending_script(vm, vm->doc->strings + off, len, node);
  } else if (j2d_is_tag(vm, node, "img") || j2d_is_tag(vm, node, "video") ||
             j2d_is_tag(vm, node, "source") || j2d_is_tag(vm, node, "audio")) {
    vm->media_dirty = 1;
  }
}

/* ---- DOM Element wrapper & innerHTML fragment splice -------------------- */

struct j2_val j2_dom_wrap_elem(struct j2_vm *vm, size_t dom_node) {
  struct j2_obj *o;
  if (dom_node == CAPY_DOM_NONE || !vm->doc || dom_node >= vm->doc->node_count)
    return j2_v_null();
  o = j2_obj_new(vm, NULL);
  o->dom_node = dom_node;
  return j2_v_obj(o);
}

static size_t j2d_clone_subtree(struct capy_dom_doc *dst,
                                const struct capy_dom_doc *src,
                                size_t src_idx, size_t dst_parent) {
  const struct capy_dom_node *sn = &src->nodes[src_idx];
  size_t di, c;
  if (sn->type == CAPY_DOM_TEXT) {
    if (dst->node_count >= CAPY_DOM_MAX_NODES) return CAPY_DOM_NONE;
    if (dst->string_len + sn->text_len > CAPY_DOM_STRING_ARENA) return CAPY_DOM_NONE;
    di = dst->node_count++;
    memset(&dst->nodes[di], 0, sizeof(dst->nodes[di]));
    dst->nodes[di].type = CAPY_DOM_TEXT;
    dst->nodes[di].text_off = dst->string_len;
    dst->nodes[di].text_len = sn->text_len;
    dst->nodes[di].parent = CAPY_DOM_NONE;
    dst->nodes[di].first_child = CAPY_DOM_NONE;
    dst->nodes[di].last_child = CAPY_DOM_NONE;
    dst->nodes[di].next_sibling = CAPY_DOM_NONE;
    if (sn->text_len > 0u)
      memcpy(dst->strings + dst->string_len, src->strings + sn->text_off, sn->text_len);
    dst->string_len += sn->text_len;
    (void)capy_dom_attach_child(dst, dst_parent, di);
    return di;
  }
  if (sn->type == CAPY_DOM_ELEMENT) {
    size_t ai;
    di = capy_dom_create_element(dst, sn->name, j2_cstr_len(sn->name));
    if (di == CAPY_DOM_NONE) return CAPY_DOM_NONE;
    for (ai = 0u; ai < sn->attr_count; ++ai) {
      const struct capy_dom_attr *a = &src->attrs[sn->attr_start + ai];
      (void)capy_dom_set_attr(dst, di, src->strings + a->name_off, a->name_len,
                              src->strings + a->value_off, a->value_len);
    }
    (void)capy_dom_attach_child(dst, dst_parent, di);
    c = sn->first_child;
    while (c != CAPY_DOM_NONE && c < src->node_count) {
      (void)j2d_clone_subtree(dst, src, c, di);
      c = src->nodes[c].next_sibling;
    }
    return di;
  }
  return CAPY_DOM_NONE;
}

static void j2d_set_inner_html(struct j2_vm *vm, size_t target_node,
                               const char *html, size_t len, int replace) {
  struct capy_dom_doc *frag;
  size_t c;
  if (!vm->doc || target_node >= vm->doc->node_count) return;
  if (replace) {
    vm->doc->nodes[target_node].first_child = CAPY_DOM_NONE;
    vm->doc->nodes[target_node].last_child = CAPY_DOM_NONE;
  }
  if (!html || len == 0u) { vm->dom_dirty = 1; j2_notify_mutation(vm, target_node); return; }
  frag = (struct capy_dom_doc *)j2_raw_alloc(vm, sizeof(*frag));
  if (!frag) return;
  if (capy_html_parse(html, len, frag) == CAPY_DOM_OK) {
    c = frag->nodes[frag->root].first_child;
    while (c != CAPY_DOM_NONE && c < frag->node_count) {
      size_t added = j2d_clone_subtree(vm->doc, frag, c, target_node);
      if (added != CAPY_DOM_NONE) j2d_check_media_script(vm, added);
      c = frag->nodes[c].next_sibling;
    }
  }
  j2_raw_free(vm, frag, sizeof(*frag));
  vm->dom_dirty = 1;
  vm->media_dirty = 1;
  j2_notify_mutation(vm, target_node);
}

/* ---- Contenteditable focus & text editing ------------------------------ */

static size_t j2d_last_text_leaf(const struct capy_dom_doc *doc, size_t root,
                                 size_t host, size_t depth) {
  const struct capy_dom_node *nd;
  size_t c, found = CAPY_DOM_NONE;
  if (!doc || root == CAPY_DOM_NONE || root >= doc->node_count ||
      depth > CAPY_DOM_MAX_DEPTH)
    return CAPY_DOM_NONE;
  nd = &doc->nodes[root];
  if (nd->type == CAPY_DOM_ELEMENT && root != host) {
    size_t off = 0u, len = 0u;
    if (capy_dom_find_attr(doc, nd, "contenteditable", &off, &len) &&
        j2_mem_eq_ci(doc->strings + off, len, "false"))
      return CAPY_DOM_NONE;
  }
  if (nd->type == CAPY_DOM_TEXT) return root;
  c = nd->first_child;
  while (c != CAPY_DOM_NONE && c < doc->node_count) {
    size_t leaf = j2d_last_text_leaf(doc, c, host, depth + 1u);
    if (leaf != CAPY_DOM_NONE) found = leaf;
    c = doc->nodes[c].next_sibling;
  }
  return found;
}

static int j2d_is_descendant(const struct capy_dom_doc *doc, size_t anc,
                             size_t node) {
  size_t cur = node, depth = 0u;
  if (!doc || anc == CAPY_DOM_NONE || node == CAPY_DOM_NONE) return 0;
  while (cur != CAPY_DOM_NONE && cur < doc->node_count &&
         depth++ <= CAPY_DOM_MAX_DEPTH) {
    if (cur == anc) return 1;
    cur = doc->nodes[cur].parent;
  }
  return 0;
}

static size_t j2d_utf8_prev(const char *s, size_t off) {
  size_t prev;
  if (off == 0u) return 0u;
  prev = off - 1u;
  while (prev > 0u && (((unsigned char)s[prev]) & 0xC0u) == 0x80u) prev--;
  return prev;
}

static size_t j2d_utf8_next(const char *s, size_t len, size_t off) {
  size_t next;
  if (off >= len) return len;
  next = off + 1u;
  while (next < len && (((unsigned char)s[next]) & 0xC0u) == 0x80u) next++;
  return next;
}

static int j2d_is_single_utf8_key(const char *key, size_t *out_len) {
  unsigned char c0;
  size_t len, i;
  if (!key || !key[0]) return 0;
  len = j2_cstr_len(key);
  c0 = (unsigned char)key[0];
  if (len == 1u) {
    if (c0 >= 0x20u && c0 <= 0x7Eu) {
      *out_len = 1u;
      return 1;
    }
    return 0;
  }
  if ((c0 & 0xE0u) == 0xC0u && len == 2u) {
    if (((unsigned char)key[1] & 0xC0u) == 0x80u) { *out_len = 2u; return 1; }
  } else if ((c0 & 0xF0u) == 0xE0u && len == 3u) {
    for (i = 1u; i < 3u; ++i)
      if (((unsigned char)key[i] & 0xC0u) != 0x80u) return 0;
    *out_len = 3u;
    return 1;
  } else if ((c0 & 0xF8u) == 0xF0u && len == 4u) {
    for (i = 1u; i < 4u; ++i)
      if (((unsigned char)key[i] & 0xC0u) != 0x80u) return 0;
    *out_len = 4u;
    return 1;
  }
  return 0;
}

size_t j2_edit_host(const struct j2_vm *vm, size_t node) {
  size_t cur = node, host = CAPY_DOM_NONE, depth = 0u;
  if (!vm || !vm->doc || node == CAPY_DOM_NONE || node >= vm->doc->node_count)
    return CAPY_DOM_NONE;
  if (vm->doc->nodes[cur].type == CAPY_DOM_TEXT)
    cur = vm->doc->nodes[cur].parent;
  while (cur != CAPY_DOM_NONE && cur < vm->doc->node_count &&
         depth++ <= CAPY_DOM_MAX_DEPTH) {
    const struct capy_dom_node *nd = &vm->doc->nodes[cur];
    if (nd->type == CAPY_DOM_ELEMENT) {
      size_t off = 0u, len = 0u;
      if (capy_dom_find_attr(vm->doc, nd, "contenteditable", &off, &len)) {
        const char *val = vm->doc->strings + off;
        if (j2_mem_eq_ci(val, len, "false")) {
          return host;
        }
        if (!j2_mem_eq_ci(val, len, "inherit")) {
          host = cur;
        }
      }
    }
    cur = nd->parent;
  }
  return host;
}

void j2_edit_focus(struct j2_vm *vm, size_t node) {
  size_t host, leaf;
  if (!vm || !vm->doc || node == CAPY_DOM_NONE || node >= vm->doc->node_count) {
    if (vm) {
      vm->active_edit_node = CAPY_DOM_NONE;
      vm->edit_text_node = CAPY_DOM_NONE;
      vm->edit_offset = 0u;
    }
    return;
  }
  host = j2_edit_host(vm, node);
  if (host == CAPY_DOM_NONE) {
    vm->active_edit_node = node;
    vm->edit_text_node = CAPY_DOM_NONE;
    vm->edit_offset = 0u;
    return;
  }
  vm->active_edit_node = host;
  if (vm->doc->nodes[node].type == CAPY_DOM_TEXT) {
    leaf = node;
  } else {
    leaf = j2d_last_text_leaf(vm->doc, node, host, 0u);
    if (leaf == CAPY_DOM_NONE)
      leaf = j2d_last_text_leaf(vm->doc, host, host, 0u);
  }
  vm->edit_text_node = leaf;
  vm->edit_offset = (leaf != CAPY_DOM_NONE) ? vm->doc->nodes[leaf].text_len : 0u;
}

int j2_edit_text(struct j2_vm *vm, const char *text, size_t len, int backspace) {
  struct capy_dom_doc *doc;
  size_t host, leaf;
  if (!vm || !vm->doc || vm->edit_busy) return 0;
  doc = vm->doc;
  host = j2_edit_host(vm, vm->active_edit_node);
  if (host == CAPY_DOM_NONE) return 0;
  leaf = vm->edit_text_node;
  if (leaf == CAPY_DOM_NONE || leaf >= doc->node_count ||
      doc->nodes[leaf].type != CAPY_DOM_TEXT ||
      !j2d_is_descendant(doc, host, leaf) ||
      j2_edit_host(vm, leaf) != host) {
    leaf = j2d_last_text_leaf(doc, host, host, 0u);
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
    char buf[2048];
    const char *src;
    size_t cur_len = tn->text_len, off = vm->edit_offset, out_len = 0u, new_off = 0u;
    if (tn->text_off > doc->string_len ||
        cur_len > doc->string_len - tn->text_off)
      return 0;
    src = doc->strings + tn->text_off;
    if (off > cur_len) off = cur_len;
    if (backspace) {
      size_t prev;
      if (off == 0u) return 0;
      prev = j2d_utf8_prev(src, off);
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
  vm->edit_busy = 1;
  j2_notify_mutation(vm, host);
  (void)j2_dispatch_simple(vm, "input", host);
  vm->edit_busy = 0;
  return 1;
}

int j2_edit_key(struct j2_vm *vm, const char *key) {
  size_t klen = 0u;
  if (!vm || !vm->doc || !key) return 0;
  if (strcmp(key, "Backspace") == 0) return j2_edit_text(vm, NULL, 0u, 1);
  if (strcmp(key, "Enter") == 0) return j2_edit_text(vm, "\n", 1u, 0);
  if (strcmp(key, "ArrowLeft") == 0 || strcmp(key, "ArrowRight") == 0) {
    size_t leaf = vm->edit_text_node;
    if (leaf != CAPY_DOM_NONE && leaf < vm->doc->node_count &&
        vm->doc->nodes[leaf].type == CAPY_DOM_TEXT &&
        j2d_is_descendant(vm->doc, vm->active_edit_node, leaf)) {
      const struct capy_dom_node *tn = &vm->doc->nodes[leaf];
      const char *src = vm->doc->strings + tn->text_off;
      if (tn->text_off <= vm->doc->string_len &&
          tn->text_len <= vm->doc->string_len - tn->text_off) {
        if (vm->edit_offset > tn->text_len) vm->edit_offset = tn->text_len;
        vm->edit_offset = (key[5] == 'L')
                              ? j2d_utf8_prev(src, vm->edit_offset)
                              : j2d_utf8_next(src, tn->text_len, vm->edit_offset);
      }
    }
    return 0;
  }
  if (j2d_is_single_utf8_key(key, &klen)) return j2_edit_text(vm, key, klen, 0);
  return 0;
}

/* ---- Globals registration ----------------------------------------------- */

void j2_dom_init_globals(struct j2_vm *vm) {
  vm->window_obj = j2_obj_new(vm, NULL);
  vm->doc_obj = j2_obj_new(vm, NULL);
  vm->location_obj = j2_obj_new(vm, NULL);
  vm->history_obj = j2_obj_new(vm, NULL);
  vm->navigator_obj = j2_obj_new(vm, NULL);
  vm->console_obj = j2_obj_new(vm, NULL);
  vm->local_storage = j2_obj_new(vm, NULL);
  vm->local_storage->is_storage = 1u;
  vm->local_storage->storage_is_session = 0u;
  vm->session_storage = j2_obj_new(vm, NULL);
  vm->session_storage->is_storage = 1u;
  vm->session_storage->storage_is_session = 1u;

  j2_obj_set_c(vm, vm->location_obj, "href", j2_v_str(j2_str_c(vm, vm->page_url)));
  j2_obj_set_c(vm, vm->navigator_obj, "userAgent",
               j2_v_str(j2_str_c(vm, "Mozilla/5.0 (X11; CapyOS) CapyBrowser/1.0")));
  j2_obj_set_c(vm, vm->navigator_obj, "language", j2_v_str(j2_str_c(vm, "pt-BR")));
  j2_obj_set_c(vm, vm->history_obj, "pushState", j2_v_nat(J2N_HIST_PUSH, 0u, 0u));
  j2_obj_set_c(vm, vm->history_obj, "replaceState", j2_v_nat(J2N_HIST_REPLACE, 0u, 0u));
  j2_obj_set_c(vm, vm->history_obj, "back", j2_v_nat(J2N_HIST_BACK, 0u, 0u));
  j2_obj_set_c(vm, vm->history_obj, "forward", j2_v_nat(J2N_HIST_FWD, 0u, 0u));
  j2_obj_set_c(vm, vm->console_obj, "log", j2_v_nat(J2N_CONSOLE_LOG, 0u, 0u));
  j2_obj_set_c(vm, vm->console_obj, "warn", j2_v_nat(J2N_CONSOLE_LOG, 1u, 0u));
  j2_obj_set_c(vm, vm->console_obj, "error", j2_v_nat(J2N_CONSOLE_LOG, 2u, 0u));
  j2_obj_set_c(vm, vm->console_obj, "info", j2_v_nat(J2N_CONSOLE_LOG, 0u, 0u));

  j2_obj_set_c(vm, vm->window_obj, "document", j2_v_obj(vm->doc_obj));
  j2_obj_set_c(vm, vm->window_obj, "location", j2_v_obj(vm->location_obj));
  j2_obj_set_c(vm, vm->window_obj, "history", j2_v_obj(vm->history_obj));
  j2_obj_set_c(vm, vm->window_obj, "navigator", j2_v_obj(vm->navigator_obj));
  j2_obj_set_c(vm, vm->window_obj, "console", j2_v_obj(vm->console_obj));
  j2_obj_set_c(vm, vm->window_obj, "localStorage", j2_v_obj(vm->local_storage));
  j2_obj_set_c(vm, vm->window_obj, "sessionStorage", j2_v_obj(vm->session_storage));
  j2_obj_set_c(vm, vm->window_obj, "fetch", j2_v_nat(J2N_FETCH, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "XMLHttpRequest", j2_v_nat(J2N_XHR_CTOR, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "setTimeout", j2_v_nat(J2N_SET_TIMEOUT, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "clearTimeout", j2_v_nat(J2N_CLEAR_TIMEOUT, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "setInterval", j2_v_nat(J2N_SET_INTERVAL, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "clearInterval", j2_v_nat(J2N_CLEAR_INTERVAL, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "requestAnimationFrame", j2_v_nat(J2N_RAF, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "cancelAnimationFrame", j2_v_nat(J2N_CANCEL_RAF, 0u, 0u));

  j2_env_def(vm, vm->global_env, "window", 6u, j2_v_obj(vm->window_obj), 0);
  j2_env_def(vm, vm->global_env, "globalThis", 10u, j2_v_obj(vm->window_obj), 0);
  j2_env_def(vm, vm->global_env, "document", 8u, j2_v_obj(vm->doc_obj), 0);
  j2_env_def(vm, vm->global_env, "location", 8u, j2_v_obj(vm->location_obj), 0);
  j2_env_def(vm, vm->global_env, "history", 7u, j2_v_obj(vm->history_obj), 0);
  j2_env_def(vm, vm->global_env, "navigator", 9u, j2_v_obj(vm->navigator_obj), 0);
  j2_env_def(vm, vm->global_env, "console", 7u, j2_v_obj(vm->console_obj), 0);
  j2_env_def(vm, vm->global_env, "localStorage", 12u, j2_v_obj(vm->local_storage), 0);
  j2_env_def(vm, vm->global_env, "sessionStorage", 14u, j2_v_obj(vm->session_storage), 0);
  j2_env_def(vm, vm->global_env, "fetch", 5u, j2_v_nat(J2N_FETCH, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "XMLHttpRequest", 14u, j2_v_nat(J2N_XHR_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "setTimeout", 10u, j2_v_nat(J2N_SET_TIMEOUT, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "clearTimeout", 12u, j2_v_nat(J2N_CLEAR_TIMEOUT, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "setInterval", 11u, j2_v_nat(J2N_SET_INTERVAL, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "clearInterval", 13u, j2_v_nat(J2N_CLEAR_INTERVAL, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "requestAnimationFrame", 21u, j2_v_nat(J2N_RAF, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "cancelAnimationFrame", 20u, j2_v_nat(J2N_CANCEL_RAF, 0u, 0u), 0);
}

static size_t j2d_query_nodes(struct j2_vm *vm, size_t scope, const char *sel,
                              size_t slen, size_t *out, size_t max_out) {
  if (!vm->doc) return 0u;
  if (vm->hooks.query_all)
    return vm->hooks.query_all(vm->hooks.user_ctx, vm->doc, scope, sel, slen,
                               out, max_out);
  return capy_style_query_all(vm->doc, scope, sel, slen, out, max_out);
}

struct j2_val j2_dom_get_prop(struct j2_vm *vm, struct j2_obj *o, const char *k,
                              size_t klen) {
  if (o == vm->window_obj) {
    if (j2_mem_eq_ci(k, klen, "document")) return j2_v_obj(vm->doc_obj);
    if (j2_mem_eq_ci(k, klen, "location")) return j2_v_obj(vm->location_obj);
    if (j2_mem_eq_ci(k, klen, "innerwidth")) return j2_v_num((double)vm->vp_w);
    if (j2_mem_eq_ci(k, klen, "innerheight")) return j2_v_num((double)vm->vp_h);
    if (j2_mem_eq_ci(k, klen, "localstorage")) return j2_v_obj(vm->local_storage);
    if (j2_mem_eq_ci(k, klen, "sessionstorage")) return j2_v_obj(vm->session_storage);
  }
  if (o == vm->doc_obj && vm->doc) {
    if (j2_mem_eq_ci(k, klen, "title")) {
      char t[256];
      size_t n = capy_dom_get_title(vm->doc, t, sizeof(t));
      return j2_v_str(j2_str_new(vm, t, n));
    }
    if (j2_mem_eq_ci(k, klen, "cookie")) {
      if (vm->hooks.cookie_get) {
        char cb[4096];
        if (vm->hooks.cookie_get(vm->hooks.user_ctx, cb, sizeof(cb)))
          return j2_v_str(j2_str_c(vm, cb));
        return j2_v_str(j2_str_c(vm, ""));
      }
      return j2_v_str(j2_str_c(vm, vm->cookie_jar));
    }
    if (j2_mem_eq_ci(k, klen, "body")) {
      size_t b = capy_style_query_one(vm->doc, vm->doc->root, "body", 4u);
      return j2_dom_wrap_elem(vm, b);
    }
    if (j2_mem_eq_ci(k, klen, "head")) {
      size_t h = capy_style_query_one(vm->doc, vm->doc->root, "head", 4u);
      return j2_dom_wrap_elem(vm, h);
    }
    if (j2_mem_eq_ci(k, klen, "getelementbyid"))
      return j2_v_nat(J2N_DOM_GET_BY_ID, 0u, vm->doc->root);
    if (j2_mem_eq_ci(k, klen, "queryselector"))
      return j2_v_nat(J2N_DOM_QS, 0u, vm->doc->root);
    if (j2_mem_eq_ci(k, klen, "queryselectorall"))
      return j2_v_nat(J2N_DOM_QSA, 0u, vm->doc->root);
    if (j2_mem_eq_ci(k, klen, "addeventlistener"))
      return j2_v_nat(J2N_DOM_ADD_LISTENER, 0u, CAPY_DOM_NONE);
    if (j2_mem_eq_ci(k, klen, "createrange"))
      return j2_v_nat(J2N_CREATE_RANGE, 0u, CAPY_DOM_NONE);
    if (j2_mem_eq_ci(k, klen, "documentelement")) {
      size_t h = capy_style_query_one(vm->doc, vm->doc->root, "html", 4u);
      return j2_dom_wrap_elem(vm, h);
    }
  }
  if (o->dom_node != CAPY_DOM_NONE && vm->doc && o->dom_node < vm->doc->node_count) {
    const struct capy_dom_node *nd = &vm->doc->nodes[o->dom_node];
    size_t off = 0u, len = 0u;
    if (j2_mem_eq_ci(k, klen, "nodetype"))
      return j2_v_num(nd->type == CAPY_DOM_ELEMENT ? 1.0 : (nd->type == CAPY_DOM_TEXT ? 3.0 : 9.0));
    if (j2_mem_eq_ci(k, klen, "tagname") || j2_mem_eq_ci(k, klen, "nodename")) {
      struct j2_str *s = j2_str_c(vm, nd->type == CAPY_DOM_TEXT ? "#text" : nd->name);
      size_t i;
      if (nd->type != CAPY_DOM_TEXT)
        for (i = 0u; i < s->len; ++i) if (s->data[i] >= 'a' && s->data[i] <= 'z') s->data[i] -= 32;
      return j2_v_str(s);
    }
    if (j2_mem_eq_ci(k, klen, "textcontent") || j2_mem_eq_ci(k, klen, "innertext")) {
      char buf[2048];
      size_t n = capy_dom_get_text(vm->doc, o->dom_node, buf, sizeof(buf));
      return j2_v_str(j2_str_new(vm, buf, n));
    }
    if (j2_mem_eq_ci(k, klen, "id")) {
      if (capy_dom_find_attr(vm->doc, nd, "id", &off, &len))
        return j2_v_str(j2_str_new(vm, vm->doc->strings + off, len));
      return j2_v_str(j2_str_c(vm, ""));
    }
    if (j2_mem_eq_ci(k, klen, "classname")) {
      if (capy_dom_find_attr(vm->doc, nd, "class", &off, &len))
        return j2_v_str(j2_str_new(vm, vm->doc->strings + off, len));
      return j2_v_str(j2_str_c(vm, ""));
    }
    if (j2_mem_eq_ci(k, klen, "value")) {
      if (capy_dom_find_attr(vm->doc, nd, "value", &off, &len))
        return j2_v_str(j2_str_new(vm, vm->doc->strings + off, len));
      return j2_v_str(j2_str_c(vm, ""));
    }
    if (j2_mem_eq_ci(k, klen, "src") || j2_mem_eq_ci(k, klen, "currentsrc")) {
      if (capy_dom_find_attr(vm->doc, nd, "src", &off, &len))
        return j2_v_str(j2_str_new(vm, vm->doc->strings + off, len));
      return j2_v_str(j2_str_c(vm, ""));
    }
    if (j2_mem_eq_ci(k, klen, "contenteditable")) {
      if (capy_dom_find_attr(vm->doc, nd, "contenteditable", &off, &len))
        return j2_v_str(j2_str_new(vm, vm->doc->strings + off, len));
      return j2_v_str(j2_str_c(vm, "false"));
    }
    if (j2_mem_eq_ci(k, klen, "iscontenteditable")) {
      return j2_v_bool(j2_edit_host(vm, o->dom_node) != CAPY_DOM_NONE);
    }
    if (j2_mem_eq_ci(k, klen, "paused")) {
      struct j2_val pv;
      return j2_obj_get_raw(o, "_paused", 7u, &pv, NULL) ? pv : j2_v_bool(1);
    }
    if (j2_mem_eq_ci(k, klen, "readystate"))
      return j2_v_num((j2d_is_tag(vm, o->dom_node, "video") || j2d_is_tag(vm, o->dom_node, "audio")) ? 4.0 : 0.0);
    if (j2_mem_eq_ci(k, klen, "duration")) return j2_v_num(0.0);
    if (j2_mem_eq_ci(k, klen, "currenttime")) return j2_v_num(0.0);
    if (j2_mem_eq_ci(k, klen, "volume")) return j2_v_num(1.0);
    if (j2_mem_eq_ci(k, klen, "muted")) return j2_v_bool(0);
    if (j2_mem_eq_ci(k, klen, "parentnode") || j2_mem_eq_ci(k, klen, "parentelement"))
      return j2_dom_wrap_elem(vm, nd->parent);
    if (j2_mem_eq_ci(k, klen, "firstchild")) return j2_dom_wrap_elem(vm, nd->first_child);
    if (j2_mem_eq_ci(k, klen, "lastchild")) return j2_dom_wrap_elem(vm, nd->last_child);
    if (j2_mem_eq_ci(k, klen, "nextsibling")) return j2_dom_wrap_elem(vm, nd->next_sibling);
    if (j2_mem_eq_ci(k, klen, "previoussibling")) {
      if (nd->parent != CAPY_DOM_NONE && nd->parent < vm->doc->node_count) {
        size_t c = vm->doc->nodes[nd->parent].first_child, prev = CAPY_DOM_NONE;
        while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
          if (c == o->dom_node) return j2_dom_wrap_elem(vm, prev);
          prev = c;
          c = vm->doc->nodes[c].next_sibling;
        }
      }
      return j2_v_null();
    }
    if (j2_mem_eq_ci(k, klen, "childnodes")) {
      struct j2_arr *a = j2_arr_new(vm, 8u);
      size_t c = nd->first_child;
      while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
        j2_arr_push(vm, a, j2_dom_wrap_elem(vm, c));
        c = vm->doc->nodes[c].next_sibling;
      }
      return j2_v_arr(a);
    }
    if (j2_mem_eq_ci(k, klen, "clientwidth") || j2_mem_eq_ci(k, klen, "offsetwidth")) {
      int32_t rx = 0, ry = 0, rw = 100, rh = 32;
      if (vm->hooks.get_rect) (void)vm->hooks.get_rect(vm->hooks.user_ctx, o->dom_node, &rx, &ry, &rw, &rh);
      return j2_v_num((double)rw);
    }
    if (j2_mem_eq_ci(k, klen, "clientheight") || j2_mem_eq_ci(k, klen, "offsetheight")) {
      int32_t rx = 0, ry = 0, rw = 100, rh = 32;
      if (vm->hooks.get_rect) (void)vm->hooks.get_rect(vm->hooks.user_ctx, o->dom_node, &rx, &ry, &rw, &rh);
      return j2_v_num((double)rh);
    }
    if (j2_mem_eq_ci(k, klen, "children")) {
      struct j2_arr *a = j2_arr_new(vm, 8u);
      size_t c = nd->first_child;
      while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
        if (vm->doc->nodes[c].type == CAPY_DOM_ELEMENT)
          j2_arr_push(vm, a, j2_dom_wrap_elem(vm, c));
        c = vm->doc->nodes[c].next_sibling;
      }
      return j2_v_arr(a);
    }
    if (j2_mem_eq_ci(k, klen, "style")) {
      struct j2_obj *sp = j2_obj_new(vm, NULL);
      sp->is_style_proxy = 1u;
      sp->dom_node = o->dom_node;
      return j2_v_obj(sp);
    }
    if (j2_mem_eq_ci(k, klen, "classlist")) {
      struct j2_obj *cl = j2_obj_new(vm, NULL);
      cl->is_classlist = 1u;
      cl->dom_node = o->dom_node;
      return j2_v_obj(cl);
    }
    if (j2_mem_eq_ci(k, klen, "dataset")) {
      struct j2_obj *ds = j2_obj_new(vm, NULL);
      ds->is_dataset = 1u;
      ds->dom_node = o->dom_node;
      return j2_v_obj(ds);
    }
    if (j2_mem_eq_ci(k, klen, "getcontext"))
      return j2_v_nat(J2N_DOM_GET_CONTEXT, 0u, o->dom_node);
    if (j2_mem_eq_ci(k, klen, "addeventlistener"))
      return j2_v_nat(J2N_DOM_ADD_LISTENER, 0u, o->dom_node);
    if (j2_mem_eq_ci(k, klen, "queryselector"))
      return j2_v_nat(J2N_DOM_QS, 0u, o->dom_node);
    if (j2_mem_eq_ci(k, klen, "queryselectorall"))
      return j2_v_nat(J2N_DOM_QSA, 0u, o->dom_node);
  }
  return j2_v_undef();
}

void j2_dom_set_prop(struct j2_vm *vm, struct j2_obj *o, const char *k,
                     size_t klen, struct j2_val val) {
  struct j2_str *s;
  if (o == vm->window_obj && j2_mem_eq_ci(k, klen, "location") && val.kind == J2_STR) {
    s = j2_to_str(vm, val);
    j2d_copy(vm->pending_redirect, sizeof(vm->pending_redirect), s->data, s->len);
    vm->has_pending_redirect = 1;
    return;
  }
  if (o == vm->location_obj && j2_mem_eq_ci(k, klen, "href")) {
    s = j2_to_str(vm, val);
    j2d_copy(vm->pending_redirect, sizeof(vm->pending_redirect), s->data, s->len);
    vm->has_pending_redirect = 1;
    return;
  }
  if (o == vm->doc_obj && vm->doc) {
    if (j2_mem_eq_ci(k, klen, "title")) {
      s = j2_to_str(vm, val);
      (void)capy_dom_set_title(vm->doc, s->data, s->len);
      vm->dom_dirty = 1;
      return;
    }
    if (j2_mem_eq_ci(k, klen, "cookie")) {
      s = j2_to_str(vm, val);
      if (vm->hooks.cookie_set) vm->hooks.cookie_set(vm->hooks.user_ctx, s->data);
      else j2d_copy(vm->cookie_jar, sizeof(vm->cookie_jar), s->data, s->len);
      return;
    }
  }
  if (o->is_style_proxy && o->dom_node != CAPY_DOM_NONE && vm->doc) {
    size_t off = 0u, len = 0u;
    char prop[48], buf[1024];
    size_t pi = 0u, i, pos = 0u;
    for (i = 0u; i < klen && pi + 2u < sizeof(prop); ++i) {
      char c = k[i];
      if (c >= 'A' && c <= 'Z') { prop[pi++] = '-'; prop[pi++] = (char)(c + 32); }
      else prop[pi++] = c;
    }
    prop[pi] = '\0';
    s = j2_to_str(vm, val);
    if (capy_dom_find_attr(vm->doc, &vm->doc->nodes[o->dom_node], "style", &off, &len)) {
      if (len >= sizeof(buf) - 128u) len = sizeof(buf) - 128u;
      memcpy(buf, vm->doc->strings + off, len);
      pos = len;
      if (pos > 0u && buf[pos - 1u] != ';') buf[pos++] = ';';
    }
    for (i = 0u; prop[i] && pos + 2u < sizeof(buf); ++i) buf[pos++] = prop[i];
    if (pos + 2u < sizeof(buf)) buf[pos++] = ':';
    for (i = 0u; i < s->len && pos + 2u < sizeof(buf); ++i) buf[pos++] = s->data[i];
    if (pos + 1u < sizeof(buf)) buf[pos++] = ';';
    buf[pos] = '\0';
    (void)capy_dom_set_attr(vm->doc, o->dom_node, "style", 5u, buf, pos);
    vm->dom_dirty = 1;
    return;
  }
  if (o->is_canvas_ctx) {
    struct capy_js_canvas *cv = &vm->canvases[o->canvas_idx];
    if (val.kind == J2_NUM) capy_js_canvas2d_set_prop(cv, k, klen, NULL, 0u, val.u.n);
    else { s = j2_to_str(vm, val); capy_js_canvas2d_set_prop(cv, k, klen, s->data, s->len, 0.0); }
    return;
  }
  if (o->dom_node != CAPY_DOM_NONE && vm->doc) {
    s = j2_to_str(vm, val);
    if (j2_mem_eq_ci(k, klen, "textcontent") || j2_mem_eq_ci(k, klen, "innertext")) {
      (void)capy_dom_set_text(vm->doc, o->dom_node, s->data, s->len);
      vm->dom_dirty = 1; j2_notify_mutation(vm, o->dom_node);
    } else if (j2_mem_eq_ci(k, klen, "innerhtml")) {
      j2d_set_inner_html(vm, o->dom_node, s->data, s->len, 1);
    } else if (j2_mem_eq_ci(k, klen, "classname")) {
      (void)capy_dom_set_attr(vm->doc, o->dom_node, "class", 5u, s->data, s->len);
      vm->dom_dirty = 1;
    } else if (j2_mem_eq_ci(k, klen, "src") || j2_mem_eq_ci(k, klen, "poster")) {
      (void)capy_dom_set_attr(vm->doc, o->dom_node, k, klen, s->data, s->len);
      vm->dom_dirty = 1; vm->media_dirty = 1;
      j2d_check_media_script(vm, o->dom_node);
    } else if (j2_mem_eq_ci(k, klen, "contenteditable")) {
      (void)capy_dom_set_attr(vm->doc, o->dom_node, "contenteditable", 15u, s->data, s->len);
      if (j2_mem_eq_ci(s->data, s->len, "false")) {
        if (vm->active_edit_node == o->dom_node ||
            (vm->active_edit_node != CAPY_DOM_NONE &&
             j2_edit_host(vm, vm->active_edit_node) == CAPY_DOM_NONE))
          j2_edit_focus(vm, CAPY_DOM_NONE);
      }
      vm->dom_dirty = 1;
    } else if (j2_mem_eq_ci(k, klen, "id") || j2_mem_eq_ci(k, klen, "value")) {
      (void)capy_dom_set_attr(vm->doc, o->dom_node, k, klen, s->data, s->len);
      vm->dom_dirty = 1;
    } else j2_obj_set(vm, o, k, klen, val);
    return;
  }
  j2_obj_set(vm, o, k, klen, val);
}

static void j2d_add_listener_ex(struct j2_vm *vm, const char *type, size_t tlen,
                                size_t node, struct j2_val fn, int capture) {
  size_t i;
  for (i = 0u; i < 64u; ++i) {
    if (!vm->listeners[i].active) {
      vm->listeners[i].active = 1;
      vm->listeners[i].capture = (uint8_t)(capture ? 1 : 0);
      j2d_copy(vm->listeners[i].event_type, sizeof(vm->listeners[i].event_type), type, tlen);
      vm->listeners[i].target_node = node;
      vm->listeners[i].fn = fn;
      return;
    }
  }
}

static void j2d_add_listener(struct j2_vm *vm, const char *type, size_t tlen,
                             size_t node, struct j2_val fn) {
  j2d_add_listener_ex(vm, type, tlen, node, fn, 0);
}

struct j2_val j2_dom_call_method(struct j2_vm *vm, struct j2_obj *o,
                                 const char *m, size_t mlen,
                                 const struct j2_val *args, size_t argc) {
  if (o == vm->console_obj) {
    size_t i;
    for (i = 0u; i < argc; ++i) {
      struct j2_str *s = j2_to_str(vm, args[i]);
      if (i > 0u) j2_console_append(vm, " ", 1u);
      j2_console_append(vm, s->data, s->len);
    }
    j2_console_append(vm, "\n", 1u);
    return j2_v_undef();
  }
  if (o->is_storage) {
    if (j2_mem_eq_ci(m, mlen, "setitem") && argc >= 2u) {
      struct j2_str *k = j2_to_str(vm, args[0]);
      struct j2_str *v = j2_to_str(vm, args[1]);
      j2_obj_set(vm, o, k->data, k->len, j2_v_str(v));
      if (vm->hooks.storage_set)
        vm->hooks.storage_set(vm->hooks.user_ctx, o->storage_is_session, k->data, v->data);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "getitem") && argc >= 1u) {
      struct j2_str *k = j2_to_str(vm, args[0]);
      struct j2_val out = j2_v_undef();
      if (j2_obj_get_raw(o, k->data, k->len, &out, NULL)) return out;
      if (vm->hooks.storage_get) {
        char buf[512];
        if (vm->hooks.storage_get(vm->hooks.user_ctx, o->storage_is_session,
                                  k->data, buf, sizeof(buf))) {
          struct j2_val sv = j2_v_str(j2_str_c(vm, buf));
          j2_obj_set(vm, o, k->data, k->len, sv);
          return sv;
        }
      }
      return j2_v_null();
    }
    if (j2_mem_eq_ci(m, mlen, "removeitem") && argc >= 1u) {
      struct j2_str *k = j2_to_str(vm, args[0]);
      j2_obj_del(o, k->data, k->len);
      if (vm->hooks.storage_del)
        vm->hooks.storage_del(vm->hooks.user_ctx, o->storage_is_session, k->data);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "clear")) {
      if (vm->hooks.storage_clr)
        vm->hooks.storage_clr(vm->hooks.user_ctx, o->storage_is_session);
      return j2_v_undef();
    }
  }
  if (o->is_canvas_ctx) {
    struct capy_js_canvas *cv = &vm->canvases[o->canvas_idx];
    double nums[6] = {0}; size_t nn = 0u, i;
    const char *txt = NULL; size_t tlen = 0u;
    if (j2_mem_eq_ci(m, mlen, "measuretext")) {
      struct j2_obj *mt = j2_obj_new(vm, NULL);
      struct j2_str *s = argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "");
      j2_obj_set_c(vm, mt, "width", j2_v_num(capy_js_canvas2d_measure_text(cv, s->data, s->len)));
      return j2_v_obj(mt);
    }
    if ((j2_mem_eq_ci(m, mlen, "filltext") || j2_mem_eq_ci(m, mlen, "stroketext")) && argc >= 3u) {
      struct j2_str *s = j2_to_str(vm, args[0]);
      txt = s->data; tlen = s->len;
      nums[0] = j2_to_num(args[1]); nums[1] = j2_to_num(args[2]); nn = 2u;
    } else {
      for (i = 0u; i < argc && i < 6u; ++i) nums[nn++] = j2_to_num(args[i]);
    }
    capy_js_canvas2d_op(cv, m, mlen, nums, nn, txt, tlen);
    if (cv->dirty) vm->canvas_dirty = 1;
    return j2_v_undef();
  }
  if (o->is_classlist && o->dom_node != CAPY_DOM_NONE && vm->doc && argc) {
    struct j2_str *cls = j2_to_str(vm, args[0]);
    size_t off = 0u, len = 0u;
    char cur[512];
    size_t clen = 0u;
    if (capy_dom_find_attr(vm->doc, &vm->doc->nodes[o->dom_node], "class", &off, &len)) {
      clen = len < sizeof(cur) - 64u ? len : sizeof(cur) - 64u;
      memcpy(cur, vm->doc->strings + off, clen);
    }
    cur[clen] = '\0';
    if (j2_mem_eq_ci(m, mlen, "contains"))
      return j2_v_bool(j2_find_sub(cur, clen, cls->data, cls->len) != NULL);
    if (j2_mem_eq_ci(m, mlen, "add") && !j2_find_sub(cur, clen, cls->data, cls->len)) {
      if (clen > 0u) cur[clen++] = ' ';
      memcpy(cur + clen, cls->data, cls->len);
      clen += cls->len; cur[clen] = '\0';
      (void)capy_dom_set_attr(vm->doc, o->dom_node, "class", 5u, cur, clen);
      vm->dom_dirty = 1;
    } else if (j2_mem_eq_ci(m, mlen, "remove") || j2_mem_eq_ci(m, mlen, "toggle")) {
      const char *hit = j2_find_sub(cur, clen, cls->data, cls->len);
      if (hit) {
        size_t pos = (size_t)(hit - cur), end = pos + cls->len;
        if (end < clen && cur[end] == ' ') end++;
        else if (pos > 0u && cur[pos - 1u] == ' ') pos--;
        memmove(cur + pos, cur + end, clen - end + 1u);
        (void)capy_dom_set_attr(vm->doc, o->dom_node, "class", 5u, cur, j2_cstr_len(cur));
        vm->dom_dirty = 1;
        if (j2_mem_eq_ci(m, mlen, "toggle")) return j2_v_bool(0);
      } else if (j2_mem_eq_ci(m, mlen, "toggle")) {
        if (clen > 0u) cur[clen++] = ' ';
        memcpy(cur + clen, cls->data, cls->len);
        clen += cls->len; cur[clen] = '\0';
        (void)capy_dom_set_attr(vm->doc, o->dom_node, "class", 5u, cur, clen);
        vm->dom_dirty = 1;
        return j2_v_bool(1);
      }
    }
    return j2_v_undef();
  }
  if ((o == vm->doc_obj || o == vm->window_obj) && vm->doc) {
    if (j2_mem_eq_ci(m, mlen, "getelementbyid") && argc) {
      struct j2_str *id = j2_to_str(vm, args[0]);
      return j2_dom_wrap_elem(vm, capy_dom_find_by_id(vm->doc, id->data, id->len));
    }
    if (j2_mem_eq_ci(m, mlen, "queryselector") && argc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hit = CAPY_DOM_NONE;
      if (j2d_query_nodes(vm, vm->doc->root, sel->data, sel->len, &hit, 1u) > 0u)
        return j2_dom_wrap_elem(vm, hit);
      return j2_v_null();
    }
    if (j2_mem_eq_ci(m, mlen, "queryselectorall") && argc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hits[64], n, i;
      struct j2_arr *a = j2_arr_new(vm, 8u);
      n = j2d_query_nodes(vm, vm->doc->root, sel->data, sel->len, hits, 64u);
      for (i = 0u; i < n; ++i) j2_arr_push(vm, a, j2_dom_wrap_elem(vm, hits[i]));
      return j2_v_arr(a);
    }
    if (j2_mem_eq_ci(m, mlen, "createelement") && argc) {
      struct j2_str *tag = j2_to_str(vm, args[0]);
      return j2_dom_wrap_elem(vm, capy_dom_create_element(vm->doc, tag->data, tag->len));
    }
    if (j2_mem_eq_ci(m, mlen, "createelementns") && argc >= 2u) {
      struct j2_str *tag = j2_to_str(vm, args[1]);
      return j2_dom_wrap_elem(vm, capy_dom_create_element(vm->doc, tag->data, tag->len));
    }
    if (j2_mem_eq_ci(m, mlen, "createtextnode") && argc) {
      struct j2_str *tx = j2_to_str(vm, args[0]);
      size_t idx = capy_dom_create_element(vm->doc, "span", 4u);
      if (idx != CAPY_DOM_NONE) (void)capy_dom_set_text(vm->doc, idx, tx->data, tx->len);
      return j2_dom_wrap_elem(vm, idx);
    }
    if (j2_mem_eq_ci(m, mlen, "createdocumentfragment")) {
      return j2_dom_wrap_elem(vm, capy_dom_create_element(vm->doc, "div", 3u));
    }
    if (j2_mem_eq_ci(m, mlen, "createrange")) {
      struct j2_obj *rg = j2_obj_new(vm, NULL);
      rg->is_range = 1u;
      return j2_v_obj(rg);
    }
    if (j2_mem_eq_ci(m, mlen, "execcommand") && argc) {
      struct j2_str *cmd = j2_to_str(vm, args[0]);
      if (j2_mem_eq_ci(cmd->data, cmd->len, "inserttext") && argc >= 3u) {
        struct j2_str *ins = j2_to_str(vm, args[2]);
        return j2_v_bool(j2_edit_text(vm, ins->data, ins->len, 0));
      } else if (j2_mem_eq_ci(cmd->data, cmd->len, "copy")) {
        j2d_copy(vm->clipboard, sizeof(vm->clipboard), vm->selection_text, j2_cstr_len(vm->selection_text));
      } else if (j2_mem_eq_ci(cmd->data, cmd->len, "bold") ||
                 j2_mem_eq_ci(cmd->data, cmd->len, "italic") ||
                 j2_mem_eq_ci(cmd->data, cmd->len, "underline")) {
        if (vm->active_edit_node != CAPY_DOM_NONE)
          (void)j2_dispatch_simple(vm, "input", vm->active_edit_node);
      }
      return j2_v_bool(1);
    }
    if (j2_mem_eq_ci(m, mlen, "getelementsbytagname") && argc) {
      struct j2_str *tag = j2_to_str(vm, args[0]);
      size_t hits[64], n, i; struct j2_arr *a = j2_arr_new(vm, 8u);
      n = j2d_query_nodes(vm, vm->doc->root, tag->data, tag->len, hits, 64u);
      for (i = 0u; i < n; ++i) j2_arr_push(vm, a, j2_dom_wrap_elem(vm, hits[i]));
      return j2_v_arr(a);
    }
    if (j2_mem_eq_ci(m, mlen, "addeventlistener") && argc >= 2u) {
      struct j2_str *tp = j2_to_str(vm, args[0]);
      int cap = (argc >= 3u) ? j2_to_bool(args[2]) : 0;
      j2d_add_listener_ex(vm, tp->data, tp->len, CAPY_DOM_NONE, args[1], cap);
      return j2_v_undef();
    }
  }
  if (o->dom_node != CAPY_DOM_NONE && vm->doc) {
    if (j2_mem_eq_ci(m, mlen, "getcontext") && argc) {
      struct j2_str *kind = j2_to_str(vm, args[0]);
      if (j2_str_eq_c(kind, "2d")) {
        struct j2_obj *ctx = j2_obj_new(vm, NULL);
        ctx->is_canvas_ctx = 1u;
        ctx->canvas_idx = j2d_canvas_get(vm, o->dom_node);
        return j2_v_obj(ctx);
      }
      return j2_v_null();
    }
    if (j2_mem_eq_ci(m, mlen, "getattribute") && argc) {
      struct j2_str *name = j2_to_str(vm, args[0]);
      size_t off = 0u, len = 0u;
      if (capy_dom_find_attr(vm->doc, &vm->doc->nodes[o->dom_node], name->data, &off, &len))
        return j2_v_str(j2_str_new(vm, vm->doc->strings + off, len));
      return j2_v_null();
    }
    if (j2_mem_eq_ci(m, mlen, "setattribute") && argc >= 2u) {
      struct j2_str *n = j2_to_str(vm, args[0]);
      struct j2_str *v = j2_to_str(vm, args[1]);
      (void)capy_dom_set_attr(vm->doc, o->dom_node, n->data, n->len, v->data, v->len);
      vm->dom_dirty = 1;
      if (j2_mem_eq_ci(n->data, n->len, "src") || j2_mem_eq_ci(n->data, n->len, "poster"))
        j2d_check_media_script(vm, o->dom_node);
      j2_notify_mutation(vm, o->dom_node);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "hasattribute") && argc) {
      struct j2_str *n = j2_to_str(vm, args[0]);
      size_t off = 0u, len = 0u;
      return j2_v_bool(capy_dom_find_attr(vm->doc, &vm->doc->nodes[o->dom_node], n->data, &off, &len));
    }
    if (j2_mem_eq_ci(m, mlen, "removeattribute") && argc) {
      struct j2_str *n = j2_to_str(vm, args[0]);
      struct capy_dom_node *nd = &vm->doc->nodes[o->dom_node];
      size_t ai;
      for (ai = 0u; ai < nd->attr_count; ++ai) {
        struct capy_dom_attr *a = &vm->doc->attrs[nd->attr_start + ai];
        if (a->name_len == n->len &&
            j2_mem_eq_ci(vm->doc->strings + a->name_off, a->name_len, n->data)) {
          a->name_len = 0u; a->value_len = 0u; a->has_value = 0;
          vm->dom_dirty = 1; j2_notify_mutation(vm, o->dom_node);
          break;
        }
      }
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "removechild") && argc && args[0].kind == J2_OBJ) {
      size_t ch = ((struct j2_obj *)args[0].u.ptr)->dom_node;
      if (ch != CAPY_DOM_NONE && ch < vm->doc->node_count) {
        struct capy_dom_node *par = &vm->doc->nodes[o->dom_node];
        size_t c = par->first_child, prev = CAPY_DOM_NONE;
        while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
          if (c == ch) {
            size_t nx = vm->doc->nodes[c].next_sibling;
            if (prev == CAPY_DOM_NONE) par->first_child = nx;
            else vm->doc->nodes[prev].next_sibling = nx;
            if (par->last_child == c) par->last_child = prev;
            vm->doc->nodes[c].parent = CAPY_DOM_NONE;
            vm->doc->nodes[c].next_sibling = CAPY_DOM_NONE;
            vm->dom_dirty = 1; j2_notify_mutation(vm, o->dom_node);
            break;
          }
          prev = c; c = vm->doc->nodes[c].next_sibling;
        }
      }
      return args[0];
    }
    if (j2_mem_eq_ci(m, mlen, "remove")) {
      size_t par_idx = vm->doc->nodes[o->dom_node].parent;
      if (par_idx != CAPY_DOM_NONE && par_idx < vm->doc->node_count) {
        struct capy_dom_node *par = &vm->doc->nodes[par_idx];
        size_t c = par->first_child, prev = CAPY_DOM_NONE;
        while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
          if (c == o->dom_node) {
            size_t nx = vm->doc->nodes[c].next_sibling;
            if (prev == CAPY_DOM_NONE) par->first_child = nx;
            else vm->doc->nodes[prev].next_sibling = nx;
            if (par->last_child == c) par->last_child = prev;
            vm->doc->nodes[c].parent = CAPY_DOM_NONE;
            vm->doc->nodes[c].next_sibling = CAPY_DOM_NONE;
            vm->dom_dirty = 1; j2_notify_mutation(vm, par_idx);
            break;
          }
          prev = c; c = vm->doc->nodes[c].next_sibling;
        }
      }
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "insertbefore") && argc >= 1u && args[0].kind == J2_OBJ) {
      size_t ch = ((struct j2_obj *)args[0].u.ptr)->dom_node;
      size_t ref = (argc >= 2u && args[1].kind == J2_OBJ) ? ((struct j2_obj *)args[1].u.ptr)->dom_node : CAPY_DOM_NONE;
      if (ch != CAPY_DOM_NONE && ch < vm->doc->node_count) {
        if (ref == CAPY_DOM_NONE) {
          (void)capy_dom_attach_child(vm->doc, o->dom_node, ch);
        } else {
          struct capy_dom_node *par = &vm->doc->nodes[o->dom_node];
          size_t c = par->first_child, prev = CAPY_DOM_NONE;
          while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
            if (c == ref) {
              vm->doc->nodes[ch].parent = o->dom_node;
              vm->doc->nodes[ch].next_sibling = ref;
              if (prev == CAPY_DOM_NONE) par->first_child = ch;
              else vm->doc->nodes[prev].next_sibling = ch;
              break;
            }
            prev = c; c = vm->doc->nodes[c].next_sibling;
          }
        }
        j2d_check_media_script(vm, ch);
        vm->dom_dirty = 1; j2_notify_mutation(vm, o->dom_node);
      }
      return args[0];
    }
    if (j2_mem_eq_ci(m, mlen, "contains") && argc && args[0].kind == J2_OBJ) {
      size_t cur = ((struct j2_obj *)args[0].u.ptr)->dom_node;
      while (cur != CAPY_DOM_NONE && cur < vm->doc->node_count) {
        if (cur == o->dom_node) return j2_v_bool(1);
        cur = vm->doc->nodes[cur].parent;
      }
      return j2_v_bool(0);
    }
    if (j2_mem_eq_ci(m, mlen, "dispatchevent") && argc && args[0].kind == J2_OBJ) {
      struct j2_obj *ev = (struct j2_obj *)args[0].u.ptr;
      struct j2_val tv;
      if (j2_obj_get_raw(ev, "type", 4u, &tv, NULL) && tv.kind == J2_STR) {
        (void)j2_dispatch_event_obj(vm, ((struct j2_str *)tv.u.ptr)->data, o->dom_node, ev);
        return j2_v_bool(!ev->ev_prevented);
      }
      return j2_v_bool(1);
    }
    if (j2_mem_eq_ci(m, mlen, "appendchild") && argc && args[0].kind == J2_OBJ) {
      struct j2_obj *ch = (struct j2_obj *)args[0].u.ptr;
      if (ch->dom_node != CAPY_DOM_NONE) {
        (void)capy_dom_attach_child(vm->doc, o->dom_node, ch->dom_node);
        j2d_check_media_script(vm, ch->dom_node);
        vm->dom_dirty = 1;
        j2_notify_mutation(vm, o->dom_node);
      }
      return args[0];
    }
    if (j2_mem_eq_ci(m, mlen, "insertadjacenthtml") && argc >= 2u) {
      struct j2_str *html = j2_to_str(vm, args[1]);
      j2d_set_inner_html(vm, o->dom_node, html->data, html->len, 0);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "replacechildren")) {
      vm->doc->nodes[o->dom_node].first_child = CAPY_DOM_NONE;
      vm->doc->nodes[o->dom_node].last_child = CAPY_DOM_NONE;
      if (argc && args[0].kind == J2_OBJ && ((struct j2_obj *)args[0].u.ptr)->dom_node != CAPY_DOM_NONE)
        (void)capy_dom_attach_child(vm->doc, o->dom_node, ((struct j2_obj *)args[0].u.ptr)->dom_node);
      vm->dom_dirty = 1; j2_notify_mutation(vm, o->dom_node);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "matches") && argc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hits[64], n, i;
      n = j2d_query_nodes(vm, vm->doc->root, sel->data, sel->len, hits, 64u);
      for (i = 0u; i < n; ++i) if (hits[i] == o->dom_node) return j2_v_bool(1);
      return j2_v_bool(0);
    }
    if (j2_mem_eq_ci(m, mlen, "closest") && argc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hits[64], n, i, cur = o->dom_node;
      n = j2d_query_nodes(vm, vm->doc->root, sel->data, sel->len, hits, 64u);
      while (cur != CAPY_DOM_NONE && cur < vm->doc->node_count) {
        for (i = 0u; i < n; ++i) if (hits[i] == cur) return j2_dom_wrap_elem(vm, cur);
        cur = vm->doc->nodes[cur].parent;
      }
      return j2_v_null();
    }
    if (j2_mem_eq_ci(m, mlen, "play")) {
      struct j2_promise *p = j2_promise_new(vm); struct j2_val pv;
      j2_obj_set_c(vm, o, "_paused", j2_v_bool(0));
      j2_promise_resolve(vm, p, j2_v_undef());
      memset(&pv, 0, sizeof(pv)); pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr; return pv;
    }
    if (j2_mem_eq_ci(m, mlen, "pause")) {
      j2_obj_set_c(vm, o, "_paused", j2_v_bool(1)); return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "canplaytype") && argc) {
      struct j2_str *mt = j2_to_str(vm, args[0]);
      int ok = (j2_find_sub(mt->data, mt->len, "mp4", 3u) != NULL ||
                j2_find_sub(mt->data, mt->len, "webm", 4u) != NULL ||
                j2_find_sub(mt->data, mt->len, "wav", 3u) != NULL ||
                j2_find_sub(mt->data, mt->len, "aac", 3u) != NULL);
      return j2_v_str(j2_str_c(vm, ok ? "probably" : ""));
    }
    if (j2_mem_eq_ci(m, mlen, "focus")) { j2_edit_focus(vm, o->dom_node); return j2_v_undef(); }
    if (j2_mem_eq_ci(m, mlen, "blur")) {
      if (vm->active_edit_node == o->dom_node ||
          j2_edit_host(vm, o->dom_node) == vm->active_edit_node)
        j2_edit_focus(vm, CAPY_DOM_NONE);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "queryselector") && argc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hit = CAPY_DOM_NONE;
      if (j2d_query_nodes(vm, o->dom_node, sel->data, sel->len, &hit, 1u) > 0u)
        return j2_dom_wrap_elem(vm, hit);
      return j2_v_null();
    }
    if (j2_mem_eq_ci(m, mlen, "queryselectorall") && argc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hits[64], n, i;
      struct j2_arr *a = j2_arr_new(vm, 8u);
      n = j2d_query_nodes(vm, o->dom_node, sel->data, sel->len, hits, 64u);
      for (i = 0u; i < n; ++i) j2_arr_push(vm, a, j2_dom_wrap_elem(vm, hits[i]));
      return j2_v_arr(a);
    }
    if (j2_mem_eq_ci(m, mlen, "addeventlistener") && argc >= 2u) {
      struct j2_str *tp = j2_to_str(vm, args[0]);
      int cap = (argc >= 3u) ? j2_to_bool(args[2]) : 0;
      j2d_add_listener_ex(vm, tp->data, tp->len, o->dom_node, args[1], cap);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "getboundingclientrect")) {
      struct j2_obj *r = j2_obj_new(vm, NULL);
      int32_t rx = 0, ry = 0, rw = 100, rh = 32;
      if (vm->hooks.get_rect)
        (void)vm->hooks.get_rect(vm->hooks.user_ctx, o->dom_node, &rx, &ry, &rw, &rh);
      j2_obj_set_c(vm, r, "left", j2_v_num((double)rx));
      j2_obj_set_c(vm, r, "x", j2_v_num((double)rx));
      j2_obj_set_c(vm, r, "top", j2_v_num((double)ry));
      j2_obj_set_c(vm, r, "y", j2_v_num((double)ry));
      j2_obj_set_c(vm, r, "width", j2_v_num((double)rw));
      j2_obj_set_c(vm, r, "height", j2_v_num((double)rh));
      j2_obj_set_c(vm, r, "right", j2_v_num((double)(rx + rw)));
      j2_obj_set_c(vm, r, "bottom", j2_v_num((double)(ry + rh)));
      return j2_v_obj(r);
    }
  }
  return j2_v_undef();
}

struct j2_val j2_dom_call_nat(struct j2_vm *vm, uint16_t id, uint16_t aux,
                              size_t node, const struct j2_val *args,
                              size_t argc) {
  (void)aux;
  switch (id) {
  case J2N_CONSOLE_LOG:
    return j2_dom_call_method(vm, vm->console_obj, "log", 3u, args, argc);
  case J2N_DOM_GET_CONTEXT:
    if (argc && j2_str_eq_c(j2_to_str(vm, args[0]), "2d")) {
      struct j2_obj *ctx = j2_obj_new(vm, NULL);
      ctx->is_canvas_ctx = 1u;
      ctx->canvas_idx = j2d_canvas_get(vm, node);
      return j2_v_obj(ctx);
    }
    return j2_v_null();
  case J2N_DOM_ADD_LISTENER:
    if (argc >= 2u) {
      struct j2_str *tp = j2_to_str(vm, args[0]);
      j2d_add_listener(vm, tp->data, tp->len, node, args[1]);
    }
    return j2_v_undef();
  case J2N_DOM_GET_BY_ID:
    if (argc && vm->doc) {
      struct j2_str *id_s = j2_to_str(vm, args[0]);
      return j2_dom_wrap_elem(vm, capy_dom_find_by_id(vm->doc, id_s->data, id_s->len));
    }
    return j2_v_null();
  case J2N_DOM_QS:
    if (argc && vm->doc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hit = CAPY_DOM_NONE;
      if (j2d_query_nodes(vm, node, sel->data, sel->len, &hit, 1u) > 0u)
        return j2_dom_wrap_elem(vm, hit);
    }
    return j2_v_null();
  case J2N_DOM_QSA: {
    struct j2_arr *a = j2_arr_new(vm, 8u);
    if (argc && vm->doc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hits[64], n, i;
      n = j2d_query_nodes(vm, node, sel->data, sel->len, hits, 64u);
      for (i = 0u; i < n; ++i) j2_arr_push(vm, a, j2_dom_wrap_elem(vm, hits[i]));
    }
    return j2_v_arr(a);
  }
  case J2N_FETCH: {
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_val pv;
    pv.kind = J2_PROMISE;
    pv.u.ptr = &p->hdr;
    if (!argc || !vm->hooks.fetch) {
      j2_promise_reject(vm, p, j2_v_str(j2_str_c(vm, "fetch unavailable")));
      return pv;
    }
    {
      struct j2_str *url = j2_to_str(vm, args[0]);
      const char *method = "GET", *ct = NULL, *rbody = NULL;
      size_t rblen = 0u, blen = 0u;
      char *body = NULL;
      int status = 0;
      if (argc >= 2u && args[1].kind == J2_OBJ) {
        struct j2_obj *init = (struct j2_obj *)args[1].u.ptr;
        struct j2_val mv = j2_obj_get(vm, init, "method", 6u);
        struct j2_val bv = j2_obj_get(vm, init, "body", 4u);
        struct j2_val hv = j2_obj_get(vm, init, "headers", 7u);
        if (mv.kind == J2_STR) method = ((struct j2_str *)mv.u.ptr)->data;
        if (bv.kind == J2_STR) {
          rbody = ((struct j2_str *)bv.u.ptr)->data;
          rblen = ((struct j2_str *)bv.u.ptr)->len;
        }
        if (hv.kind == J2_OBJ) {
          struct j2_obj *ho = (struct j2_obj *)hv.u.ptr;
          size_t hi;
          for (hi = 0u; hi < ho->cap; ++hi) {
            if (ho->props[hi].used && ho->props[hi].key &&
                j2_mem_eq_ci(ho->props[hi].key->data, ho->props[hi].key->len, "content-type") &&
                ho->props[hi].val.kind == J2_STR) {
              ct = ((struct j2_str *)ho->props[hi].val.u.ptr)->data;
              break;
            }
          }
        }
      }
      if (vm->hooks.fetch(vm->hooks.user_ctx, method, url->data, ct, rbody, rblen,
                          &body, &blen, &status) == 0 && status > 0) {
        struct j2_obj *resp = j2_obj_new(vm, NULL);
        struct j2_obj *rhdr = j2_obj_new(vm, NULL);
        struct j2_str *bs = j2_str_new(vm, body ? body : "", blen);
        rhdr->is_headers = 1u;
        j2_obj_set_c(vm, resp, "ok", j2_v_bool(status >= 200 && status < 300));
        j2_obj_set_c(vm, resp, "status", j2_v_num((double)status));
        j2_obj_set_c(vm, resp, "url", j2_v_str(url));
        j2_obj_set_c(vm, resp, "headers", j2_v_obj(rhdr));
        j2_obj_set_c(vm, resp, "_body", j2_v_str(bs));
        j2_obj_set_c(vm, resp, "text", j2_v_nat(J2N_RESP_TEXT, 0u, (size_t)resp));
        j2_obj_set_c(vm, resp, "json", j2_v_nat(J2N_RESP_JSON, 0u, (size_t)resp));
        j2_obj_set_c(vm, resp, "arrayBuffer", j2_v_nat(J2N_RESP_ARRAYBUF, 0u, (size_t)resp));
        j2_promise_resolve(vm, p, j2_v_obj(resp));
      } else {
        j2_promise_reject(vm, p, j2_v_str(j2_str_c(vm, "network error")));
      }
    }
    return pv;
  }
  case J2N_RESP_ARRAYBUF: {
    struct j2_obj *resp = (struct j2_obj *)node;
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_val bv = j2_obj_get(vm, resp, "_body", 5u);
    struct j2_str *bs = j2_to_str(vm, bv);
    struct j2_obj *ab = j2_obj_new(vm, NULL);
    struct j2_val pv;
    ab->is_arraybuf = 1u;
    ab->backing = j2_typed_new(vm, 1, bs->len);
    if (ab->backing && ab->backing->bytes && bs->len > 0u)
      memcpy(ab->backing->bytes, bs->data, bs->len);
    j2_obj_set_c(vm, ab, "byteLength", j2_v_num((double)bs->len));
    j2_promise_resolve(vm, p, j2_v_obj(ab));
    memset(&pv, 0, sizeof(pv)); pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr; return pv;
  }
  case J2N_RESP_TEXT: {
    struct j2_obj *resp = (struct j2_obj *)node;
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_val pv;
    j2_promise_resolve(vm, p, j2_obj_get(vm, resp, "_body", 5u));
    pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr; return pv;
  }
  case J2N_RESP_JSON: {
    struct j2_obj *resp = (struct j2_obj *)node;
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_val bv = j2_obj_get(vm, resp, "_body", 5u);
    struct j2_str *bs = j2_to_str(vm, bv);
    struct j2_val pv;
    j2_promise_resolve(vm, p, j2_json_parse(vm, bs->data, bs->len));
    pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr; return pv;
  }
  case J2N_SET_TIMEOUT:
  case J2N_SET_INTERVAL: {
    uint64_t ms = argc >= 2u ? (uint64_t)j2_to_num(args[1]) : 0u;
    size_t i;
    if (argc < 1u) return j2_v_num(0.0);
    for (i = 0u; i < 32u; ++i) {
      if (!vm->timers[i].active) {
        uint32_t tid = ++vm->next_timer_id;
        vm->timers[i].id = tid;
        vm->timers[i].active = 1;
        vm->timers[i].repeat = (id == J2N_SET_INTERVAL);
        vm->timers[i].interval_ms = ms ? ms : 1u;
        vm->timers[i].next_fire_ms = vm->now_ms + ms;
        vm->timers[i].fn = args[0];
        return j2_v_num((double)tid);
      }
    }
    return j2_v_num(0.0);
  }
  case J2N_CLEAR_TIMEOUT:
  case J2N_CLEAR_INTERVAL: {
    uint32_t tid = argc ? (uint32_t)j2_to_num(args[0]) : 0u;
    size_t i;
    for (i = 0u; i < 32u; ++i) if (vm->timers[i].id == tid) vm->timers[i].active = 0;
    return j2_v_undef();
  }
  case J2N_RAF: {
    size_t i;
    if (argc < 1u) return j2_v_num(0.0);
    for (i = 0u; i < 16u; ++i) {
      if (!vm->rafs[i].active) {
        uint32_t tid = ++vm->next_timer_id;
        vm->rafs[i].id = tid;
        vm->rafs[i].active = 1;
        vm->rafs[i].fn = args[0];
        return j2_v_num((double)tid);
      }
    }
    return j2_v_num(0.0);
  }
  case J2N_CANCEL_RAF: {
    uint32_t tid = argc ? (uint32_t)j2_to_num(args[0]) : 0u;
    size_t i;
    for (i = 0u; i < 16u; ++i) if (vm->rafs[i].id == tid) vm->rafs[i].active = 0;
    return j2_v_undef();
  }
  case J2N_HIST_PUSH:
  case J2N_HIST_REPLACE:
    if (argc >= 3u) {
      struct j2_str *u = j2_to_str(vm, args[2]);
      j2_obj_set_c(vm, vm->location_obj, "href", j2_v_str(u));
    }
    return j2_v_undef();
  case J2N_EV_PREVENT: {
    struct j2_obj *ev = (struct j2_obj *)node;
    if (ev) ev->ev_prevented = 1u;
    return j2_v_undef();
  }
  case J2N_EV_STOP: {
    struct j2_obj *ev = (struct j2_obj *)node;
    if (ev) ev->ev_stopped = 1u;
    return j2_v_undef();
  }
  case J2N_PROMISE_RESOLVE_CB:
    j2_promise_resolve(vm, (struct j2_promise *)node, argc ? args[0] : j2_v_undef());
    return j2_v_undef();
  case J2N_PROMISE_REJECT_CB:
    j2_promise_reject(vm, (struct j2_promise *)node, argc ? args[0] : j2_v_undef());
    return j2_v_undef();
  default: return j2_webapi_call_nat(vm, id, aux, node, args, argc);
  }
}
