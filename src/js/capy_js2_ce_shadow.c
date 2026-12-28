/*
 * CapyJS 2.0 (P15b-2c, Etapa 16B): window.customElements & Shadow DOM.
 * Reuses `j2_dom_wrap_elem` and detached `capy_dom_doc` subtrees so shadow
 * descendants stay completely invisible to document.querySelector* (light DOM).
 */
#include "capy_js2_ce_shadow.h"

#include <string.h>

static int ce_tag_valid(const char *s, size_t len) {
  int has_hyphen = 0;
  size_t i;
  if (!s || len < 3u) return 0;
  if (!(s[0] >= 'a' && s[0] <= 'z')) return 0;
  for (i = 0u; i < len; ++i) {
    char c = s[i];
    if (c == '-') has_hyphen = 1;
    else if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
               c == '.' || c == '_'))
      return 0;
  }
  return has_hyphen;
}

static size_t ce_to_lower(const char *src, size_t len, char *out, size_t cap) {
  size_t i;
  if (!src || !out || cap == 0u) return 0u;
  for (i = 0u; i < len && i + 1u < cap; ++i) {
    char c = src[i];
    if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    out[i] = c;
  }
  out[i] = '\0';
  return i;
}

void j2_ce_init_globals(struct j2_vm *vm) {
  struct j2_obj *ce;
  struct j2_obj *defs;
  if (!vm || !vm->window_obj || !vm->global_env) return;
  ce = j2_obj_new(vm, NULL);
  defs = j2_obj_new(vm, NULL);
  ce->is_custom_elements = 1u;
  j2_obj_set_c(vm, ce, "_defs", j2_v_obj(defs));
  j2_obj_set_c(vm, vm->window_obj, "customElements", j2_v_obj(ce));
  j2_env_def(vm, vm->global_env, "customElements", 14u, j2_v_obj(ce), 0);
  {
    /* Minimal HTMLElement base class so `class X extends HTMLElement` works. */
    struct j2_fn *he = j2_fn_new(vm);
    if (he) {
      he->name = j2_str_c(vm, "HTMLElement");
      he->closure = vm->global_env;
      he->prototype = j2_obj_new(vm, vm->obj_proto);
      he->body_src = "";
      j2_obj_set_c(vm, vm->window_obj, "HTMLElement", j2_v_fn(he));
      j2_env_def(vm, vm->global_env, "HTMLElement", 11u, j2_v_fn(he), 0);
    }
  }
}

static struct j2_obj *ce_get_defs(struct j2_obj *ce) {
  struct j2_val dv;
  if (!ce || !j2_obj_get_raw(ce, "_defs", 5u, &dv, NULL) || dv.kind != J2_OBJ)
    return NULL;
  return (struct j2_obj *)dv.u.ptr;
}

static void ce_upgrade_existing(struct j2_vm *vm, size_t node,
                                const char *tag, size_t tlen,
                                struct j2_val ctor) {
  const struct capy_dom_node *nd;
  size_t c;
  if (!vm || !vm->doc || node == CAPY_DOM_NONE || node >= vm->doc->node_count)
    return;
  (void)tlen;
  nd = &vm->doc->nodes[node];
  if (nd->type == CAPY_DOM_ELEMENT && nd->name[0] != '\0' &&
      j2_mem_eq_ci(nd->name, strlen(nd->name), tag)) {
    if (ctor.kind == J2_FN) {
      struct j2_fn *f = (struct j2_fn *)ctor.u.ptr;
      struct j2_obj *inst = j2_obj_new(vm, f->prototype);
      struct j2_val cb;
      if (inst) {
        inst->dom_node = node;
        (void)j2_call(vm, ctor, j2_v_obj(inst), NULL, 0u);
        if (f->prototype &&
            j2_obj_get_raw(f->prototype, "connectedCallback", 17u, &cb, NULL) &&
            cb.kind == J2_FN) {
          (void)j2_call(vm, cb, j2_v_obj(inst), NULL, 0u);
        }
      }
    } else if (ctor.kind == J2_OBJ) {
      struct j2_obj *inst = j2_obj_new(vm, NULL);
      struct j2_val pv, cb;
      inst->dom_node = node;
      if (j2_obj_get_raw((struct j2_obj *)ctor.u.ptr, "prototype", 9u, &pv, NULL) &&
          pv.kind == J2_OBJ &&
          j2_obj_get_raw((struct j2_obj *)pv.u.ptr, "connectedCallback", 17u,
                         &cb, NULL) &&
          cb.kind == J2_FN) {
        (void)j2_call(vm, cb, j2_v_obj(inst), NULL, 0u);
      }
    }
  }
  c = nd->first_child;
  while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
    ce_upgrade_existing(vm, c, tag, tlen, ctor);
    c = vm->doc->nodes[c].next_sibling;
  }
}

struct j2_val j2_shadow_attach(struct j2_vm *vm, struct j2_obj *host,
                               const struct j2_val *args, size_t argc) {
  int is_open = 1;
  struct j2_val existing;
  struct j2_obj *sr;
  size_t sr_node;
  if (!vm || !vm->doc || !host || host->dom_node == CAPY_DOM_NONE ||
      host->dom_node >= vm->doc->node_count)
    return j2_v_null();
  /* Prevent attaching a second shadow root to the same host. */
  if (j2_obj_get_raw(host, "_capy_shadow", 12u, &existing, NULL) &&
      existing.kind == J2_OBJ) {
    return j2_v_null();
  }
  if (argc && args[0].kind == J2_OBJ) {
    struct j2_val mv;
    if (j2_obj_get_raw((struct j2_obj *)args[0].u.ptr, "mode", 4u, &mv, NULL) &&
        mv.kind == J2_STR) {
      struct j2_str *ms = (struct j2_str *)mv.u.ptr;
      if (j2_mem_eq_ci(ms->data, ms->len, "closed")) is_open = 0;
    }
  }
  /* Detached DOM subtree keeps shadow nodes invisible to light-DOM queries. */
  sr_node = capy_dom_create_element(vm->doc, "shadow-root", 11u);
  if (sr_node == CAPY_DOM_NONE) return j2_v_null();
  {
    struct j2_val w = j2_dom_wrap_elem(vm, sr_node);
    sr = (w.kind == J2_OBJ) ? (struct j2_obj *)w.u.ptr : NULL;
  }
  if (!sr) return j2_v_null();
  sr->is_shadow_root = 1u;
  sr->dom_node = sr_node;
  j2_obj_set_c(vm, sr, "mode", j2_v_str(j2_str_c(vm, is_open ? "open" : "closed")));
  j2_obj_set_c(vm, sr, "host", j2_v_obj(host));
  j2_obj_set_c(vm, host, "_capy_shadow", j2_v_obj(sr));
  j2_obj_set_c(vm, host, "shadowRoot", is_open ? j2_v_obj(sr) : j2_v_null());
  if (vm->shadow_host_count < J2_SHADOW_HOSTS_MAX) {
    vm->shadow_sr_nodes[vm->shadow_host_count] = sr_node;
    vm->shadow_host_nodes[vm->shadow_host_count] = host->dom_node;
    vm->shadow_sr_objs[vm->shadow_host_count] = sr;
    vm->shadow_sr_open[vm->shadow_host_count] = (uint8_t)(is_open ? 1u : 0u);
    vm->shadow_host_count++;
  }
  if (vm->doc && vm->doc->shadow_count < CAPY_DOM_MAX_SHADOW_ROOTS) {
    struct capy_dom_shadow_link *sl = &vm->doc->shadows[vm->doc->shadow_count++];
    sl->host_node = host->dom_node;
    sl->sr_node = sr_node;
    sl->is_open = (uint8_t)(is_open ? 1u : 0u);
  }
  return j2_v_obj(sr);
}

static size_t ce_find_shadow_host(const struct j2_vm *vm, size_t node) {
  size_t cur = node, depth = 0u, i;
  while (cur != CAPY_DOM_NONE && cur < vm->doc->node_count && depth < 64u) {
    const struct capy_dom_node *nd = &vm->doc->nodes[cur];
    if (nd->type == CAPY_DOM_ELEMENT &&
        j2_mem_eq_ci(nd->name, strlen(nd->name), "shadow-root")) {
      for (i = 0u; i < vm->shadow_host_count; ++i) {
        if (vm->shadow_sr_nodes[i] == cur) return vm->shadow_host_nodes[i];
      }
      return CAPY_DOM_NONE;
    }
    cur = nd->parent;
    depth++;
  }
  return CAPY_DOM_NONE;
}

struct j2_val j2_slot_assigned(struct j2_vm *vm, struct j2_obj *slot_obj,
                               int elems_only) {
  struct j2_arr *arr;
  struct j2_val av;
  const struct capy_dom_node *slot_nd;
  size_t host_node, s_off = 0u, s_len = 0u, c;
  int has_slot_name = 0;
  if (!vm || !vm->doc || !slot_obj || slot_obj->dom_node == CAPY_DOM_NONE ||
      slot_obj->dom_node >= vm->doc->node_count)
    return j2_v_undef();
  arr = j2_arr_new(vm, 4u);
  memset(&av, 0, sizeof(av));
  av.kind = J2_ARR;
  av.u.ptr = &arr->hdr;
  slot_nd = &vm->doc->nodes[slot_obj->dom_node];
  if (slot_nd->type != CAPY_DOM_ELEMENT ||
      !j2_mem_eq_ci(slot_nd->name, strlen(slot_nd->name), "slot"))
    return av;
  host_node = ce_find_shadow_host(vm, slot_obj->dom_node);
  if (host_node == CAPY_DOM_NONE || host_node >= vm->doc->node_count)
    return av;
  has_slot_name = capy_dom_find_attr(vm->doc, slot_nd, "name", &s_off, &s_len);
  c = vm->doc->nodes[host_node].first_child;
  while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
    const struct capy_dom_node *cn = &vm->doc->nodes[c];
    size_t c_off = 0u, c_len = 0u;
    int match = 0;
    if (!elems_only || cn->type == CAPY_DOM_ELEMENT) {
      int has_c_slot = (cn->type == CAPY_DOM_ELEMENT) &&
                       capy_dom_find_attr(vm->doc, cn, "slot", &c_off, &c_len);
      if (!has_slot_name || s_len == 0u) {
        match = (!has_c_slot || c_len == 0u);
      } else if (has_c_slot && c_len == s_len) {
        match = (memcmp(vm->doc->strings + c_off,
                        vm->doc->strings + s_off, s_len) == 0);
      }
      if (match) j2_arr_push(vm, arr, j2_dom_wrap_elem(vm, c));
    }
    c = cn->next_sibling;
  }
  return av;
}

struct j2_val j2_ce_shadow_call(struct j2_vm *vm, struct j2_obj *o,
                                const char *m, size_t mlen,
                                const struct j2_val *args, size_t argc,
                                int *handled) {
  if (handled) *handled = 0;
  if (!vm || !o || !m) return j2_v_undef();

  if (o->is_custom_elements) {
    struct j2_obj *defs = ce_get_defs(o);
    if (!defs) return j2_v_undef();
    if (j2_mem_eq_ci(m, mlen, "define") && argc >= 2u) {
      struct j2_str *ts = j2_to_str(vm, args[0]);
      char tag[64];
      size_t tlen = ce_to_lower(ts->data, ts->len, tag, sizeof(tag));
      struct j2_val prev;
      if (handled) *handled = 1;
      if (!ce_tag_valid(tag, tlen)) return j2_v_undef();
      if (j2_obj_get_raw(defs, tag, tlen, &prev, NULL)) return j2_v_undef();
      j2_obj_set(vm, defs, tag, tlen, args[1]);
      if (vm->doc) ce_upgrade_existing(vm, vm->doc->root, tag, tlen, args[1]);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "get") && argc >= 1u) {
      struct j2_str *ts = j2_to_str(vm, args[0]);
      char tag[64];
      size_t tlen = ce_to_lower(ts->data, ts->len, tag, sizeof(tag));
      struct j2_val val;
      if (handled) *handled = 1;
      return j2_obj_get_raw(defs, tag, tlen, &val, NULL) ? val : j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "whendefined") && argc >= 1u) {
      struct j2_str *ts = j2_to_str(vm, args[0]);
      char tag[64];
      size_t tlen = ce_to_lower(ts->data, ts->len, tag, sizeof(tag));
      struct j2_promise *p = j2_promise_new(vm);
      struct j2_val val, pv;
      if (handled) *handled = 1;
      if (j2_obj_get_raw(defs, tag, tlen, &val, NULL))
        j2_promise_resolve(vm, p, val);
      else
        j2_promise_resolve(vm, p, j2_v_undef());
      memset(&pv, 0, sizeof(pv));
      pv.kind = J2_PROMISE;
      pv.u.ptr = &p->hdr;
      return pv;
    }
  }
  return j2_v_undef();
}
