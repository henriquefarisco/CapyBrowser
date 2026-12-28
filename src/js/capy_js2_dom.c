/*
 * CapyJS 2.0: Web & DOM APIs — window, document (querySelector/All via CSS3
 * hook), innerHTML fragment parser (reusing capy_html_parse), classList, style
 * proxy, dataset, bubbling events (preventDefault/stopPropagation), fetch(),
 * XMLHttpRequest, localStorage/sessionStorage, history, navigator, timers,
 * rAF, and Canvas 2D software renderer.
 */
#include "capy_js2_dom_int.h"
#include "capy_js2_ce_shadow.h"

#include <string.h>

#include "css_style.h"

void capy_j2d_copy(char *dst, size_t cap, const char *src, size_t len) {
  size_t i;
  if (!dst || cap == 0u) return;
  for (i = 0u; i < len && i + 1u < cap; ++i) dst[i] = src[i];
  dst[i] = '\0';
}

/* ---- Canvas 2D helper (self-contained in j2_vm->canvases) --------------- */

size_t capy_j2d_canvas_get(struct j2_vm *vm, size_t dom_node) {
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

void capy_j2d_check_media_script(struct j2_vm *vm, size_t node) {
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

void capy_j2d_set_inner_html(struct j2_vm *vm, size_t target_node,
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
  if (capy_html_parse_fragment(html, len, frag, 1) == CAPY_DOM_OK) {
    c = frag->nodes[frag->root].first_child;
    while (c != CAPY_DOM_NONE && c < frag->node_count) {
      size_t added = j2d_clone_subtree(vm->doc, frag, c, target_node);
      if (added != CAPY_DOM_NONE) capy_j2d_check_media_script(vm, added);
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
  return j2_edit_text_ex(vm, text, len, backspace, NULL, 1);
}

int j2_edit_key(struct j2_vm *vm, const char *key) {
  size_t klen = 0u;
  if (!vm || !vm->doc || !key) return 0;
  if (strcmp(key, "Backspace") == 0) return j2_edit_text_ex(vm, NULL, 0u, 1, "deleteContentBackward", 1);
  if (strcmp(key, "Enter") == 0) return j2_edit_text_ex(vm, "\n", 1u, 0, "insertLineBreak", 1);
  if (strcmp(key, "Undo") == 0 || strcmp(key, "Ctrl+z") == 0) return j2_edit_undo(vm);
  if (strcmp(key, "Redo") == 0 || strcmp(key, "Ctrl+y") == 0 ||
      strcmp(key, "Ctrl+Shift+Z") == 0) return j2_edit_redo(vm);
  if (strcmp(key, "Shift+ArrowLeft") == 0) return j2_edit_shift_arrow(vm, 0);
  if (strcmp(key, "Shift+ArrowRight") == 0) return j2_edit_shift_arrow(vm, 1);
  if (strcmp(key, "ArrowLeft") == 0 || strcmp(key, "ArrowRight") == 0) {
    size_t leaf = vm->edit_text_node;
    vm->sel_has_range = 0;
    vm->selection_text[0] = '\0';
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
  if (j2d_is_single_utf8_key(key, &klen)) return j2_edit_text_ex(vm, key, klen, 0, "insertText", 1);
  return 0;
}

void j2_set_stylesheet(struct j2_vm *vm, const struct capy_style_sheet *sheet,
                       struct capy_style_tree *tree) {
  if (!vm) return;
  vm->style_sheet = sheet;
  vm->style_tree = tree;
  vm->style_dirty = 1;
}

void j2_request_abort(struct j2_vm *vm) {
  if (!vm) return;
  vm->yielded_abort = 1;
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

  capy_j2d_populate_location(vm);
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
  j2_obj_set_c(vm, vm->window_obj, "postMessage", j2_v_nat(J2N_POST_MESSAGE, 0u, CAPY_DOM_NONE));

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
  j2_env_def(vm, vm->global_env, "postMessage", 11u, j2_v_nat(J2N_POST_MESSAGE, 0u, CAPY_DOM_NONE), 0);
  j2_ce_init_globals(vm);
}

size_t capy_j2d_query_nodes(struct j2_vm *vm, size_t scope, const char *sel,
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
    if (j2_mem_eq_ci(k, klen, "postmessage"))
      return j2_v_nat(J2N_POST_MESSAGE, 0u, CAPY_DOM_NONE);
  }
  if (o->is_iframe_win) {
    if (j2_mem_eq_ci(k, klen, "postmessage"))
      return j2_v_nat(J2N_POST_MESSAGE, 1u, o->dom_node);
    if (j2_mem_eq_ci(k, klen, "parent") || j2_mem_eq_ci(k, klen, "top"))
      return j2_v_obj(vm->window_obj);
    return j2_v_undef();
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
    if (j2_mem_eq_ci(k, klen, "contentwindow") && j2d_is_tag(vm, o->dom_node, "iframe")) {
      return capy_j2d_make_iframe_win(vm, o->dom_node);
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
    if (nd->type == CAPY_DOM_ELEMENT &&
        (j2_mem_eq_ci(nd->name, strlen(nd->name), "video") ||
         j2_mem_eq_ci(nd->name, strlen(nd->name), "audio")) &&
        (j2_mem_eq_ci(k, klen, "readystate") ||
         j2_mem_eq_ci(k, klen, "currenttime") ||
         j2_mem_eq_ci(k, klen, "duration") ||
         j2_mem_eq_ci(k, klen, "videowidth") ||
         j2_mem_eq_ci(k, klen, "videoheight") ||
         j2_mem_eq_ci(k, klen, "error") ||
         j2_mem_eq_ci(k, klen, "buffered"))) {
      struct j2_media_state ms;
      char sbuf[512];
      size_t soff = 0u, slen = 0u;
      memset(&ms, 0, sizeof(ms));
      sbuf[0] = '\0';
      if (capy_dom_find_attr(vm->doc, nd, "src", &soff, &slen) &&
          soff <= vm->doc->string_len && slen <= vm->doc->string_len - soff) {
        capy_j2d_copy(sbuf, sizeof(sbuf), vm->doc->strings + soff, slen);
      }
      if (vm->hooks.media_get_state) {
        (void)vm->hooks.media_get_state(vm->hooks.user_ctx, (uint32_t)o->dom_node,
                                        sbuf[0] ? sbuf : NULL, &ms);
      } else {
        ms.ready_state = 4;
      }
      if (j2_mem_eq_ci(k, klen, "readystate")) return j2_v_num((double)ms.ready_state);
      if (j2_mem_eq_ci(k, klen, "currenttime")) return j2_v_num(ms.current_time);
      if (j2_mem_eq_ci(k, klen, "duration")) return j2_v_num(ms.duration);
      if (j2_mem_eq_ci(k, klen, "videowidth")) return j2_v_num((double)ms.video_width);
      if (j2_mem_eq_ci(k, klen, "videoheight")) return j2_v_num((double)ms.video_height);
      if (j2_mem_eq_ci(k, klen, "error")) {
        struct j2_obj *eo;
        if (ms.error_code == 0) return j2_v_null();
        eo = j2_obj_new(vm, NULL);
        j2_obj_set_c(vm, eo, "code", j2_v_num((double)ms.error_code));
        return j2_v_obj(eo);
      }
      {
        struct j2_obj *tr = j2_obj_new(vm, NULL);
        tr->is_time_ranges = 1u;
        j2_obj_set_c(vm, tr, "length", j2_v_num(ms.has_buffered ? 1.0 : 0.0));
        j2_obj_set_c(vm, tr, "_s", j2_v_num(ms.buffered_start));
        j2_obj_set_c(vm, tr, "_e", j2_v_num(ms.buffered_end));
        return j2_v_obj(tr);
      }
    }
    if (j2_mem_eq_ci(k, klen, "readystate")) return j2_v_num(0.0);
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
    if (j2_mem_eq_ci(k, klen, "shadowroot")) {
      size_t si;
      for (si = 0u; si < vm->shadow_host_count; ++si) {
        if (vm->shadow_host_nodes[si] == o->dom_node) {
          return (vm->shadow_sr_open[si] && vm->shadow_sr_objs[si])
                     ? j2_v_obj(vm->shadow_sr_objs[si])
                     : j2_v_null();
        }
      }
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(k, klen, "width") || j2_mem_eq_ci(k, klen, "height")) {
      int is_w = j2_mem_eq_ci(k, klen, "width");
      double d = 0.0;
      if (capy_dom_find_attr(vm->doc, nd, is_w ? "width" : "height", &off, &len) &&
          j2_parse_num(vm->doc->strings + off, len, &d) && d >= 0.0)
        return j2_v_num(d);
      if (j2d_is_tag(vm, o->dom_node, "canvas"))
        return j2_v_num(is_w ? 300.0 : 150.0);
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
    capy_j2d_copy(vm->pending_redirect, sizeof(vm->pending_redirect), s->data, s->len);
    vm->has_pending_redirect = 1;
    return;
  }
  if (o == vm->location_obj && j2_mem_eq_ci(k, klen, "href")) {
    s = j2_to_str(vm, val);
    capy_j2d_copy(vm->pending_redirect, sizeof(vm->pending_redirect), s->data, s->len);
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
      else capy_j2d_copy(vm->cookie_jar, sizeof(vm->cookie_jar), s->data, s->len);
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
    vm->style_dirty = 1;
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
      vm->dom_dirty = 1; vm->style_dirty = 1; j2_notify_mutation(vm, o->dom_node);
    } else if (j2_mem_eq_ci(k, klen, "innerhtml")) {
      capy_j2d_set_inner_html(vm, o->dom_node, s->data, s->len, 1);
      vm->style_dirty = 1;
    } else if (j2_mem_eq_ci(k, klen, "classname")) {
      (void)capy_dom_set_attr(vm->doc, o->dom_node, "class", 5u, s->data, s->len);
      vm->dom_dirty = 1; vm->style_dirty = 1;
    } else if (j2_mem_eq_ci(k, klen, "src") || j2_mem_eq_ci(k, klen, "poster")) {
      (void)capy_dom_set_attr(vm->doc, o->dom_node, k, klen, s->data, s->len);
      vm->dom_dirty = 1; vm->style_dirty = 1; vm->media_dirty = 1;
      capy_j2d_check_media_script(vm, o->dom_node);
    } else if (j2_mem_eq_ci(k, klen, "contenteditable")) {
      (void)capy_dom_set_attr(vm->doc, o->dom_node, "contenteditable", 15u, s->data, s->len);
      if (j2_mem_eq_ci(s->data, s->len, "false")) {
        if (vm->active_edit_node == o->dom_node ||
            (vm->active_edit_node != CAPY_DOM_NONE &&
             j2_edit_host(vm, vm->active_edit_node) == CAPY_DOM_NONE))
          j2_edit_focus(vm, CAPY_DOM_NONE);
      }
      vm->dom_dirty = 1; vm->style_dirty = 1;
    } else if (j2_mem_eq_ci(k, klen, "id") || j2_mem_eq_ci(k, klen, "value")) {
      (void)capy_dom_set_attr(vm->doc, o->dom_node, k, klen, s->data, s->len);
      vm->dom_dirty = 1; vm->style_dirty = 1;
    } else if (j2_mem_eq_ci(k, klen, "onload") && (val.kind == J2_FN || val.kind == J2_NATFN)) {
      capy_j2d_add_listener(vm, "load", 4u, o->dom_node, val);
    } else j2_obj_set(vm, o, k, klen, val);
    return;
  }
  j2_obj_set(vm, o, k, klen, val);
}

void capy_j2d_add_listener_ex(struct j2_vm *vm, const char *type, size_t tlen,
                                size_t node, struct j2_val fn, int capture) {
  size_t i;
  for (i = 0u; i < 64u; ++i) {
    if (!vm->listeners[i].active) {
      vm->listeners[i].active = 1;
      vm->listeners[i].capture = (uint8_t)(capture ? 1 : 0);
      capy_j2d_copy(vm->listeners[i].event_type, sizeof(vm->listeners[i].event_type), type, tlen);
      vm->listeners[i].target_node = node;
      vm->listeners[i].fn = fn;
      return;
    }
  }
}

void capy_j2d_add_listener(struct j2_vm *vm, const char *type, size_t tlen,
                             size_t node, struct j2_val fn) {
  capy_j2d_add_listener_ex(vm, type, tlen, node, fn, 0);
}

size_t capy_j2d_origin(const char *url, char *out, size_t cap) {
  size_t i = 0u, o = 0u, sep = 0u, found = 0u;
  if (!out || cap == 0u) return 0u;
  if (!url || !url[0]) { capy_j2d_copy(out, cap, "null", 4u); return 4u; }
  while (url[i]) {
    if (url[i] == ':' && url[i + 1u] == '/' && url[i + 2u] == '/') {
      sep = i; found = 1u; break;
    }
    if (url[i] == '/' || url[i] == '?' || url[i] == '#') break;
    i++;
  }
  if (!found || sep == 0u ||
      j2_mem_eq_ci(url, sep, "file") || j2_mem_eq_ci(url, sep, "data") ||
      j2_mem_eq_ci(url, sep, "javascript") || j2_mem_eq_ci(url, sep, "blob") ||
      j2_mem_eq_ci(url, sep, "about")) {
    capy_j2d_copy(out, cap, "null", 4u);
    return 4u;
  }
  for (i = 0u; url[i] && o + 1u < cap; ++i) {
    char c = url[i];
    if (i >= sep + 3u && (c == '/' || c == '?' || c == '#')) break;
    if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    out[o++] = c;
  }
  out[o] = '\0';
  return o;
}

struct j2_val capy_j2d_make_iframe_win(struct j2_vm *vm, size_t iframe_node) {
  struct j2_obj *cw = j2_obj_new(vm, NULL);
  if (!cw) return j2_v_null();
  cw->is_iframe_win = 1u;
  cw->dom_node = iframe_node;
  return j2_v_obj(cw);
}

void capy_j2d_post_message(struct j2_vm *vm, size_t target_iframe_node,
                           const struct j2_val *args, size_t argc) {
  char page_orig[256], to_buf[256];
  const char *target_orig = "*";
  struct j2_str *js;
  if (!vm || argc < 1u) return;
  (void)capy_j2d_origin(vm->page_url, page_orig, sizeof(page_orig));
  if (argc >= 2u) {
    struct j2_str *ts = j2_to_str(vm, args[1]);
    capy_j2d_copy(to_buf, sizeof(to_buf), ts->data, ts->len);
    if (to_buf[0] == '/' && to_buf[1] == '\0') target_orig = page_orig;
    else target_orig = to_buf;
  }
  js = j2_json_stringify(vm, args[0], 0);
  if (!js) return;
  if (target_iframe_node != CAPY_DOM_NONE) {
    if (vm->hooks.iframe_post_message) {
      (void)vm->hooks.iframe_post_message(vm->hooks.user_ctx,
                                          target_iframe_node, target_orig,
                                          js->data, js->len);
    }
    return;
  }
  /* Self window.postMessage(data, targetOrigin): enforce targetOrigin check. */
  if (strcmp(target_orig, "*") != 0 &&
      (strcmp(page_orig, "null") == 0 ||
       !j2_mem_eq_ci(target_orig, j2_cstr_len(target_orig), page_orig))) {
    return;
  }
  (void)j2_dispatch_message_event(vm, CAPY_DOM_NONE, page_orig, js->data, js->len);
}

int j2_dispatch_message_event(struct j2_vm *vm, size_t source_iframe_node_id,
                              const char *origin, const char *data_json,
                              size_t data_len) {
  struct j2_obj *ev;
  struct j2_val data_v, om_cb;
  char c0;
  int fired;
  if (!vm || !vm->window_obj) return 0;
  ev = j2_obj_new(vm, NULL);
  if (!ev) return 0;
  if (data_json && data_len > 0u) {
    c0 = data_json[0];
    if (c0 == '{' || c0 == '[' || c0 == '"' || c0 == '-' ||
        (c0 >= '0' && c0 <= '9') || c0 == 't' || c0 == 'f' || c0 == 'n') {
      data_v = j2_json_parse(vm, data_json, data_len);
    } else {
      data_v = j2_v_str(j2_str_new(vm, data_json, data_len));
    }
  } else {
    data_v = j2_v_str(j2_str_c(vm, ""));
  }
  j2_obj_set_c(vm, ev, "data", data_v);
  j2_obj_set_c(vm, ev, "origin", j2_v_str(j2_str_c(vm, origin ? origin : "null")));
  j2_obj_set_c(vm, ev, "source",
               (source_iframe_node_id != CAPY_DOM_NONE)
                   ? capy_j2d_make_iframe_win(vm, source_iframe_node_id)
                   : j2_v_obj(vm->window_obj));
  fired = j2_dispatch_event_obj(vm, "message", CAPY_DOM_NONE, ev);
  if (!ev->ev_stopped &&
      j2_obj_get_raw(vm->window_obj, "onmessage", 9u, &om_cb, NULL) &&
      (om_cb.kind == J2_FN || om_cb.kind == J2_NATFN)) {
    struct j2_val evv = j2_v_obj(ev);
    (void)j2_call(vm, om_cb, j2_v_obj(vm->window_obj), &evv, 1u);
    j2_drain_microtasks(vm);
    fired = 1;
  }
  return fired;
}

int j2_dispatch_iframe_load(struct j2_vm *vm, size_t iframe_node_id) {
  if (!vm || !vm->doc || iframe_node_id == CAPY_DOM_NONE ||
      iframe_node_id >= vm->doc->node_count)
    return 0;
  return j2_dispatch_simple(vm, "load", iframe_node_id);
}
