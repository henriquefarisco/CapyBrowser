/*
 * CapyJS 2.0: Web APIs — Event/CustomEvent/EventTarget, URL/URLSearchParams,
 * Headers, XMLHttpRequest, DOMParser, Mutation/Resize/IntersectionObserver,
 * Selection/Range/execCommand, clipboard, DataView/TextEncoder/TextDecoder,
 * and generic MediaSource/SourceBuffer (blob:capy-mse/<id>).
 */
#include "capy_js2.h"

#include <string.h>

static void wa_copy(char *dst, size_t cap, const char *src, size_t len) {
  size_t i;
  if (!dst || cap == 0u) return;
  for (i = 0u; i < len && i + 1u < cap; ++i) dst[i] = src[i];
  dst[i] = '\0';
}

struct wa_style_emit_ctx {
  struct j2_vm *vm;
  struct j2_obj *cs;
};

static void wa_emit_style_cb(void *ctx, const char *prop, const char *val) {
  struct wa_style_emit_ctx *ec = (struct wa_style_emit_ctx *)ctx;
  if (!ec || !ec->vm || !ec->cs || !prop || !val) return;
  j2_obj_set_c(ec->vm, ec->cs, prop, j2_v_str(j2_str_c(ec->vm, val)));
}

static struct j2_obj *wa_make_usp(struct j2_vm *vm, const char *qs, size_t qlen) {
  struct j2_obj *u = j2_obj_new(vm, NULL);
  size_t i = 0u;
  u->is_usp = 1u;
  if (qs && qlen > 0u && qs[0] == '?') { qs++; qlen--; }
  while (qs && i < qlen) {
    size_t st = i, eq = qlen, en;
    while (i < qlen && qs[i] != '&') { if (qs[i] == '=' && eq == qlen) eq = i; i++; }
    en = i;
    if (eq < en)
      j2_obj_set(vm, u, qs + st, eq - st, j2_v_str(j2_str_new(vm, qs + eq + 1u, en - eq - 1u)));
    else if (en > st)
      j2_obj_set(vm, u, qs + st, en - st, j2_v_str(j2_str_c(vm, "")));
    if (i < qlen && qs[i] == '&') i++;
  }
  return u;
}

static struct j2_str *wa_usp_to_str(struct j2_vm *vm, const struct j2_obj *u) {
  struct j2_str *out = j2_str_c(vm, "");
  size_t i; int first = 1;
  for (i = 0u; i < u->cap; ++i) {
    if (!u->props[i].used || !u->props[i].key) continue;
    if (!first) out = j2_str_cat(vm, out, j2_str_c(vm, "&"));
    first = 0;
    out = j2_str_cat(vm, out, u->props[i].key);
    out = j2_str_cat(vm, out, j2_str_c(vm, "="));
    out = j2_str_cat(vm, out, j2_to_str(vm, u->props[i].val));
  }
  return out;
}

void j2_webapi_init_globals(struct j2_vm *vm) {
  struct j2_obj *clip = j2_obj_new(vm, NULL);
  clip->is_clipboard = 1u;
  j2_obj_set_c(vm, vm->navigator_obj, "clipboard", j2_v_obj(clip));
  j2_obj_set_c(vm, vm->window_obj, "Event", j2_v_nat(J2N_EVENT_CTOR, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "CustomEvent", j2_v_nat(J2N_CUSTOM_EVENT_CTOR, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "EventTarget", j2_v_nat(J2N_EVENT_TARGET_CTOR, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "URL", j2_v_nat(J2N_URL_CTOR, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "URLSearchParams", j2_v_nat(J2N_USP_CTOR, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "Headers", j2_v_nat(J2N_HEADERS_CTOR, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "DOMParser", j2_v_nat(J2N_DOM_PARSER_CTOR, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "MutationObserver", j2_v_nat(J2N_MUT_OBS_CTOR, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "ResizeObserver", j2_v_nat(J2N_RESIZE_OBS_CTOR, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "IntersectionObserver", j2_v_nat(J2N_INTER_OBS_CTOR, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "MediaSource", j2_v_nat(J2N_MEDIA_SOURCE_CTOR, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "getComputedStyle", j2_v_nat(J2N_GET_COMPUTED_STYLE, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "getSelection", j2_v_nat(J2N_GET_SELECTION, 0u, 0u));
  j2_env_def(vm, vm->global_env, "Event", 5u, j2_v_nat(J2N_EVENT_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "CustomEvent", 11u, j2_v_nat(J2N_CUSTOM_EVENT_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "EventTarget", 11u, j2_v_nat(J2N_EVENT_TARGET_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "URL", 3u, j2_v_nat(J2N_URL_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "URLSearchParams", 15u, j2_v_nat(J2N_USP_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "Headers", 7u, j2_v_nat(J2N_HEADERS_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "DOMParser", 9u, j2_v_nat(J2N_DOM_PARSER_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "MutationObserver", 16u, j2_v_nat(J2N_MUT_OBS_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "ResizeObserver", 14u, j2_v_nat(J2N_RESIZE_OBS_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "IntersectionObserver", 20u, j2_v_nat(J2N_INTER_OBS_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "MediaSource", 11u, j2_v_nat(J2N_MEDIA_SOURCE_CTOR, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "getComputedStyle", 16u, j2_v_nat(J2N_GET_COMPUTED_STYLE, 0u, 0u), 0);
  j2_env_def(vm, vm->global_env, "getSelection", 12u, j2_v_nat(J2N_GET_SELECTION, 0u, 0u), 0);
}

struct j2_val j2_webapi_get_prop(struct j2_vm *vm, struct j2_obj *o,
                                 const char *k, size_t klen) {
  if (o->is_arraybuf && j2_mem_eq_ci(k, klen, "bytelength"))
    return j2_v_num(o->backing ? (double)o->backing->len : 0.0);
  if (o->is_mediasource) {
    if (j2_mem_eq_ci(k, klen, "readystate"))
      return j2_v_str(j2_str_c(vm, vm->mse_slots[o->mse_id].ended ? "ended" : "open"));
  }
  return j2_v_undef();
}

int j2_webapi_set_prop(struct j2_vm *vm, struct j2_obj *o, const char *k,
                       size_t klen, struct j2_val val) {
  if (o->is_xhr || o->is_headers || o->is_sourcebuffer || o->is_mediasource) {
    j2_obj_set(vm, o, k, klen, val);
    return 1;
  }
  return 0;
}

static void wa_mse_append(struct j2_vm *vm, uint8_t id, const uint8_t *src, size_t slen) {
  struct j2_mse_slot *ms;
  if (id >= J2_MSE_MAX_SLOTS || !src || slen == 0u) return;
  ms = &vm->mse_slots[id];
  if (!ms->active || ms->len + slen > J2_MSE_SLOT_CAP) return;
  if (ms->len + slen > ms->cap) {
    size_t ncap = ms->cap ? ms->cap * 2u : 65536u;
    uint8_t *nb;
    while (ncap < ms->len + slen && ncap < J2_MSE_SLOT_CAP) ncap *= 2u;
    if (ncap > J2_MSE_SLOT_CAP) ncap = J2_MSE_SLOT_CAP;
    nb = (uint8_t *)j2_raw_alloc(vm, ncap);
    if (!nb) return;
    if (ms->bytes && ms->len > 0u) memcpy(nb, ms->bytes, ms->len);
    if (ms->bytes) j2_raw_free(vm, ms->bytes, ms->cap);
    ms->bytes = nb;
    ms->cap = ncap;
  }
  memcpy(ms->bytes + ms->len, src, slen);
  ms->len += slen;
  vm->media_dirty = 1;
}

struct j2_val j2_webapi_call_method(struct j2_vm *vm, struct j2_obj *o,
                                    const char *m, size_t mlen,
                                    const struct j2_val *args, size_t argc) {
  if (o->is_usp) {
    if (j2_mem_eq_ci(m, mlen, "get") && argc) {
      struct j2_str *k = j2_to_str(vm, args[0]);
      struct j2_val v;
      return j2_obj_get_raw(o, k->data, k->len, &v, NULL) ? v : j2_v_null();
    }
    if ((j2_mem_eq_ci(m, mlen, "set") || j2_mem_eq_ci(m, mlen, "append")) && argc >= 2u) {
      struct j2_str *k = j2_to_str(vm, args[0]), *v = j2_to_str(vm, args[1]);
      j2_obj_set(vm, o, k->data, k->len, j2_v_str(v)); return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "has") && argc) {
      struct j2_str *k = j2_to_str(vm, args[0]);
      return j2_v_bool(j2_obj_get_raw(o, k->data, k->len, NULL, NULL));
    }
    if (j2_mem_eq_ci(m, mlen, "delete") && argc) {
      struct j2_str *k = j2_to_str(vm, args[0]);
      j2_obj_del(o, k->data, k->len); return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "tostring")) return j2_v_str(wa_usp_to_str(vm, o));
  }
  if (o->is_headers) {
    if (j2_mem_eq_ci(m, mlen, "get") && argc) {
      struct j2_str *k = j2_to_str(vm, args[0]);
      size_t i;
      for (i = 0u; i < o->cap; ++i)
        if (o->props[i].used && o->props[i].key &&
            j2_mem_eq_ci(o->props[i].key->data, o->props[i].key->len, k->data))
          return o->props[i].val;
      return j2_v_null();
    }
    if ((j2_mem_eq_ci(m, mlen, "set") || j2_mem_eq_ci(m, mlen, "append")) && argc >= 2u) {
      struct j2_str *k = j2_to_str(vm, args[0]), *v = j2_to_str(vm, args[1]);
      j2_obj_set(vm, o, k->data, k->len, j2_v_str(v)); return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "has") && argc) {
      struct j2_str *k = j2_to_str(vm, args[0]);
      size_t i;
      for (i = 0u; i < o->cap; ++i)
        if (o->props[i].used && o->props[i].key &&
            j2_mem_eq_ci(o->props[i].key->data, o->props[i].key->len, k->data))
          return j2_v_bool(1);
      return j2_v_bool(0);
    }
  }
  if (o->is_xhr) {
    if (j2_mem_eq_ci(m, mlen, "open") && argc >= 2u) {
      j2_obj_set_c(vm, o, "_method", j2_v_str(j2_to_str(vm, args[0])));
      j2_obj_set_c(vm, o, "_url", j2_v_str(j2_to_str(vm, args[1])));
      j2_obj_set_c(vm, o, "readyState", j2_v_num(1.0));
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "setrequestheader") && argc >= 2u) {
      struct j2_str *k = j2_to_str(vm, args[0]), *v = j2_to_str(vm, args[1]);
      if (j2_mem_eq_ci(k->data, k->len, "content-type"))
        j2_obj_set_c(vm, o, "_ct", j2_v_str(v));
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "send")) {
      struct j2_val mv, uv, ctv;
      char *body = NULL; size_t blen = 0u; int status = 0;
      const char *rbody = NULL; size_t rblen = 0u;
      if (argc && args[0].kind == J2_STR) {
        rbody = ((struct j2_str *)args[0].u.ptr)->data;
        rblen = ((struct j2_str *)args[0].u.ptr)->len;
      }
      (void)j2_obj_get_raw(o, "_method", 7u, &mv, NULL);
      (void)j2_obj_get_raw(o, "_url", 4u, &uv, NULL);
      (void)j2_obj_get_raw(o, "_ct", 3u, &ctv, NULL);
      if (vm->hooks.fetch && uv.kind == J2_STR &&
          vm->hooks.fetch(vm->hooks.user_ctx,
                          mv.kind == J2_STR ? ((struct j2_str *)mv.u.ptr)->data : "GET",
                          ((struct j2_str *)uv.u.ptr)->data,
                          ctv.kind == J2_STR ? ((struct j2_str *)ctv.u.ptr)->data : NULL,
                          rbody, rblen, &body, &blen, &status) == 0 && status > 0) {
        struct j2_str *bs = j2_str_new(vm, body ? body : "", blen);
        j2_obj_set_c(vm, o, "status", j2_v_num((double)status));
        j2_obj_set_c(vm, o, "responseText", j2_v_str(bs));
        j2_obj_set_c(vm, o, "response", j2_v_str(bs));
        j2_obj_set_c(vm, o, "readyState", j2_v_num(4.0));
        { struct j2_val cb; if (j2_obj_get_raw(o, "onload", 6u, &cb, NULL)) (void)j2_call(vm, cb, j2_v_obj(o), NULL, 0u); }
        { struct j2_val cb; if (j2_obj_get_raw(o, "onreadystatechange", 18u, &cb, NULL)) (void)j2_call(vm, cb, j2_v_obj(o), NULL, 0u); }
      } else {
        j2_obj_set_c(vm, o, "readyState", j2_v_num(4.0));
        { struct j2_val cb; if (j2_obj_get_raw(o, "onerror", 7u, &cb, NULL)) (void)j2_call(vm, cb, j2_v_obj(o), NULL, 0u); }
      }
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "getresponseheader")) return j2_v_null();
  }
  if (o->is_clipboard) {
    if (j2_mem_eq_ci(m, mlen, "writetext") && argc) {
      struct j2_str *s = j2_to_str(vm, args[0]);
      struct j2_promise *p = j2_promise_new(vm); struct j2_val pv;
      wa_copy(vm->clipboard, sizeof(vm->clipboard), s->data, s->len);
      j2_promise_resolve(vm, p, j2_v_undef());
      memset(&pv, 0, sizeof(pv)); pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr; return pv;
    }
    if (j2_mem_eq_ci(m, mlen, "readtext")) {
      struct j2_promise *p = j2_promise_new(vm); struct j2_val pv;
      j2_promise_resolve(vm, p, j2_v_str(j2_str_c(vm, vm->clipboard)));
      memset(&pv, 0, sizeof(pv)); pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr; return pv;
    }
  }
  if (o->is_selection) {
    if (j2_mem_eq_ci(m, mlen, "tostring")) return j2_v_str(j2_str_c(vm, vm->selection_text));
    if (j2_mem_eq_ci(m, mlen, "removeallranges")) { vm->selection_text[0] = '\0'; return j2_v_undef(); }
    if (j2_mem_eq_ci(m, mlen, "addrange") && argc && args[0].kind == J2_OBJ) {
      struct j2_val tv;
      if (j2_obj_get_raw((struct j2_obj *)args[0].u.ptr, "_text", 5u, &tv, NULL) && tv.kind == J2_STR) {
        struct j2_str *s = (struct j2_str *)tv.u.ptr;
        wa_copy(vm->selection_text, sizeof(vm->selection_text), s->data, s->len);
      }
      return j2_v_undef();
    }
  }
  if (o->is_range) {
    if (j2_mem_eq_ci(m, mlen, "selectnodecontents") && argc && args[0].kind == J2_OBJ) {
      struct j2_obj *el = (struct j2_obj *)args[0].u.ptr;
      char buf[1024]; size_t n = 0u;
      if (vm->doc && el->dom_node != CAPY_DOM_NONE)
        n = capy_dom_get_text(vm->doc, el->dom_node, buf, sizeof(buf));
      j2_obj_set_c(vm, o, "_text", j2_v_str(j2_str_new(vm, buf, n)));
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "tostring")) {
      struct j2_val tv;
      return j2_obj_get_raw(o, "_text", 5u, &tv, NULL) ? tv : j2_v_str(j2_str_c(vm, ""));
    }
  }
  if (o->is_observer) {
    if (j2_mem_eq_ci(m, mlen, "observe") && argc && args[0].kind == J2_OBJ) {
      size_t i;
      for (i = 0u; i < 16u; ++i) {
        if (!vm->observers[i].active) {
          struct j2_val cb;
          vm->observers[i].active = 1;
          vm->observers[i].kind = (int)o->mse_id;
          vm->observers[i].target_node = ((struct j2_obj *)args[0].u.ptr)->dom_node;
          if (j2_obj_get_raw(o, "_cb", 3u, &cb, NULL)) vm->observers[i].cb = cb;
          break;
        }
      }
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "disconnect")) {
      size_t i;
      for (i = 0u; i < 16u; ++i)
        if (vm->observers[i].kind == (int)o->mse_id) vm->observers[i].active = 0;
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "takerecords")) return j2_v_arr(j2_arr_new(vm, 0u));
  }
  if (o->is_textenc && j2_mem_eq_ci(m, mlen, "encode")) {
    struct j2_str *s = argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "");
    struct j2_typed *t = j2_typed_new(vm, 1, s->len);
    struct j2_val v;
    if (t && t->bytes && s->len > 0u) memcpy(t->bytes, s->data, s->len);
    memset(&v, 0, sizeof(v)); v.kind = J2_TYPED; v.u.ptr = &t->hdr; return v;
  }
  if (o->is_textdec && j2_mem_eq_ci(m, mlen, "decode")) {
    if (argc && args[0].kind == J2_TYPED) {
      struct j2_typed *t = (struct j2_typed *)args[0].u.ptr;
      return j2_v_str(j2_str_new(vm, (const char *)t->bytes, t->len));
    }
    return j2_v_str(j2_str_c(vm, ""));
  }
  if (o->is_dataview && o->backing && o->backing->bytes) {
    size_t off = argc ? (size_t)j2_to_num(args[0]) : 0u;
    if (j2_mem_eq_ci(m, mlen, "getuint8") && off < o->backing->len)
      return j2_v_num((double)o->backing->bytes[off]);
    if (j2_mem_eq_ci(m, mlen, "setuint8") && argc >= 2u && off < o->backing->len) {
      o->backing->bytes[off] = (uint8_t)j2_to_num(args[1]); return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "getint32") && off + 4u <= o->backing->len) {
      int32_t v; memcpy(&v, o->backing->bytes + off, 4u); return j2_v_num((double)v);
    }
    if (j2_mem_eq_ci(m, mlen, "setint32") && argc >= 2u && off + 4u <= o->backing->len) {
      int32_t v = (int32_t)j2_to_num(args[1]); memcpy(o->backing->bytes + off, &v, 4u);
      return j2_v_undef();
    }
  }
  if (o->is_domparser && j2_mem_eq_ci(m, mlen, "parsefromstring") && argc) {
    struct j2_str *html = j2_to_str(vm, args[0]);
    struct j2_obj *pdoc = j2_obj_new(vm, NULL);
    struct capy_dom_doc *frag = (struct capy_dom_doc *)j2_raw_alloc(vm, sizeof(*frag));
    struct j2_arr *elems = j2_arr_new(vm, 0u);
    j2_obj_set_c(vm, pdoc, "_html", j2_v_str(html));
    if (frag && capy_html_parse_fragment(html->data, html->len, frag, 1) == CAPY_DOM_OK) {
      char tbuf[256];
      size_t tlen = capy_dom_get_title(frag, tbuf, sizeof(tbuf));
      j2_obj_set_c(vm, pdoc, "title", j2_v_str(j2_str_new(vm, tbuf, tlen)));
      /* Build detached queryable snapshot; scripts inside parsed docs stay inert. */
      for (size_t ni = 1u; ni < frag->node_count && elems->len < 512u; ++ni) {
        const struct capy_dom_node *nd = &frag->nodes[ni];
        struct j2_obj *eo;
        size_t idoff = 0u, idlen = 0u;
        char txt[512];
        size_t txlen;
        if (nd->type != CAPY_DOM_ELEMENT) continue;
        eo = j2_obj_new(vm, NULL);
        j2_obj_set_c(vm, eo, "tagName", j2_v_str(j2_str_c(vm, nd->name)));
        if (capy_dom_find_attr(frag, nd, "id", &idoff, &idlen)) {
          j2_obj_set_c(vm, eo, "id", j2_v_str(j2_str_new(vm, frag->strings + idoff, idlen)));
        }
        txlen = capy_dom_get_text(frag, ni, txt, sizeof(txt));
        j2_obj_set_c(vm, eo, "textContent", j2_v_str(j2_str_new(vm, txt, txlen)));
        if (strcmp(nd->name, "body") == 0) j2_obj_set_c(vm, pdoc, "body", j2_v_obj(eo));
        j2_arr_push(vm, elems, j2_v_obj(eo));
      }
      j2_obj_set_c(vm, pdoc, "_nodes", j2_v_arr(elems));
      j2_obj_set_c(vm, pdoc, "nodeCount", j2_v_num((double)frag->node_count));
      j2_obj_set_c(vm, pdoc, "truncated", j2_v_bool(frag->truncated));
      j2_obj_set_c(vm, pdoc, "querySelector", j2_v_nat(J2N_DOM_PARSER_QS, 0u, (size_t)pdoc));
      j2_obj_set_c(vm, pdoc, "getElementById", j2_v_nat(J2N_DOM_PARSER_GEBI, 0u, (size_t)pdoc));
    }
    if (frag) j2_raw_free(vm, frag, sizeof(*frag));
    return j2_v_obj(pdoc);
  }
  if (o->is_mediasource) {
    if (j2_mem_eq_ci(m, mlen, "addsourcebuffer") && argc) {
      struct j2_str *mime = j2_to_str(vm, args[0]);
      struct j2_obj *sb = j2_obj_new(vm, NULL);
      sb->is_sourcebuffer = 1u;
      sb->mse_id = o->mse_id;
      wa_copy(vm->mse_slots[o->mse_id].mime, sizeof(vm->mse_slots[o->mse_id].mime), mime->data, mime->len);
      return j2_v_obj(sb);
    }
    if (j2_mem_eq_ci(m, mlen, "endofstream")) {
      vm->mse_slots[o->mse_id].ended = 1;
      vm->media_dirty = 1;
      return j2_v_undef();
    }
  }
  if (o->is_sourcebuffer && j2_mem_eq_ci(m, mlen, "appendbuffer") && argc) {
    if (args[0].kind == J2_TYPED) {
      struct j2_typed *t = (struct j2_typed *)args[0].u.ptr;
      wa_mse_append(vm, o->mse_id, t->bytes, t->len * (t->elem_kind == 5 ? 4u : (size_t)t->elem_kind));
    } else if (args[0].kind == J2_OBJ && ((struct j2_obj *)args[0].u.ptr)->backing) {
      struct j2_typed *b = ((struct j2_obj *)args[0].u.ptr)->backing;
      wa_mse_append(vm, o->mse_id, b->bytes, b->len);
    }
    return j2_v_undef();
  }
  return j2_v_undef();
}

struct j2_val j2_webapi_call_nat(struct j2_vm *vm, uint16_t id, uint16_t aux,
                                 size_t node, const struct j2_val *args,
                                 size_t argc) {
  (void)aux; (void)node;
  switch (id) {
  case J2N_EVENT_CTOR:
  case J2N_CUSTOM_EVENT_CTOR: {
    struct j2_obj *ev = j2_obj_new(vm, NULL);
    ev->is_event = 1u;
    j2_obj_set_c(vm, ev, "type", argc ? j2_v_str(j2_to_str(vm, args[0])) : j2_v_str(j2_str_c(vm, "")));
    if (argc >= 2u && args[1].kind == J2_OBJ) {
      struct j2_obj *opts = (struct j2_obj *)args[1].u.ptr;
      struct j2_val d;
      if (j2_obj_get_raw(opts, "detail", 6u, &d, NULL)) j2_obj_set_c(vm, ev, "detail", d);
      if (j2_obj_get_raw(opts, "bubbles", 7u, &d, NULL)) ev->ev_bubbles = (uint8_t)j2_to_bool(d);
    }
    j2_obj_set_c(vm, ev, "preventDefault", j2_v_nat(J2N_EV_PREVENT, 0u, (size_t)ev));
    j2_obj_set_c(vm, ev, "stopPropagation", j2_v_nat(J2N_EV_STOP, 0u, (size_t)ev));
    return j2_v_obj(ev);
  }
  case J2N_EVENT_TARGET_CTOR: return j2_v_obj(j2_obj_new(vm, NULL));
  case J2N_XHR_CTOR: {
    struct j2_obj *x = j2_obj_new(vm, NULL);
    x->is_xhr = 1u;
    j2_obj_set_c(vm, x, "readyState", j2_v_num(0.0));
    j2_obj_set_c(vm, x, "status", j2_v_num(0.0));
    return j2_v_obj(x);
  }
  case J2N_HEADERS_CTOR: {
    struct j2_obj *h = j2_obj_new(vm, NULL);
    h->is_headers = 1u;
    if (argc && args[0].kind == J2_OBJ) {
      struct j2_obj *s = (struct j2_obj *)args[0].u.ptr;
      size_t i;
      for (i = 0u; i < s->cap; ++i)
        if (s->props[i].used && s->props[i].key)
          j2_obj_set(vm, h, s->props[i].key->data, s->props[i].key->len, s->props[i].val);
    }
    return j2_v_obj(h);
  }
  case J2N_USP_CTOR: {
    struct j2_str *s = argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "");
    return j2_v_obj(wa_make_usp(vm, s->data, s->len));
  }
  case J2N_URL_CTOR: {
    struct j2_obj *u = j2_obj_new(vm, NULL);
    struct j2_str *raw = argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "");
    const char *q = j2_find_sub(raw->data, raw->len, "?", 1u);
    const char *h = j2_find_sub(raw->data, raw->len, "#", 1u);
    u->is_url = 1u;
    j2_obj_set_c(vm, u, "href", j2_v_str(raw));
    if (q) {
      size_t qlen = (h && h > q) ? (size_t)(h - q) : (raw->len - (size_t)(q - raw->data));
      j2_obj_set_c(vm, u, "search", j2_v_str(j2_str_new(vm, q, qlen)));
      j2_obj_set_c(vm, u, "searchParams", j2_v_obj(wa_make_usp(vm, q, qlen)));
    } else {
      j2_obj_set_c(vm, u, "search", j2_v_str(j2_str_c(vm, "")));
      j2_obj_set_c(vm, u, "searchParams", j2_v_obj(wa_make_usp(vm, "", 0u)));
    }
    j2_obj_set_c(vm, u, "hash", j2_v_str(h ? j2_str_new(vm, h, raw->len - (size_t)(h - raw->data)) : j2_str_c(vm, "")));
    return j2_v_obj(u);
  }
  case J2N_DOM_PARSER_CTOR: {
    struct j2_obj *dp = j2_obj_new(vm, NULL);
    dp->is_domparser = 1u;
    return j2_v_obj(dp);
  }
  case J2N_DOM_PARSER_QS:
  case J2N_DOM_PARSER_GEBI: {
    struct j2_obj *pdoc = (struct j2_obj *)(uintptr_t)node;
    struct j2_val av;
    struct j2_str *q;
    struct j2_arr *arr;
    size_t i;
    if (!pdoc || !argc) return j2_v_null();
    q = j2_to_str(vm, args[0]);
    if (!j2_obj_get_raw(pdoc, "_nodes", 6u, &av, NULL) || av.kind != J2_ARR) {
      return j2_v_null();
    }
    arr = (struct j2_arr *)av.u.ptr;
    for (i = 0u; i < arr->len; ++i) {
      struct j2_val ev = arr->items[i];
      struct j2_obj *eo;
      struct j2_val fv;
      if (ev.kind != J2_OBJ) continue;
      eo = (struct j2_obj *)ev.u.ptr;
      if (id == J2N_DOM_PARSER_GEBI || (q->len > 1u && q->data[0] == '#')) {
        const char *want = (id == J2N_DOM_PARSER_GEBI) ? q->data : q->data + 1u;
        size_t wlen = (id == J2N_DOM_PARSER_GEBI) ? q->len : q->len - 1u;
        if (j2_obj_get_raw(eo, "id", 2u, &fv, NULL) && fv.kind == J2_STR &&
            ((struct j2_str *)fv.u.ptr)->len == wlen &&
            memcmp(((struct j2_str *)fv.u.ptr)->data, want, wlen) == 0) {
          return ev;
        }
      } else if (j2_obj_get_raw(eo, "tagName", 7u, &fv, NULL) && fv.kind == J2_STR &&
                 j2_mem_eq_ci(((struct j2_str *)fv.u.ptr)->data,
                              ((struct j2_str *)fv.u.ptr)->len, q->data)) {
        return ev;
      }
    }
    return j2_v_null();
  }
  case J2N_MUT_OBS_CTOR:
  case J2N_RESIZE_OBS_CTOR:
  case J2N_INTER_OBS_CTOR: {
    struct j2_obj *ob = j2_obj_new(vm, NULL);
    ob->is_observer = 1u;
    ob->mse_id = (uint8_t)(id == J2N_MUT_OBS_CTOR ? 1u : (id == J2N_RESIZE_OBS_CTOR ? 2u : 3u));
    if (argc) j2_obj_set_c(vm, ob, "_cb", args[0]);
    return j2_v_obj(ob);
  }
  case J2N_MEDIA_SOURCE_CTOR: {
    size_t i;
    struct j2_obj *ms = j2_obj_new(vm, NULL);
    ms->is_mediasource = 1u;
    for (i = 0u; i < J2_MSE_MAX_SLOTS; ++i) {
      if (!vm->mse_slots[i].active) {
        vm->mse_slots[i].active = 1;
        vm->mse_slots[i].ended = 0;
        vm->mse_slots[i].len = 0u;
        ms->mse_id = (uint8_t)i;
        break;
      }
    }
    return j2_v_obj(ms);
  }
  case J2N_MS_IS_SUPPORTED: {
    struct j2_str *mt = argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "");
    int ok = (j2_find_sub(mt->data, mt->len, "mp4", 3u) != NULL ||
              j2_find_sub(mt->data, mt->len, "webm", 4u) != NULL ||
              j2_find_sub(mt->data, mt->len, "avc", 3u) != NULL ||
              j2_find_sub(mt->data, mt->len, "mp4a", 4u) != NULL);
    return j2_v_bool(ok);
  }
  case J2N_URL_CREATE_OBJ:
    if (argc && args[0].kind == J2_OBJ && ((struct j2_obj *)args[0].u.ptr)->is_mediasource) {
      char ubuf[32];
      uint8_t idv = ((struct j2_obj *)args[0].u.ptr)->mse_id;
      size_t p = 14u;
      memcpy(ubuf, "blob:capy-mse/", 14u);
      ubuf[p++] = (char)('0' + (idv % 10u));
      ubuf[p] = '\0';
      return j2_v_str(j2_str_new(vm, ubuf, p));
    }
    return j2_v_str(j2_str_c(vm, "blob:capy-null/0"));
  case J2N_URL_REVOKE_OBJ: return j2_v_undef();
  case J2N_GET_COMPUTED_STYLE: {
    struct j2_obj *cs = j2_obj_new(vm, NULL);
    const char *disp = "block", *vis = "visible", *opac = "1", *col = "rgb(15, 23, 42)";
    int used_hook = 0;
    j2_obj_set_c(vm, cs, "display", j2_v_str(j2_str_c(vm, disp)));
    j2_obj_set_c(vm, cs, "visibility", j2_v_str(j2_str_c(vm, vis)));
    j2_obj_set_c(vm, cs, "opacity", j2_v_str(j2_str_c(vm, opac)));
    j2_obj_set_c(vm, cs, "color", j2_v_str(j2_str_c(vm, col)));
    if (argc && args[0].kind == J2_OBJ && vm->doc) {
      struct j2_obj *el = (struct j2_obj *)args[0].u.ptr;
      size_t soff = 0u, slen = 0u;
      if (vm->hooks.get_computed_style && el->dom_node != CAPY_DOM_NONE &&
          el->dom_node < vm->doc->node_count) {
        struct wa_style_emit_ctx ectx;
        ectx.vm = vm;
        ectx.cs = cs;
        used_hook = vm->hooks.get_computed_style(
            vm->hooks.user_ctx, el->dom_node, wa_emit_style_cb, &ectx);
      }
      if (!used_hook && el->dom_node != CAPY_DOM_NONE &&
          el->dom_node < vm->doc->node_count &&
          capy_dom_find_attr(vm->doc, &vm->doc->nodes[el->dom_node], "style", &soff, &slen)) {
        const char *st = vm->doc->strings + soff;
        size_t p = 0u;
        while (p < slen) {
          size_t ns, ne, vs, ve;
          while (p < slen && (st[p] == ' ' || st[p] == ';')) p++;
          ns = p;
          while (p < slen && st[p] != ':' && st[p] != ';') p++;
          ne = p;
          if (p >= slen || st[p] != ':') { while (p < slen && st[p] != ';') p++; continue; }
          vs = ++p;
          while (p < slen && st[p] != ';') p++;
          ve = p;
          while (ns < ne && st[ns] == ' ') ns++;
          while (ne > ns && st[ne - 1u] == ' ') ne--;
          while (vs < ve && st[vs] == ' ') vs++;
          while (ve > vs && st[ve - 1u] == ' ') ve--;
          if (ne > ns && ve > vs) {
            char pk[48];
            size_t kn = (ne - ns) < 47u ? (ne - ns) : 47u;
            memcpy(pk, st + ns, kn);
            pk[kn] = '\0';
            j2_obj_set_c(vm, cs, pk, j2_v_str(j2_str_new(vm, st + vs, ve - vs)));
          }
        }
      }
    }
    return j2_v_obj(cs);
  }
  case J2N_GET_SELECTION: {
    struct j2_obj *sel = j2_obj_new(vm, NULL);
    sel->is_selection = 1u;
    j2_obj_set_c(vm, sel, "rangeCount", j2_v_num(vm->selection_text[0] ? 1.0 : 0.0));
    return j2_v_obj(sel);
  }
  case J2N_CREATE_RANGE: {
    struct j2_obj *rng = j2_obj_new(vm, NULL);
    j2_obj_set_c(vm, rng, "collapsed", j2_v_bool(1));
    j2_obj_set_c(vm, rng, "startOffset", j2_v_num(0.0));
    j2_obj_set_c(vm, rng, "endOffset", j2_v_num(0.0));
    return j2_v_obj(rng);
  }
  default: return j2_v_undef();
  }
}
