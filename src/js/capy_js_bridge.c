#include "capy_js_internal.h"

static int bridge_list_match(const char *const *list, size_t count,
                             const char *name, size_t len) {
  size_t i;
  for (i = 0; i < count; i++) {
    size_t wlen = capy_js_cstr_len(list[i]);
    if (capy_js_mem_eq(name, len, list[i], wlen)) return 1;
  }
  return 0;
}

static int bridge_rt_events_ok(const struct capy_js_vm *vm) {
  return vm && vm->rt && vm->policy &&
         ((vm->policy->capabilities & CAPY_JS_CAP_RUNTIME_EVENTS) != 0u);
}

static int bridge_rt_nav_ok(const struct capy_js_vm *vm) {
  return vm && vm->rt && vm->policy &&
         ((vm->policy->capabilities & CAPY_JS_CAP_NAVIGATE) != 0u);
}

int capy_js_bridge_is_blocked_ident(const struct capy_js_vm *vm,
                                    const char *name, size_t len) {
  static const char *const always_blocked[] = {
      "eval",       "Function",   "syscall",         "capy_syscall",
      "process",    "require",    "import",          "globalThis",
      "self",       "top",        "parent",          "fetch",
      "XMLHttpRequest", "WebSocket", "Worker",       "SharedArrayBuffer",
      "localStorage",   "sessionStorage", "indexedDB", "navigator",
      "history",    "alert",      "prompt",          "confirm"};
  if (bridge_list_match(always_blocked,
                        sizeof(always_blocked) / sizeof(always_blocked[0]),
                        name, len)) {
    return 1;
  }
  if (capy_js_mem_eq(name, len, "window", 6u) && !bridge_rt_events_ok(vm)) {
    return 1;
  }
  if (capy_js_mem_eq(name, len, "location", 8u) && !bridge_rt_nav_ok(vm)) {
    return 1;
  }
  return 0;
}

int capy_js_bridge_is_blocked_prop(const char *name, size_t len) {
  static const char *const blocked[] = {
      "__proto__", "prototype",    "constructor", "cookie",
      "domain",    "write",        "writeln",     "open",
      "close",     "innerHTML",    "outerHTML",   "insertAdjacentHTML",
      "execCommand", "eval",       "Function",    "toDataURL",
      "toBlob",    "getImageData"};
  return bridge_list_match(blocked, sizeof(blocked) / sizeof(blocked[0]), name,
                           len);
}

static int bridge_sandbox_fail(struct capy_js_vm *vm) {
  if (vm->report) vm->report->sandbox_violations++;
  return capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
}

static int bridge_require_cap(struct capy_js_vm *vm, uint32_t cap) {
  if ((vm->policy->capabilities & cap) != cap) {
    if (vm->report) vm->report->capability_denials++;
    return capy_js_fail(vm, CAPY_JS_ERR_CAPABILITY);
  }
  return CAPY_JS_OK;
}

static int bridge_charge_mutation(struct capy_js_vm *vm) {
  uint32_t cap = vm->policy->budget.max_dom_mutations;
  if (cap == 0) cap = CAPY_JS_DEFAULT_MAX_DOM_MUTATIONS;
  if (vm->report->dom_mutations >= cap) {
    return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MUTATIONS);
  }
  vm->report->dom_mutations++;
  if (vm->rt) vm->rt->dom_dirty = 1;
  return CAPY_JS_OK;
}

static int bridge_ascii_eq_ci(const char *s, size_t len, const char *lit) {
  size_t i, l = capy_js_cstr_len(lit);
  if (len != l) return 0;
  for (i = 0; i < l; i++) {
    if (capy_js_ascii_lower(s[i]) != capy_js_ascii_lower(lit[i])) return 0;
  }
  return 1;
}

static int bridge_starts_with_ci(const char *s, size_t len, const char *pfx) {
  size_t i, plen = capy_js_cstr_len(pfx);
  if (len < plen) return 0;
  for (i = 0; i < plen; i++) {
    if (capy_js_ascii_lower(s[i]) != capy_js_ascii_lower(pfx[i])) return 0;
  }
  return 1;
}

static int bridge_is_safe_attr_name(const char *name, size_t len) {
  static const char *const allow[] = {
      "id",    "class", "title",  "lang",   "dir",      "role",
      "alt",   "href",  "src",    "poster", "controls", "autoplay",
      "loop",  "muted", "width",  "height", "name",     "value",
      "placeholder",    "type",   "action", "method",   "checked",
      "disabled",       "download", "aria-label",       "aria-hidden"};
  size_t i;
  char norm[32];
  if (len == 0 || len >= sizeof(norm)) return 0;
  for (i = 0; i < len; i++) norm[i] = capy_js_ascii_lower(name[i]);
  norm[len] = '\0';
  if (len >= 2u && norm[0] == 'o' && norm[1] == 'n') return 0;
  for (i = 0; i < sizeof(allow) / sizeof(allow[0]); i++) {
    if (capy_js_str_eq(norm, allow[i])) return 1;
  }
  if (len > 5u && norm[0] == 'd' && norm[1] == 'a' && norm[2] == 't' &&
      norm[3] == 'a' && norm[4] == '-') {
    for (i = 5u; i < len; i++) {
      char c = norm[i];
      if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
            c == '_')) {
        return 0;
      }
    }
    return 1;
  }
  return 0;
}

static int bridge_is_safe_url_attr_value(const char *val, size_t len) {
  size_t start = 0;
  while (start < len && (unsigned char)val[start] <= 0x20u) start++;
  val += start;
  len -= start;
  if (bridge_starts_with_ci(val, len, "javascript:") ||
      bridge_starts_with_ci(val, len, "vbscript:") ||
      bridge_starts_with_ci(val, len, "file:") ||
      bridge_starts_with_ci(val, len, "blob:")) {
    return 0;
  }
  if (bridge_starts_with_ci(val, len, "data:") &&
      !bridge_starts_with_ci(val, len, "data:image/")) {
    return 0;
  }
  return 1;
}

static int bridge_set_redirect(struct capy_js_vm *vm,
                               const struct capy_js_val *val) {
  struct capy_js_val sv;
  const char *u;
  size_t len = 0, i;
  int rc;
  if (!vm->rt) return bridge_sandbox_fail(vm);
  rc = bridge_require_cap(vm, CAPY_JS_CAP_NAVIGATE);
  if (rc != CAPY_JS_OK) return rc;
  rc = capy_js_to_string(vm, val, &sv);
  if (rc != CAPY_JS_OK) return rc;
  u = capy_js_val_bytes(vm, &sv, &len);
  while (len > 0 && (unsigned char)u[0] <= 0x20u) { u++; len--; }
  while (len > 0 && (unsigned char)u[len - 1u] <= 0x20u) len--;
  if (len == 0 || len > CAPY_URL_MAX_LEN) return bridge_sandbox_fail(vm);
  for (i = 0; i < len; i++) {
    unsigned char c = (unsigned char)u[i];
    if (c < 0x20u || c == 0x7Fu) return bridge_sandbox_fail(vm);
  }
  if (bridge_starts_with_ci(u, len, "javascript:") ||
      bridge_starts_with_ci(u, len, "vbscript:") ||
      bridge_starts_with_ci(u, len, "file:") ||
      bridge_starts_with_ci(u, len, "data:") ||
      bridge_starts_with_ci(u, len, "blob:")) {
    return bridge_sandbox_fail(vm);
  }
  capy_js_copy_cstr(vm->rt->pending_redirect, sizeof(vm->rt->pending_redirect),
                    u, len);
  vm->rt->has_pending_redirect = 1;
  return CAPY_JS_OK;
}

int capy_js_bridge_resolve_ident(struct capy_js_vm *vm, const char *name,
                                 size_t len, struct capy_js_val *out,
                                 int *handled) {
  *handled = 0;
  if (capy_js_bridge_is_blocked_ident(vm, name, len)) {
    return bridge_sandbox_fail(vm);
  }
  capy_js_val_undef(out);
  if (capy_js_mem_eq(name, len, "document", 8u)) {
    out->kind = CAPY_JSV_DOCUMENT; *handled = 1; return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(name, len, "console", 7u)) {
    out->kind = CAPY_JSV_CONSOLE; *handled = 1; return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(name, len, "Math", 4u)) {
    out->kind = CAPY_JSV_MATH; *handled = 1; return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(name, len, "Date", 4u)) {
    out->kind = CAPY_JSV_DATE; *handled = 1; return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(name, len, "performance", 11u)) {
    out->kind = CAPY_JSV_PERFORMANCE; *handled = 1; return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(name, len, "NaN", 3u)) {
    out->kind = CAPY_JSV_FLOAT; out->u.f = 0.0 / 0.0; *handled = 1; return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(name, len, "Infinity", 8u)) {
    out->kind = CAPY_JSV_FLOAT; out->u.f = 1.0 / 0.0; *handled = 1; return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(name, len, "window", 6u)) {
    out->kind = CAPY_JSV_WINDOW; *handled = 1; return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(name, len, "location", 8u)) {
    out->kind = CAPY_JSV_LOCATION; *handled = 1; return CAPY_JS_OK;
  }
  {
    struct nent { const char *n; enum capy_js_native_id id; int need_rt; };
    static const struct nent nats[] = {
        {"parseInt", NAT_PARSE_INT, 0},
        {"parseFloat", NAT_PARSE_FLOAT, 0},
        {"Number", NAT_NUMBER, 0},
        {"String", NAT_STRING, 0},
        {"Boolean", NAT_BOOLEAN, 0},
        {"isNaN", NAT_IS_NAN, 0},
        {"setTimeout", NAT_SET_TIMEOUT, 1},
        {"clearTimeout", NAT_CLEAR_TIMEOUT, 1},
        {"setInterval", NAT_SET_INTERVAL, 1},
        {"clearInterval", NAT_CLEAR_INTERVAL, 1},
        {"requestAnimationFrame", NAT_REQ_ANIM_FRAME, 1},
        {"cancelAnimationFrame", NAT_CANCEL_ANIM_FRAME, 1},
        {"addEventListener", NAT_ADD_EVENT_LISTENER, 1},
        {"removeEventListener", NAT_REMOVE_EVENT_LISTENER, 1}};
    size_t i;
    for (i = 0; i < sizeof(nats) / sizeof(nats[0]); i++) {
      if (capy_js_mem_eq(name, len, nats[i].n, capy_js_cstr_len(nats[i].n))) {
        if (nats[i].need_rt && !bridge_rt_events_ok(vm)) {
          return bridge_sandbox_fail(vm);
        }
        out->kind = CAPY_JSV_NATIVE_FN;
        out->u.idx = (size_t)nats[i].id;
        *handled = 1;
        return CAPY_JS_OK;
      }
    }
  }
  return CAPY_JS_OK;
}

int capy_js_bridge_get_prop(struct capy_js_vm *vm, const struct capy_js_val *obj,
                            const char *prop, size_t prop_len,
                            struct capy_js_val *out) {
  char buf[512];
  if (capy_js_bridge_is_blocked_prop(prop, prop_len)) {
    return bridge_sandbox_fail(vm);
  }
  capy_js_val_undef(out);
  if (obj->kind == CAPY_JSV_OBJECT) {
    return capy_js_obj_get(vm, obj->u.idx, prop, prop_len, out);
  }
  if (obj->kind == CAPY_JSV_ARRAY) {
    if (capy_js_mem_eq(prop, prop_len, "length", 6u)) {
      if (obj->u.idx >= vm->array_cap || !vm->arrays[obj->u.idx].in_use) {
        return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
      }
      out->kind = CAPY_JSV_INT;
      out->u.i = (int64_t)vm->arrays[obj->u.idx].len;
      return CAPY_JS_OK;
    }
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_STRING &&
      capy_js_mem_eq(prop, prop_len, "length", 6u)) {
    out->kind = CAPY_JSV_INT;
    out->u.i = (int64_t)obj->u.str.len;
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_MATH) {
    if (capy_js_mem_eq(prop, prop_len, "PI", 2u)) {
      out->kind = CAPY_JSV_FLOAT; out->u.f = 3.14159265358979323846; return CAPY_JS_OK;
    }
    if (capy_js_mem_eq(prop, prop_len, "E", 1u)) {
      out->kind = CAPY_JSV_FLOAT; out->u.f = 2.71828182845904523536; return CAPY_JS_OK;
    }
    if (capy_js_mem_eq(prop, prop_len, "SQRT2", 5u)) {
      out->kind = CAPY_JSV_FLOAT; out->u.f = 1.41421356237309504880; return CAPY_JS_OK;
    }
    if (capy_js_mem_eq(prop, prop_len, "LN2", 3u)) {
      out->kind = CAPY_JSV_FLOAT; out->u.f = 0.69314718055994530942; return CAPY_JS_OK;
    }
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_CANVAS_CTX) {
    return capy_js_canvas_get_prop(vm, obj->u.idx, prop, prop_len, out);
  }
  if (obj->kind == CAPY_JSV_WINDOW) {
    if (!bridge_rt_events_ok(vm)) return bridge_sandbox_fail(vm);
    if (capy_js_mem_eq(prop, prop_len, "innerWidth", 10u)) {
      out->kind = CAPY_JSV_INT; out->u.i = (int64_t)vm->rt->viewport_width; return CAPY_JS_OK;
    }
    if (capy_js_mem_eq(prop, prop_len, "innerHeight", 11u)) {
      out->kind = CAPY_JSV_INT; out->u.i = (int64_t)vm->rt->viewport_height; return CAPY_JS_OK;
    }
    if (capy_js_mem_eq(prop, prop_len, "location", 8u)) {
      if (!bridge_rt_nav_ok(vm)) return bridge_sandbox_fail(vm);
      out->kind = CAPY_JSV_LOCATION; return CAPY_JS_OK;
    }
    if (capy_js_mem_eq(prop, prop_len, "document", 8u)) {
      out->kind = CAPY_JSV_DOCUMENT; return CAPY_JS_OK;
    }
    if (capy_js_mem_eq(prop, prop_len, "console", 7u)) {
      out->kind = CAPY_JSV_CONSOLE; return CAPY_JS_OK;
    }
    if (capy_js_mem_eq(prop, prop_len, "Math", 4u)) {
      out->kind = CAPY_JSV_MATH; return CAPY_JS_OK;
    }
    if (capy_js_mem_eq(prop, prop_len, "Date", 4u)) {
      out->kind = CAPY_JSV_DATE; return CAPY_JS_OK;
    }
    if (capy_js_mem_eq(prop, prop_len, "performance", 11u)) {
      out->kind = CAPY_JSV_PERFORMANCE; return CAPY_JS_OK;
    }
    return bridge_sandbox_fail(vm);
  }
  if (obj->kind == CAPY_JSV_LOCATION) {
    if (!bridge_rt_nav_ok(vm)) return bridge_sandbox_fail(vm);
    if (capy_js_mem_eq(prop, prop_len, "href", 4u)) {
      return capy_js_alloc_string(vm, vm->rt->page_url,
                                  capy_js_cstr_len(vm->rt->page_url), out);
    }
    return bridge_sandbox_fail(vm);
  }
  if (obj->kind == CAPY_JSV_DOCUMENT) {
    if (capy_js_mem_eq(prop, prop_len, "title", 5u)) {
      size_t n;
      int rc = bridge_require_cap(vm, CAPY_JS_CAP_READ_TITLE);
      if (rc != CAPY_JS_OK) return rc;
      n = capy_dom_get_title(vm->doc, buf, sizeof(buf));
      return capy_js_alloc_string(vm, buf, n, out);
    }
    if (capy_js_mem_eq(prop, prop_len, "body", 4u)) {
      size_t idx;
      int rc = bridge_require_cap(vm, CAPY_JS_CAP_GET_BY_ID);
      if (rc != CAPY_JS_OK) return rc;
      idx = capy_dom_query_selector(vm->doc, "body", 4u);
      if (idx == CAPY_DOM_NONE) { out->kind = CAPY_JSV_NULL; return CAPY_JS_OK; }
      out->kind = CAPY_JSV_ELEMENT;
      out->u.idx = idx;
      return CAPY_JS_OK;
    }
    if (capy_js_mem_eq(prop, prop_len, "location", 8u)) {
      if (!bridge_rt_nav_ok(vm)) return bridge_sandbox_fail(vm);
      out->kind = CAPY_JSV_LOCATION;
      return CAPY_JS_OK;
    }
    return bridge_sandbox_fail(vm);
  }
  if (obj->kind == CAPY_JSV_ELEMENT) {
    const struct capy_dom_node *n = capy_dom_node_at(vm->doc, obj->u.idx);
    if (!n) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    if (capy_js_mem_eq(prop, prop_len, "textContent", 11u) ||
        capy_js_mem_eq(prop, prop_len, "innerText", 9u)) {
      size_t len;
      int rc = bridge_require_cap(vm, CAPY_JS_CAP_READ_TEXT);
      if (rc != CAPY_JS_OK) return rc;
      len = capy_dom_get_text(vm->doc, obj->u.idx, buf, sizeof(buf));
      return capy_js_alloc_string(vm, buf, len, out);
    }
    if (capy_js_mem_eq(prop, prop_len, "id", 2u) ||
        capy_js_mem_eq(prop, prop_len, "className", 9u) ||
        capy_js_mem_eq(prop, prop_len, "src", 3u) ||
        capy_js_mem_eq(prop, prop_len, "value", 5u)) {
      const char *an = capy_js_mem_eq(prop, prop_len, "className", 9u) ? "class"
                       : (capy_js_mem_eq(prop, prop_len, "id", 2u) ? "id"
                       : (capy_js_mem_eq(prop, prop_len, "src", 3u) ? "src" : "value"));
      size_t voff = 0, vlen = 0;
      int rc = bridge_require_cap(vm, CAPY_JS_CAP_READ_ATTR);
      if (rc != CAPY_JS_OK) return rc;
      if (!capy_dom_find_attr(vm->doc, n, an, &voff, &vlen)) {
        return capy_js_alloc_string(vm, "", 0u, out);
      }
      return capy_js_alloc_string(vm, vm->doc->strings + voff, vlen, out);
    }
    if (capy_js_mem_eq(prop, prop_len, "width", 5u) ||
        capy_js_mem_eq(prop, prop_len, "height", 6u)) {
      int is_w = capy_js_mem_eq(prop, prop_len, "width", 5u);
      size_t voff = 0, vlen = 0;
      int ok = 0;
      int64_t dim = capy_js_str_eq(n->name, "canvas") ? (is_w ? 320 : 200) : 0;
      if (capy_dom_find_attr(vm->doc, n, is_w ? "width" : "height", &voff, &vlen)) {
        int64_t p = capy_js_parse_int_str(vm->doc->strings + voff, vlen, 10, &ok);
        if (ok && p > 0) dim = p;
      }
      if (vm->rt && capy_js_str_eq(n->name, "canvas")) {
        size_t ci;
        for (ci = 0; ci < CAPY_JS_MAX_CANVASES; ci++) {
          if (vm->rt->canvases[ci].in_use &&
              vm->rt->canvases[ci].dom_node == obj->u.idx) {
            dim = is_w ? (int64_t)vm->rt->canvases[ci].width
                       : (int64_t)vm->rt->canvases[ci].height;
          }
        }
      }
      out->kind = CAPY_JSV_INT;
      out->u.i = dim;
      return CAPY_JS_OK;
    }
    if (capy_js_mem_eq(prop, prop_len, "paused", 6u) &&
        capy_js_str_eq(n->name, "video")) {
      size_t voff = 0, vlen = 0;
      int rc = bridge_require_cap(vm, CAPY_JS_CAP_MEDIA_CTRL);
      int paused = 1;
      if (rc != CAPY_JS_OK) return rc;
      if (capy_dom_find_attr(vm->doc, n, "data-capy-state", &voff, &vlen)) {
        if (capy_js_mem_eq(vm->doc->strings + voff, vlen, "playing", 7u)) paused = 0;
      } else if (capy_dom_find_attr(vm->doc, n, "autoplay", NULL, NULL)) {
        paused = 0;
      }
      out->kind = CAPY_JSV_BOOL;
      out->u.i = paused ? 1 : 0;
      return CAPY_JS_OK;
    }
    if (capy_js_mem_eq(prop, prop_len, "tagName", 7u)) {
      size_t i, tlen = capy_js_cstr_len(n->name);
      int rc = bridge_require_cap(vm, CAPY_JS_CAP_READ_TEXT);
      if (rc != CAPY_JS_OK) return rc;
      if (tlen >= sizeof(buf)) tlen = sizeof(buf) - 1u;
      for (i = 0; i < tlen; i++) {
        char c = n->name[i];
        buf[i] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
      }
      return capy_js_alloc_string(vm, buf, tlen, out);
    }
    return bridge_sandbox_fail(vm);
  }
  return bridge_sandbox_fail(vm);
}

int capy_js_bridge_set_prop(struct capy_js_vm *vm, const struct capy_js_val *obj,
                            const char *prop, size_t prop_len,
                            const struct capy_js_val *val) {
  struct capy_js_val s;
  const char *bytes;
  size_t len = 0;
  int rc;
  if (capy_js_bridge_is_blocked_prop(prop, prop_len)) {
    return bridge_sandbox_fail(vm);
  }
  if (obj->kind == CAPY_JSV_OBJECT) {
    return capy_js_obj_set(vm, obj->u.idx, prop, prop_len, val);
  }
  if (obj->kind == CAPY_JSV_ARRAY &&
      capy_js_mem_eq(prop, prop_len, "length", 6u)) {
    int64_t nlen = capy_js_to_i64(vm, val);
    if (obj->u.idx >= vm->array_cap || !vm->arrays[obj->u.idx].in_use) {
      return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    }
    if (nlen < 0) nlen = 0;
    if ((size_t)nlen < vm->arrays[obj->u.idx].len) {
      vm->arrays[obj->u.idx].len = (size_t)nlen;
    }
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_CANVAS_CTX) {
    return capy_js_canvas_set_prop(vm, obj->u.idx, prop, prop_len, val);
  }
  if (obj->kind == CAPY_JSV_LOCATION &&
      capy_js_mem_eq(prop, prop_len, "href", 4u)) {
    return bridge_set_redirect(vm, val);
  }
  if ((obj->kind == CAPY_JSV_WINDOW || obj->kind == CAPY_JSV_DOCUMENT) &&
      capy_js_mem_eq(prop, prop_len, "location", 8u)) {
    return bridge_set_redirect(vm, val);
  }
  if (obj->kind == CAPY_JSV_DOCUMENT &&
      capy_js_mem_eq(prop, prop_len, "title", 5u)) {
    rc = bridge_require_cap(vm, CAPY_JS_CAP_WRITE_TITLE);
    if (rc != CAPY_JS_OK) return rc;
    rc = bridge_charge_mutation(vm);
    if (rc != CAPY_JS_OK) return rc;
    rc = capy_js_to_string(vm, val, &s);
    if (rc != CAPY_JS_OK) return rc;
    bytes = capy_js_val_bytes(vm, &s, &len);
    if (!capy_dom_set_title(vm->doc, bytes, len)) {
      return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    }
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_ELEMENT &&
      (capy_js_mem_eq(prop, prop_len, "textContent", 11u) ||
       capy_js_mem_eq(prop, prop_len, "innerText", 9u))) {
    rc = bridge_require_cap(vm, CAPY_JS_CAP_WRITE_TEXT);
    if (rc != CAPY_JS_OK) return rc;
    rc = bridge_charge_mutation(vm);
    if (rc != CAPY_JS_OK) return rc;
    rc = capy_js_to_string(vm, val, &s);
    if (rc != CAPY_JS_OK) return rc;
    bytes = capy_js_val_bytes(vm, &s, &len);
    if (!capy_dom_set_text(vm->doc, obj->u.idx, bytes, len)) {
      return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    }
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_ELEMENT &&
      (capy_js_mem_eq(prop, prop_len, "className", 9u) ||
       capy_js_mem_eq(prop, prop_len, "value", 5u))) {
    const char *an = capy_js_mem_eq(prop, prop_len, "className", 9u) ? "class" : "value";
    rc = bridge_require_cap(vm, CAPY_JS_CAP_WRITE_ATTR);
    if (rc != CAPY_JS_OK) return rc;
    rc = bridge_charge_mutation(vm);
    if (rc != CAPY_JS_OK) return rc;
    rc = capy_js_to_string(vm, val, &s);
    if (rc != CAPY_JS_OK) return rc;
    bytes = capy_js_val_bytes(vm, &s, &len);
    if (!capy_dom_set_attr(vm->doc, obj->u.idx, an, capy_js_cstr_len(an),
                           bytes, len)) {
      return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    }
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_ELEMENT && capy_js_mem_eq(prop, prop_len, "src", 3u)) {
    rc = bridge_require_cap(vm, CAPY_JS_CAP_WRITE_ATTR);
    if (rc != CAPY_JS_OK) return rc;
    rc = capy_js_to_string(vm, val, &s);
    if (rc != CAPY_JS_OK) return rc;
    bytes = capy_js_val_bytes(vm, &s, &len);
    if (!bridge_is_safe_url_attr_value(bytes, len)) return bridge_sandbox_fail(vm);
    rc = bridge_charge_mutation(vm);
    if (rc != CAPY_JS_OK) return rc;
    if (!capy_dom_set_attr(vm->doc, obj->u.idx, "src", 3u, bytes, len)) {
      return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    }
    return CAPY_JS_OK;
  }
  return bridge_sandbox_fail(vm);
}

static void bridge_console_append(struct capy_js_vm *vm, const char *s,
                                  size_t len) {
  size_t i;
  struct capy_js_report *r = vm->report;
  if (!r) return;
  for (i = 0; i < len && r->console_len + 1u < CAPY_JS_CONSOLE_MAX; i++) {
    r->console_log[r->console_len++] = s[i];
  }
  r->console_log[r->console_len] = '\0';
}

int capy_js_bridge_call_method(struct capy_js_vm *vm,
                               const struct capy_js_val *obj,
                               const char *method, size_t method_len,
                               const struct capy_js_val *args, size_t argc,
                               struct capy_js_val *out) {
  int rc;
  struct capy_js_val s0, s1;
  capy_js_val_undef(out);
  if (capy_js_bridge_is_blocked_prop(method, method_len)) {
    return bridge_sandbox_fail(vm);
  }
  if (obj->kind == CAPY_JSV_OBJECT) {
    struct capy_js_val fn;
    rc = capy_js_obj_get(vm, obj->u.idx, method, method_len, &fn);
    if (rc != CAPY_JS_OK) return rc;
    if (fn.kind == CAPY_JSV_FUNC) {
      return capy_js_call_func_idx(vm, fn.u.idx, args, argc, out);
    }
    if (fn.kind == CAPY_JSV_NATIVE_FN) {
      return capy_js_bridge_call_native(vm, (enum capy_js_native_id)fn.u.idx,
                                        args, argc, out);
    }
    return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
  }
  if (obj->kind == CAPY_JSV_ARRAY) {
    return capy_js_builtins_call_array(vm, obj->u.idx, method, method_len, args,
                                       argc, out);
  }
  if (obj->kind == CAPY_JSV_STRING) {
    return capy_js_builtins_call_string(vm, obj, method, method_len, args, argc,
                                        out);
  }
  if (obj->kind == CAPY_JSV_MATH) {
    return capy_js_builtins_call_math(vm, method, method_len, args, argc, out);
  }
  if ((obj->kind == CAPY_JSV_DATE || obj->kind == CAPY_JSV_PERFORMANCE) &&
      capy_js_mem_eq(method, method_len, "now", 3u)) {
    capy_js_val_num(out, vm->rt ? (double)vm->rt->now_ms : 0.0);
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_CANVAS_CTX) {
    return capy_js_canvas_call_method(vm, obj->u.idx, method, method_len, args,
                                      argc, out);
  }
  if (obj->kind == CAPY_JSV_LOCATION &&
      (capy_js_mem_eq(method, method_len, "assign", 6u) ||
       capy_js_mem_eq(method, method_len, "replace", 7u))) {
    if (argc < 1u) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    return bridge_set_redirect(vm, &args[0]);
  }
  if (obj->kind == CAPY_JSV_WINDOW) {
    struct capy_js_val nv;
    int handled = 0;
    if (!bridge_rt_events_ok(vm)) return bridge_sandbox_fail(vm);
    rc = capy_js_bridge_resolve_ident(vm, method, method_len, &nv, &handled);
    if (rc != CAPY_JS_OK) return rc;
    if (handled && nv.kind == CAPY_JSV_NATIVE_FN) {
      return capy_js_bridge_call_native(vm, (enum capy_js_native_id)nv.u.idx,
                                        args, argc, out);
    }
    return bridge_sandbox_fail(vm);
  }
  if (obj->kind == CAPY_JSV_DOCUMENT &&
      capy_js_mem_eq(method, method_len, "getElementById", 14u)) {
    const char *idb;
    size_t idl = 0, idx;
    rc = bridge_require_cap(vm, CAPY_JS_CAP_GET_BY_ID);
    if (rc != CAPY_JS_OK) return rc;
    if (argc < 1u) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    rc = capy_js_to_string(vm, &args[0], &s0);
    if (rc != CAPY_JS_OK) return rc;
    idb = capy_js_val_bytes(vm, &s0, &idl);
    idx = capy_dom_find_by_id(vm->doc, idb, idl);
    if (idx == CAPY_DOM_NONE) { out->kind = CAPY_JSV_NULL; return CAPY_JS_OK; }
    out->kind = CAPY_JSV_ELEMENT;
    out->u.idx = idx;
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_DOCUMENT &&
      capy_js_mem_eq(method, method_len, "querySelector", 13u)) {
    const char *sb;
    size_t sl = 0, idx;
    rc = bridge_require_cap(vm, CAPY_JS_CAP_GET_BY_ID);
    if (rc != CAPY_JS_OK) return rc;
    if (argc < 1u) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    rc = capy_js_to_string(vm, &args[0], &s0);
    if (rc != CAPY_JS_OK) return rc;
    sb = capy_js_val_bytes(vm, &s0, &sl);
    idx = capy_dom_query_selector(vm->doc, sb, sl);
    if (idx == CAPY_DOM_NONE) { out->kind = CAPY_JSV_NULL; return CAPY_JS_OK; }
    out->kind = CAPY_JSV_ELEMENT;
    out->u.idx = idx;
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_DOCUMENT &&
      (capy_js_mem_eq(method, method_len, "addEventListener", 16u) ||
       capy_js_mem_eq(method, method_len, "removeEventListener", 19u))) {
    return capy_js_bridge_call_native(
        vm,
        capy_js_mem_eq(method, method_len, "addEventListener", 16u)
            ? NAT_ADD_EVENT_LISTENER
            : NAT_REMOVE_EVENT_LISTENER,
        args, argc, out);
  }
  if (obj->kind == CAPY_JSV_DOCUMENT &&
      capy_js_mem_eq(method, method_len, "createElement", 13u)) {
    static const char *const safe_tags[] = {
        "div",     "p",       "span",   "h1",     "h2",     "h3",     "ul",
        "li",      "a",       "img",    "video",  "source", "section",
        "article", "header",  "footer", "button", "figure", "figcaption",
        "canvas",  "input",   "form",   "hr",     "textarea", "select",
        "option",  "label",   "br"};
    const char *tb;
    size_t tlen = 0, i, idx;
    char lc[32];
    int allowed = 0;
    rc = bridge_require_cap(vm, CAPY_JS_CAP_CREATE_ELEM);
    if (rc != CAPY_JS_OK) return rc;
    if (argc < 1u) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    rc = capy_js_to_string(vm, &args[0], &s0);
    if (rc != CAPY_JS_OK) return rc;
    tb = capy_js_val_bytes(vm, &s0, &tlen);
    if (tlen == 0 || tlen >= sizeof(lc)) return bridge_sandbox_fail(vm);
    for (i = 0; i < tlen; i++) lc[i] = capy_js_ascii_lower(tb[i]);
    lc[tlen] = '\0';
    for (i = 0; i < sizeof(safe_tags) / sizeof(safe_tags[0]); i++) {
      if (capy_js_str_eq(lc, safe_tags[i])) { allowed = 1; break; }
    }
    if (!allowed) return bridge_sandbox_fail(vm);
    rc = bridge_charge_mutation(vm);
    if (rc != CAPY_JS_OK) return rc;
    idx = capy_dom_create_element(vm->doc, lc, tlen);
    if (idx == CAPY_DOM_NONE) return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    out->kind = CAPY_JSV_ELEMENT;
    out->u.idx = idx;
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_ELEMENT &&
      capy_js_mem_eq(method, method_len, "getContext", 10u)) {
    const char *cb;
    size_t clen = 0, cidx = 0;
    if (argc < 1u) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    rc = capy_js_to_string(vm, &args[0], &s0);
    if (rc != CAPY_JS_OK) return rc;
    cb = capy_js_val_bytes(vm, &s0, &clen);
    if (!bridge_ascii_eq_ci(cb, clen, "2d")) {
      out->kind = CAPY_JSV_NULL;
      return CAPY_JS_OK;
    }
    rc = capy_js_canvas_get_or_create(vm, obj->u.idx, &cidx);
    if (rc != CAPY_JS_OK) return rc;
    out->kind = CAPY_JSV_CANVAS_CTX;
    out->u.idx = cidx;
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_ELEMENT &&
      (capy_js_mem_eq(method, method_len, "addEventListener", 16u) ||
       capy_js_mem_eq(method, method_len, "removeEventListener", 19u))) {
    const char *eb;
    size_t elen = 0;
    if (!bridge_rt_events_ok(vm)) return bridge_sandbox_fail(vm);
    if (argc < 2u || args[1].kind != CAPY_JSV_FUNC) {
      return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    }
    rc = capy_js_to_string(vm, &args[0], &s0);
    if (rc != CAPY_JS_OK) return rc;
    eb = capy_js_val_bytes(vm, &s0, &elen);
    if (capy_js_mem_eq(method, method_len, "addEventListener", 16u)) {
      if (!capy_js_rt_add_listener(vm->rt, eb, elen, obj->u.idx, args[1].u.idx)) {
        return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
      }
    } else {
      capy_js_rt_remove_listener(vm->rt, eb, elen, obj->u.idx, args[1].u.idx);
    }
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_ELEMENT &&
      capy_js_mem_eq(method, method_len, "getBoundingClientRect", 21u)) {
    struct capy_js_val rect, v0, vw, vh;
    if (capy_js_obj_new(vm, &rect) != CAPY_JS_OK) return vm->error;
    v0.kind = CAPY_JSV_INT; v0.u.i = 0;
    capy_js_bridge_get_prop(vm, obj, "width", 5u, &vw);
    capy_js_bridge_get_prop(vm, obj, "height", 6u, &vh);
    capy_js_obj_set(vm, rect.u.idx, "left", 4u, &v0);
    capy_js_obj_set(vm, rect.u.idx, "top", 3u, &v0);
    capy_js_obj_set(vm, rect.u.idx, "width", 5u, &vw);
    capy_js_obj_set(vm, rect.u.idx, "height", 6u, &vh);
    *out = rect;
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_ELEMENT &&
      capy_js_mem_eq(method, method_len, "appendChild", 11u)) {
    rc = bridge_require_cap(vm, CAPY_JS_CAP_CREATE_ELEM);
    if (rc != CAPY_JS_OK) return rc;
    if (argc < 1u || args[0].kind != CAPY_JSV_ELEMENT) {
      return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    }
    rc = bridge_charge_mutation(vm);
    if (rc != CAPY_JS_OK) return rc;
    if (!capy_dom_attach_child(vm->doc, obj->u.idx, args[0].u.idx)) {
      return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    }
    *out = args[0];
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_ELEMENT &&
      (capy_js_mem_eq(method, method_len, "play", 4u) ||
       capy_js_mem_eq(method, method_len, "pause", 5u))) {
    const struct capy_dom_node *n = capy_dom_node_at(vm->doc, obj->u.idx);
    int is_play = capy_js_mem_eq(method, method_len, "play", 4u);
    rc = bridge_require_cap(vm, CAPY_JS_CAP_MEDIA_CTRL);
    if (rc != CAPY_JS_OK) return rc;
    if (!n || !capy_js_str_eq(n->name, "video")) {
      return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    }
    rc = bridge_charge_mutation(vm);
    if (rc != CAPY_JS_OK) return rc;
    if (!capy_dom_set_attr(vm->doc, obj->u.idx, "data-capy-state", 15u,
                           is_play ? "playing" : "paused",
                           is_play ? 7u : 6u)) {
      return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    }
    if (vm->report) {
      if (is_play) vm->report->media_play_requests++;
      else vm->report->media_pause_requests++;
    }
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_ELEMENT &&
      capy_js_mem_eq(method, method_len, "getAttribute", 12u)) {
    const struct capy_dom_node *n = capy_dom_node_at(vm->doc, obj->u.idx);
    const char *ab;
    size_t alen = 0, i, voff = 0, vlen = 0;
    char lc[32];
    rc = bridge_require_cap(vm, CAPY_JS_CAP_READ_ATTR);
    if (rc != CAPY_JS_OK) return rc;
    if (!n || argc < 1u) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    rc = capy_js_to_string(vm, &args[0], &s0);
    if (rc != CAPY_JS_OK) return rc;
    ab = capy_js_val_bytes(vm, &s0, &alen);
    if (!bridge_is_safe_attr_name(ab, alen)) return bridge_sandbox_fail(vm);
    for (i = 0; i < alen; i++) lc[i] = capy_js_ascii_lower(ab[i]);
    lc[alen] = '\0';
    if (!capy_dom_find_attr(vm->doc, n, lc, &voff, &vlen)) {
      out->kind = CAPY_JSV_NULL;
      return CAPY_JS_OK;
    }
    return capy_js_alloc_string(vm, vm->doc->strings + voff, vlen, out);
  }
  if (obj->kind == CAPY_JSV_ELEMENT &&
      capy_js_mem_eq(method, method_len, "setAttribute", 12u)) {
    const char *ab;
    const char *vb;
    size_t alen = 0, vlen = 0;
    rc = bridge_require_cap(vm, CAPY_JS_CAP_WRITE_ATTR);
    if (rc != CAPY_JS_OK) return rc;
    if (argc < 2u) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    rc = capy_js_to_string(vm, &args[0], &s0);
    if (rc != CAPY_JS_OK) return rc;
    rc = capy_js_to_string(vm, &args[1], &s1);
    if (rc != CAPY_JS_OK) return rc;
    ab = capy_js_val_bytes(vm, &s0, &alen);
    vb = capy_js_val_bytes(vm, &s1, &vlen);
    if (!bridge_is_safe_attr_name(ab, alen)) return bridge_sandbox_fail(vm);
    if ((bridge_ascii_eq_ci(ab, alen, "href") ||
         bridge_ascii_eq_ci(ab, alen, "src")) &&
        !bridge_is_safe_url_attr_value(vb, vlen)) {
      return bridge_sandbox_fail(vm);
    }
    rc = bridge_charge_mutation(vm);
    if (rc != CAPY_JS_OK) return rc;
    if (!capy_dom_set_attr(vm->doc, obj->u.idx, ab, alen, vb, vlen)) {
      return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    }
    return CAPY_JS_OK;
  }
  if (obj->kind == CAPY_JSV_CONSOLE &&
      (capy_js_mem_eq(method, method_len, "log", 3u) ||
       capy_js_mem_eq(method, method_len, "info", 4u) ||
       capy_js_mem_eq(method, method_len, "warn", 4u) ||
       capy_js_mem_eq(method, method_len, "error", 5u))) {
    size_t i;
    rc = bridge_require_cap(vm, CAPY_JS_CAP_CONSOLE_LOG);
    if (rc != CAPY_JS_OK) return rc;
    for (i = 0; i < argc; i++) {
      size_t slen = 0;
      const char *sb;
      if (i > 0) bridge_console_append(vm, " ", 1u);
      rc = capy_js_to_string(vm, &args[i], &s0);
      if (rc != CAPY_JS_OK) return rc;
      sb = capy_js_val_bytes(vm, &s0, &slen);
      bridge_console_append(vm, sb, slen);
    }
    bridge_console_append(vm, "\n", 1u);
    return CAPY_JS_OK;
  }
  return bridge_sandbox_fail(vm);
}
