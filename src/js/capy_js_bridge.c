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

int capy_js_bridge_is_blocked_ident(const char *name, size_t len) {
  static const char *const blocked[] = {
      "eval",          "Function",   "syscall",         "capy_syscall",
      "process",       "require",    "import",          "window",
      "globalThis",    "self",       "top",             "parent",
      "fetch",         "XMLHttpRequest", "WebSocket",   "Worker",
      "SharedArrayBuffer", "localStorage", "sessionStorage", "indexedDB",
      "navigator",     "location",   "history",         "alert",
      "prompt",        "confirm"};
  return bridge_list_match(blocked, sizeof(blocked) / sizeof(blocked[0]), name,
                           len);
}

int capy_js_bridge_is_blocked_prop(const char *name, size_t len) {
  static const char *const blocked[] = {
      "__proto__", "prototype",          "constructor", "cookie",
      "domain",    "write",              "writeln",     "open",
      "close",     "innerHTML",          "outerHTML",
      "insertAdjacentHTML", "execCommand", "eval",      "Function"};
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
  return CAPY_JS_OK;
}

static int bridge_ascii_eq_ci(const char *s, size_t len, const char *lit) {
  size_t i;
  size_t l = capy_js_cstr_len(lit);
  if (len != l) return 0;
  for (i = 0; i < l; i++) {
    if (capy_js_ascii_lower(s[i]) != capy_js_ascii_lower(lit[i])) return 0;
  }
  return 1;
}

static int bridge_is_safe_attr_name(const char *name, size_t len) {
  static const char *const allow[] = {
      "id",    "class", "title", "lang", "dir",         "role",
      "alt",   "href",  "src",   "poster", "controls",  "autoplay",
      "loop",  "muted", "width", "height", "name",      "value",
      "placeholder",    "type",  "aria-label",          "aria-hidden"};
  size_t i;
  char norm[32];
  if (len == 0 || len >= sizeof(norm)) return 0;
  for (i = 0; i < len; i++) norm[i] = capy_js_ascii_lower(name[i]);
  norm[len] = '\0';
  /* Reject inline event handlers (on*) unconditionally. */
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

static int bridge_starts_with_ci(const char *s, size_t len, const char *pfx) {
  size_t i;
  size_t plen = capy_js_cstr_len(pfx);
  if (len < plen) return 0;
  for (i = 0; i < plen; i++) {
    if (capy_js_ascii_lower(s[i]) != capy_js_ascii_lower(pfx[i])) return 0;
  }
  return 1;
}

static int bridge_is_safe_url_attr_value(const char *val, size_t len) {
  size_t start = 0;
  while (start < len &&
         ((unsigned char)val[start] <= 0x20u)) {
    start++;
  }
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

int capy_js_bridge_resolve_ident(struct capy_js_vm *vm, const char *name,
                                 size_t len, struct capy_js_val *out,
                                 int *handled) {
  *handled = 0;
  if (capy_js_bridge_is_blocked_ident(name, len)) {
    return bridge_sandbox_fail(vm);
  }
  if (capy_js_mem_eq(name, len, "document", 8u)) {
    out->kind = VAL_DOCUMENT;
    out->num = 0;
    out->off = 0;
    out->len = 0;
    out->node_idx = CAPY_DOM_NONE;
    *handled = 1;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(name, len, "console", 7u)) {
    out->kind = VAL_CONSOLE;
    out->num = 0;
    out->off = 0;
    out->len = 0;
    out->node_idx = CAPY_DOM_NONE;
    *handled = 1;
    return CAPY_JS_OK;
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
  if (obj->kind == VAL_STRING &&
      capy_js_mem_eq(prop, prop_len, "length", 6u)) {
    out->kind = VAL_INT;
    out->num = (int64_t)obj->len;
    out->off = 0;
    out->len = 0;
    out->node_idx = CAPY_DOM_NONE;
    return CAPY_JS_OK;
  }
  if (obj->kind == VAL_DOCUMENT) {
    if (capy_js_mem_eq(prop, prop_len, "title", 5u)) {
      size_t n;
      int rc = bridge_require_cap(vm, CAPY_JS_CAP_READ_TITLE);
      if (rc != CAPY_JS_OK) return rc;
      n = capy_dom_get_title(vm->doc, buf, sizeof(buf));
      return capy_js_alloc_string(vm, buf, n, out);
    }
    return bridge_sandbox_fail(vm);
  }
  if (obj->kind == VAL_ELEMENT) {
    const struct capy_dom_node *n = capy_dom_node_at(vm->doc, obj->node_idx);
    if (!n) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    if (capy_js_mem_eq(prop, prop_len, "textContent", 11u) ||
        capy_js_mem_eq(prop, prop_len, "innerText", 9u)) {
      size_t len;
      int rc = bridge_require_cap(vm, CAPY_JS_CAP_READ_TEXT);
      if (rc != CAPY_JS_OK) return rc;
      len = capy_dom_get_text(vm->doc, obj->node_idx, buf, sizeof(buf));
      return capy_js_alloc_string(vm, buf, len, out);
    }
    if (capy_js_mem_eq(prop, prop_len, "id", 2u)) {
      size_t voff = 0, vlen = 0;
      int rc = bridge_require_cap(vm, CAPY_JS_CAP_READ_ATTR);
      if (rc != CAPY_JS_OK) return rc;
      if (!capy_dom_find_attr(vm->doc, n, "id", &voff, &vlen)) {
        return capy_js_alloc_string(vm, "", 0, out);
      }
      return capy_js_alloc_string(vm, vm->doc->strings + voff, vlen, out);
    }
    if (capy_js_mem_eq(prop, prop_len, "className", 9u)) {
      size_t voff = 0, vlen = 0;
      int rc = bridge_require_cap(vm, CAPY_JS_CAP_READ_ATTR);
      if (rc != CAPY_JS_OK) return rc;
      if (!capy_dom_find_attr(vm->doc, n, "class", &voff, &vlen)) {
        return capy_js_alloc_string(vm, "", 0, out);
      }
      return capy_js_alloc_string(vm, vm->doc->strings + voff, vlen, out);
    }
    if (capy_js_mem_eq(prop, prop_len, "src", 3u)) {
      size_t voff = 0, vlen = 0;
      int rc = bridge_require_cap(vm, CAPY_JS_CAP_READ_ATTR);
      if (rc != CAPY_JS_OK) return rc;
      if (!capy_dom_find_attr(vm->doc, n, "src", &voff, &vlen)) {
        return capy_js_alloc_string(vm, "", 0, out);
      }
      return capy_js_alloc_string(vm, vm->doc->strings + voff, vlen, out);
    }
    if (capy_js_mem_eq(prop, prop_len, "paused", 6u) &&
        capy_js_str_eq(n->name, "video")) {
      size_t voff = 0, vlen = 0;
      int rc = bridge_require_cap(vm, CAPY_JS_CAP_MEDIA_CTRL);
      int paused = 1;
      if (rc != CAPY_JS_OK) return rc;
      if (capy_dom_find_attr(vm->doc, n, "data-capy-state", &voff, &vlen)) {
        if (capy_js_mem_eq(vm->doc->strings + voff, vlen, "playing", 7u)) {
          paused = 0;
        }
      } else if (capy_dom_find_attr(vm->doc, n, "autoplay", NULL, NULL)) {
        paused = 0;
      }
      out->kind = VAL_BOOL;
      out->num = paused ? 1 : 0;
      out->off = 0;
      out->len = 0;
      out->node_idx = CAPY_DOM_NONE;
      return CAPY_JS_OK;
    }
    if (capy_js_mem_eq(prop, prop_len, "tagName", 7u)) {
      size_t i;
      size_t tlen = capy_js_cstr_len(n->name);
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
  if (obj->kind == VAL_DOCUMENT && capy_js_mem_eq(prop, prop_len, "title", 5u)) {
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
  if (obj->kind == VAL_ELEMENT &&
      (capy_js_mem_eq(prop, prop_len, "textContent", 11u) ||
       capy_js_mem_eq(prop, prop_len, "innerText", 9u))) {
    rc = bridge_require_cap(vm, CAPY_JS_CAP_WRITE_TEXT);
    if (rc != CAPY_JS_OK) return rc;
    rc = bridge_charge_mutation(vm);
    if (rc != CAPY_JS_OK) return rc;
    rc = capy_js_to_string(vm, val, &s);
    if (rc != CAPY_JS_OK) return rc;
    bytes = capy_js_val_bytes(vm, &s, &len);
    if (!capy_dom_set_text(vm->doc, obj->node_idx, bytes, len)) {
      return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    }
    return CAPY_JS_OK;
  }
  if (obj->kind == VAL_ELEMENT &&
      capy_js_mem_eq(prop, prop_len, "className", 9u)) {
    rc = bridge_require_cap(vm, CAPY_JS_CAP_WRITE_ATTR);
    if (rc != CAPY_JS_OK) return rc;
    rc = bridge_charge_mutation(vm);
    if (rc != CAPY_JS_OK) return rc;
    rc = capy_js_to_string(vm, val, &s);
    if (rc != CAPY_JS_OK) return rc;
    bytes = capy_js_val_bytes(vm, &s, &len);
    if (!capy_dom_set_attr(vm->doc, obj->node_idx, "class", 5u, bytes, len)) {
      return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    }
    return CAPY_JS_OK;
  }
  if (obj->kind == VAL_ELEMENT && capy_js_mem_eq(prop, prop_len, "src", 3u)) {
    rc = bridge_require_cap(vm, CAPY_JS_CAP_WRITE_ATTR);
    if (rc != CAPY_JS_OK) return rc;
    rc = capy_js_to_string(vm, val, &s);
    if (rc != CAPY_JS_OK) return rc;
    bytes = capy_js_val_bytes(vm, &s, &len);
    if (!bridge_is_safe_url_attr_value(bytes, len)) {
      return bridge_sandbox_fail(vm);
    }
    rc = bridge_charge_mutation(vm);
    if (rc != CAPY_JS_OK) return rc;
    if (!capy_dom_set_attr(vm->doc, obj->node_idx, "src", 3u, bytes, len)) {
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
  struct capy_js_val s0;
  struct capy_js_val s1;
  if (capy_js_bridge_is_blocked_prop(method, method_len)) {
    return bridge_sandbox_fail(vm);
  }
  if (obj->kind == VAL_DOCUMENT &&
      capy_js_mem_eq(method, method_len, "getElementById", 14u)) {
    const char *id_bytes;
    size_t id_len = 0;
    size_t idx;
    rc = bridge_require_cap(vm, CAPY_JS_CAP_GET_BY_ID);
    if (rc != CAPY_JS_OK) return rc;
    if (argc < 1u) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    rc = capy_js_to_string(vm, &args[0], &s0);
    if (rc != CAPY_JS_OK) return rc;
    id_bytes = capy_js_val_bytes(vm, &s0, &id_len);
    idx = capy_dom_find_by_id(vm->doc, id_bytes, id_len);
    if (idx == CAPY_DOM_NONE) {
      out->kind = VAL_NULL;
      out->node_idx = CAPY_DOM_NONE;
      return CAPY_JS_OK;
    }
    out->kind = VAL_ELEMENT;
    out->node_idx = idx;
    return CAPY_JS_OK;
  }
  if (obj->kind == VAL_DOCUMENT &&
      capy_js_mem_eq(method, method_len, "querySelector", 13u)) {
    const char *sel_bytes;
    size_t sel_len = 0;
    size_t idx;
    rc = bridge_require_cap(vm, CAPY_JS_CAP_GET_BY_ID);
    if (rc != CAPY_JS_OK) return rc;
    if (argc < 1u) return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    rc = capy_js_to_string(vm, &args[0], &s0);
    if (rc != CAPY_JS_OK) return rc;
    sel_bytes = capy_js_val_bytes(vm, &s0, &sel_len);
    idx = capy_dom_query_selector(vm->doc, sel_bytes, sel_len);
    if (idx == CAPY_DOM_NONE) {
      out->kind = VAL_NULL;
      out->node_idx = CAPY_DOM_NONE;
      return CAPY_JS_OK;
    }
    out->kind = VAL_ELEMENT;
    out->node_idx = idx;
    return CAPY_JS_OK;
  }
  if (obj->kind == VAL_DOCUMENT &&
      capy_js_mem_eq(method, method_len, "createElement", 13u)) {
    static const char *const safe_tags[] = {
        "div",     "p",       "span",   "h1",   "h2",   "h3",     "ul",
        "li",      "a",       "img",    "video", "source", "section",
        "article", "header",  "footer", "button", "figure", "figcaption"};
    const char *tb;
    size_t tlen = 0;
    char lc[32];
    size_t i;
    int allowed = 0;
    size_t idx;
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
      if (capy_js_str_eq(lc, safe_tags[i])) {
        allowed = 1;
        break;
      }
    }
    if (!allowed) return bridge_sandbox_fail(vm);
    rc = bridge_charge_mutation(vm);
    if (rc != CAPY_JS_OK) return rc;
    idx = capy_dom_create_element(vm->doc, lc, tlen);
    if (idx == CAPY_DOM_NONE) return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    out->kind = VAL_ELEMENT;
    out->node_idx = idx;
    return CAPY_JS_OK;
  }
  if (obj->kind == VAL_ELEMENT &&
      capy_js_mem_eq(method, method_len, "appendChild", 11u)) {
    rc = bridge_require_cap(vm, CAPY_JS_CAP_CREATE_ELEM);
    if (rc != CAPY_JS_OK) return rc;
    if (argc < 1u || args[0].kind != VAL_ELEMENT) {
      return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    }
    rc = bridge_charge_mutation(vm);
    if (rc != CAPY_JS_OK) return rc;
    if (!capy_dom_attach_child(vm->doc, obj->node_idx, args[0].node_idx)) {
      return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    }
    *out = args[0];
    return CAPY_JS_OK;
  }
  if (obj->kind == VAL_ELEMENT &&
      (capy_js_mem_eq(method, method_len, "play", 4u) ||
       capy_js_mem_eq(method, method_len, "pause", 5u))) {
    const struct capy_dom_node *n = capy_dom_node_at(vm->doc, obj->node_idx);
    int is_play = capy_js_mem_eq(method, method_len, "play", 4u);
    rc = bridge_require_cap(vm, CAPY_JS_CAP_MEDIA_CTRL);
    if (rc != CAPY_JS_OK) return rc;
    if (!n || !capy_js_str_eq(n->name, "video")) {
      return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
    }
    rc = bridge_charge_mutation(vm);
    if (rc != CAPY_JS_OK) return rc;
    if (!capy_dom_set_attr(vm->doc, obj->node_idx, "data-capy-state", 15u,
                           is_play ? "playing" : "paused",
                           is_play ? 7u : 6u)) {
      return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    }
    if (vm->report) {
      if (is_play) vm->report->media_play_requests++;
      else vm->report->media_pause_requests++;
    }
    out->kind = VAL_UNDEFINED;
    return CAPY_JS_OK;
  }
  if (obj->kind == VAL_ELEMENT &&
      capy_js_mem_eq(method, method_len, "getAttribute", 12u)) {
    const struct capy_dom_node *n = capy_dom_node_at(vm->doc, obj->node_idx);
    const char *ab;
    size_t alen = 0;
    char lc[32];
    size_t i, voff = 0, vlen = 0;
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
      out->kind = VAL_NULL;
      return CAPY_JS_OK;
    }
    return capy_js_alloc_string(vm, vm->doc->strings + voff, vlen, out);
  }
  if (obj->kind == VAL_ELEMENT &&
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
    if (!capy_dom_set_attr(vm->doc, obj->node_idx, ab, alen, vb, vlen)) {
      return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
    }
    out->kind = VAL_UNDEFINED;
    return CAPY_JS_OK;
  }
  if (obj->kind == VAL_CONSOLE &&
      capy_js_mem_eq(method, method_len, "log", 3u)) {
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
    out->kind = VAL_UNDEFINED;
    return CAPY_JS_OK;
  }
  return bridge_sandbox_fail(vm);
}
