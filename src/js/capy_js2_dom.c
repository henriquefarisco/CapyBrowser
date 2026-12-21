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

static uint32_t j2d_parse_color(const char *s, size_t len) {
  uint32_t c = 0xFFFFFFFFu;
  if (capy_style_parse_color(s, len, &c)) return c;
  return 0xFF000000u;
}

static size_t j2d_canvas_get(struct j2_vm *vm, size_t dom_node) {
  size_t i;
  for (i = 0u; i < CAPY_JS_MAX_CANVASES; ++i) {
    if (vm->canvases[i].in_use && vm->canvases[i].dom_node == dom_node) return i;
  }
  for (i = 0u; i < CAPY_JS_MAX_CANVASES; ++i) {
    if (!vm->canvases[i].in_use) {
      struct capy_js_canvas *cv = &vm->canvases[i];
      uint32_t w = 300u, h = 150u;
      size_t off = 0u, len = 0u;
      memset(cv, 0, sizeof(*cv));
      cv->in_use = 1;
      cv->dom_node = dom_node;
      if (vm->doc && dom_node < vm->doc->node_count) {
        if (capy_dom_find_attr(vm->doc, &vm->doc->nodes[dom_node], "width", &off, &len)) {
          double d = 0.0;
          if (j2_parse_num(vm->doc->strings + off, len, &d) && d > 0) w = (uint32_t)d;
        }
        if (capy_dom_find_attr(vm->doc, &vm->doc->nodes[dom_node], "height", &off, &len)) {
          double d = 0.0;
          if (j2_parse_num(vm->doc->strings + off, len, &d) && d > 0) h = (uint32_t)d;
        }
      }
      if (w > CAPY_JS_CANVAS_MAX_W) w = CAPY_JS_CANVAS_MAX_W;
      if (h > CAPY_JS_CANVAS_MAX_H) h = CAPY_JS_CANVAS_MAX_H;
      cv->width = w;
      cv->height = h;
      cv->fill_color = 0xFF000000u;
      cv->stroke_color = 0xFF000000u;
      cv->line_width = 1.0;
      return i;
    }
  }
  return 0u;
}

static void j2d_cv_rect(struct capy_js_canvas *cv, int32_t x, int32_t y,
                        int32_t w, int32_t h, uint32_t col) {
  int32_t x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
  int32_t x1 = x + w, y1 = y + h, py, px;
  if (x1 > (int32_t)cv->width) x1 = (int32_t)cv->width;
  if (y1 > (int32_t)cv->height) y1 = (int32_t)cv->height;
  for (py = y0; py < y1; ++py) {
    uint32_t *line = cv->pixels + (size_t)py * cv->width;
    for (px = x0; px < x1; ++px) line[px] = col;
  }
  cv->dirty = 1;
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
                               const char *html, size_t len) {
  struct capy_dom_doc *frag;
  size_t c;
  if (!vm->doc || target_node >= vm->doc->node_count) return;
  vm->doc->nodes[target_node].first_child = CAPY_DOM_NONE;
  vm->doc->nodes[target_node].last_child = CAPY_DOM_NONE;
  if (!html || len == 0u) { vm->dom_dirty = 1; return; }
  frag = (struct capy_dom_doc *)j2_raw_alloc(vm, sizeof(*frag));
  if (!frag) return;
  if (capy_html_parse(html, len, frag) == CAPY_DOM_OK) {
    c = frag->nodes[frag->root].first_child;
    while (c != CAPY_DOM_NONE && c < frag->node_count) {
      (void)j2d_clone_subtree(vm->doc, frag, c, target_node);
      c = frag->nodes[c].next_sibling;
    }
  }
  j2_raw_free(vm, frag, sizeof(*frag));
  vm->dom_dirty = 1;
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
    if (j2_mem_eq_ci(k, klen, "cookie")) return j2_v_str(j2_str_c(vm, vm->cookie_jar));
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
    if (j2_mem_eq_ci(k, klen, "documentelement")) {
      size_t h = capy_style_query_one(vm->doc, vm->doc->root, "html", 4u);
      return j2_dom_wrap_elem(vm, h);
    }
  }
  if (o->dom_node != CAPY_DOM_NONE && vm->doc && o->dom_node < vm->doc->node_count) {
    const struct capy_dom_node *nd = &vm->doc->nodes[o->dom_node];
    size_t off = 0u, len = 0u;
    if (j2_mem_eq_ci(k, klen, "tagname")) {
      struct j2_str *s = j2_str_c(vm, nd->name);
      size_t i;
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
    if (j2_mem_eq_ci(k, klen, "parentnode") || j2_mem_eq_ci(k, klen, "parentelement"))
      return j2_dom_wrap_elem(vm, nd->parent);
    if (j2_mem_eq_ci(k, klen, "firstchild")) return j2_dom_wrap_elem(vm, nd->first_child);
    if (j2_mem_eq_ci(k, klen, "lastchild")) return j2_dom_wrap_elem(vm, nd->last_child);
    if (j2_mem_eq_ci(k, klen, "nextsibling")) return j2_dom_wrap_elem(vm, nd->next_sibling);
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
      j2d_copy(vm->cookie_jar, sizeof(vm->cookie_jar), s->data, s->len);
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
    if (j2_mem_eq_ci(k, klen, "fillstyle")) {
      s = j2_to_str(vm, val);
      cv->fill_color = j2d_parse_color(s->data, s->len);
    } else if (j2_mem_eq_ci(k, klen, "strokestyle")) {
      s = j2_to_str(vm, val);
      cv->stroke_color = j2d_parse_color(s->data, s->len);
    } else if (j2_mem_eq_ci(k, klen, "linewidth")) {
      cv->line_width = j2_to_num(val);
    }
    return;
  }
  if (o->dom_node != CAPY_DOM_NONE && vm->doc) {
    s = j2_to_str(vm, val);
    if (j2_mem_eq_ci(k, klen, "textcontent") || j2_mem_eq_ci(k, klen, "innertext")) {
      (void)capy_dom_set_text(vm->doc, o->dom_node, s->data, s->len);
      vm->dom_dirty = 1;
    } else if (j2_mem_eq_ci(k, klen, "innerhtml")) {
      j2d_set_inner_html(vm, o->dom_node, s->data, s->len);
    } else if (j2_mem_eq_ci(k, klen, "classname")) {
      (void)capy_dom_set_attr(vm->doc, o->dom_node, "class", 5u, s->data, s->len);
      vm->dom_dirty = 1;
    } else if (j2_mem_eq_ci(k, klen, "id") || j2_mem_eq_ci(k, klen, "value")) {
      (void)capy_dom_set_attr(vm->doc, o->dom_node, k, klen, s->data, s->len);
      vm->dom_dirty = 1;
    } else {
      j2_obj_set(vm, o, k, klen, val);
    }
    return;
  }
  j2_obj_set(vm, o, k, klen, val);
}

static void j2d_add_listener(struct j2_vm *vm, const char *type, size_t tlen,
                             size_t node, struct j2_val fn) {
  size_t i;
  for (i = 0u; i < 64u; ++i) {
    if (!vm->listeners[i].active) {
      vm->listeners[i].active = 1;
      j2d_copy(vm->listeners[i].event_type, sizeof(vm->listeners[i].event_type),
               type, tlen);
      vm->listeners[i].target_node = node;
      vm->listeners[i].fn = fn;
      return;
    }
  }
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
    if (j2_mem_eq_ci(m, mlen, "fillrect") && argc >= 4u) {
      j2d_cv_rect(cv, (int32_t)j2_to_num(args[0]), (int32_t)j2_to_num(args[1]),
                  (int32_t)j2_to_num(args[2]), (int32_t)j2_to_num(args[3]),
                  cv->fill_color);
      vm->canvas_dirty = 1;
    } else if (j2_mem_eq_ci(m, mlen, "clearrect") && argc >= 4u) {
      j2d_cv_rect(cv, (int32_t)j2_to_num(args[0]), (int32_t)j2_to_num(args[1]),
                  (int32_t)j2_to_num(args[2]), (int32_t)j2_to_num(args[3]),
                  0x00000000u);
      vm->canvas_dirty = 1;
    } else if (j2_mem_eq_ci(m, mlen, "strokerect") && argc >= 4u) {
      int32_t x = (int32_t)j2_to_num(args[0]), y = (int32_t)j2_to_num(args[1]);
      int32_t w = (int32_t)j2_to_num(args[2]), h = (int32_t)j2_to_num(args[3]);
      j2d_cv_rect(cv, x, y, w, 1, cv->stroke_color);
      j2d_cv_rect(cv, x, y + h - 1, w, 1, cv->stroke_color);
      j2d_cv_rect(cv, x, y, 1, h, cv->stroke_color);
      j2d_cv_rect(cv, x + w - 1, y, 1, h, cv->stroke_color);
      vm->canvas_dirty = 1;
    }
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
      clen += cls->len;
      cur[clen] = '\0';
      (void)capy_dom_set_attr(vm->doc, o->dom_node, "class", 5u, cur, clen);
      vm->dom_dirty = 1;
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
    if (j2_mem_eq_ci(m, mlen, "addeventlistener") && argc >= 2u) {
      struct j2_str *tp = j2_to_str(vm, args[0]);
      j2d_add_listener(vm, tp->data, tp->len, CAPY_DOM_NONE, args[1]);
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
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "hasattribute") && argc) {
      struct j2_str *n = j2_to_str(vm, args[0]);
      size_t off = 0u, len = 0u;
      return j2_v_bool(capy_dom_find_attr(vm->doc, &vm->doc->nodes[o->dom_node], n->data, &off, &len));
    }
    if (j2_mem_eq_ci(m, mlen, "appendchild") && argc && args[0].kind == J2_OBJ) {
      struct j2_obj *ch = (struct j2_obj *)args[0].u.ptr;
      if (ch->dom_node != CAPY_DOM_NONE) {
        (void)capy_dom_attach_child(vm->doc, o->dom_node, ch->dom_node);
        vm->dom_dirty = 1;
      }
      return args[0];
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
      j2d_add_listener(vm, tp->data, tp->len, o->dom_node, args[1]);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "getboundingclientrect")) {
      struct j2_obj *r = j2_obj_new(vm, NULL);
      j2_obj_set_c(vm, r, "left", j2_v_num(0.0));
      j2_obj_set_c(vm, r, "top", j2_v_num(0.0));
      j2_obj_set_c(vm, r, "width", j2_v_num(100.0));
      j2_obj_set_c(vm, r, "height", j2_v_num(32.0));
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
        struct j2_val mv = j2_obj_get(vm, (struct j2_obj *)args[1].u.ptr, "method", 6u);
        struct j2_val bv = j2_obj_get(vm, (struct j2_obj *)args[1].u.ptr, "body", 4u);
        if (mv.kind == J2_STR) method = ((struct j2_str *)mv.u.ptr)->data;
        if (bv.kind == J2_STR) {
          rbody = ((struct j2_str *)bv.u.ptr)->data;
          rblen = ((struct j2_str *)bv.u.ptr)->len;
        }
      }
      if (vm->hooks.fetch(vm->hooks.user_ctx, method, url->data, ct, rbody, rblen,
                          &body, &blen, &status) == 0 && status > 0) {
        struct j2_obj *resp = j2_obj_new(vm, NULL);
        struct j2_str *bs = j2_str_new(vm, body ? body : "", blen);
        j2_obj_set_c(vm, resp, "ok", j2_v_bool(status >= 200 && status < 300));
        j2_obj_set_c(vm, resp, "status", j2_v_num((double)status));
        j2_obj_set_c(vm, resp, "_body", j2_v_str(bs));
        j2_obj_set_c(vm, resp, "text", j2_v_nat(J2N_RESP_TEXT, 0u, (size_t)resp));
        j2_obj_set_c(vm, resp, "json", j2_v_nat(J2N_RESP_JSON, 0u, (size_t)resp));
        j2_promise_resolve(vm, p, j2_v_obj(resp));
      } else {
        j2_promise_reject(vm, p, j2_v_str(j2_str_c(vm, "network error")));
      }
    }
    return pv;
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
  default: return j2_v_undef();
  }
}
