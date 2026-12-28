/*
 * CapyJS 2.0: Web APIs — Event/CustomEvent/EventTarget, URL/URLSearchParams,
 * Headers, XMLHttpRequest, DOMParser, Mutation/Resize/IntersectionObserver,
 * Selection/Range/execCommand, clipboard, DataView/TextEncoder/TextDecoder,
 * and generic MediaSource/SourceBuffer (blob:capy-mse/<id>).
 */
#include "capy_js2.h"
#include "css_style.h"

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

static int wa_hex(char c) {
  return (c >= '0' && c <= '9') ? (c - '0') : (c >= 'a' && c <= 'f') ? (c - 'a' + 10) : (c >= 'A' && c <= 'F') ? (c - 'A' + 10) : -1;
}
static size_t wa_pct_dec(const char *s, size_t n, char *o, size_t cap) {
  size_t i = 0u, p = 0u;
  while (i < n && p + 1u < cap) {
    if (s[i] == '+') { o[p++] = ' '; i++; }
    else if (s[i] == '%' && i + 2u < n && wa_hex(s[i + 1u]) >= 0 && wa_hex(s[i + 2u]) >= 0) { o[p++] = (char)((wa_hex(s[i + 1u]) << 4) | wa_hex(s[i + 2u])); i += 3u; }
    else o[p++] = s[i++];
  }
  if (cap) o[p] = '\0';
  return p;
}
static struct j2_obj *wa_make_usp(struct j2_vm *vm, const char *qs, size_t qlen) {
  struct j2_obj *u = j2_obj_new(vm, NULL);
  char kb[128], vb[512]; size_t i = 0u, kl, vl;
  u->is_usp = 1u;
  if (qs && qlen > 0u && qs[0] == '?') { qs++; qlen--; }
  while (qs && i < qlen) {
    size_t st = i, eq = qlen, en;
    while (i < qlen && qs[i] != '&') { if (qs[i] == '=' && eq == qlen) eq = i; i++; }
    en = i;
    if (eq < en) { kl = wa_pct_dec(qs + st, eq - st, kb, sizeof(kb)); vl = wa_pct_dec(qs + eq + 1u, en - eq - 1u, vb, sizeof(vb)); j2_obj_set(vm, u, kb, kl, j2_v_str(j2_str_new(vm, vb, vl))); }
    else if (en > st) { kl = wa_pct_dec(qs + st, en - st, kb, sizeof(kb)); j2_obj_set(vm, u, kb, kl, j2_v_str(j2_str_c(vm, ""))); }
    if (i < qlen && qs[i] == '&') i++;
  }
  return u;
}
static struct j2_str *wa_usp_to_str(struct j2_vm *vm, const struct j2_obj *u) {
  struct j2_str *out = j2_str_c(vm, ""); size_t i; int first = 1;
  for (i = 0u; i < u->cap; ++i) {
    if (!u->props[i].used || !u->props[i].key) continue;
    if (!first) out = j2_str_cat(vm, out, j2_str_c(vm, "&"));
    first = 0; out = j2_str_cat(vm, out, u->props[i].key);
    out = j2_str_cat(vm, out, j2_str_c(vm, "=")); out = j2_str_cat(vm, out, j2_to_str(vm, u->props[i].val));
  }
  return out;
}

void j2_webapi_init_globals(struct j2_vm *vm) {
  static const struct { const char *name; uint8_t len; uint16_t id; } k_gl[] = {
    { "Event", 5u, J2N_EVENT_CTOR }, { "CustomEvent", 11u, J2N_CUSTOM_EVENT_CTOR },
    { "EventTarget", 11u, J2N_EVENT_TARGET_CTOR }, { "URL", 3u, J2N_URL_CTOR },
    { "URLSearchParams", 15u, J2N_USP_CTOR }, { "Headers", 7u, J2N_HEADERS_CTOR },
    { "DOMParser", 9u, J2N_DOM_PARSER_CTOR }, { "MutationObserver", 16u, J2N_MUT_OBS_CTOR },
    { "ResizeObserver", 14u, J2N_RESIZE_OBS_CTOR }, { "IntersectionObserver", 20u, J2N_INTER_OBS_CTOR },
    { "MediaSource", 11u, J2N_MEDIA_SOURCE_CTOR }, { "getComputedStyle", 16u, J2N_GET_COMPUTED_STYLE },
    { "getSelection", 12u, J2N_GET_SELECTION }, { "Worker", 6u, J2N_WORKER_CTOR },
    { "AbortController", 15u, J2N_ABORT_CTRL_CTOR }, { "DOMException", 12u, J2N_DOM_EXC_CTOR }
  };
  struct j2_obj *clip = j2_obj_new(vm, NULL);
  struct j2_obj *perf = j2_obj_new(vm, NULL);
  size_t i;
  clip->is_clipboard = 1u;
  j2_obj_set_c(vm, vm->navigator_obj, "clipboard", j2_v_obj(clip));
  for (i = 0u; i < sizeof(k_gl) / sizeof(k_gl[0]); ++i) {
    struct j2_val v = j2_v_nat(k_gl[i].id, 0u, 0u);
    j2_obj_set(vm, vm->window_obj, k_gl[i].name, k_gl[i].len, v);
    j2_env_def(vm, vm->global_env, k_gl[i].name, k_gl[i].len, v, 0);
  }
  perf->is_perf = 1u;
  j2_obj_set_c(vm, perf, "now", j2_v_nat(J2N_PERF_NOW, 0u, 0u));
  j2_obj_set_c(vm, vm->window_obj, "performance", j2_v_obj(perf));
  j2_env_def(vm, vm->global_env, "performance", 11u, j2_v_obj(perf), 0);
  {
    struct j2_obj *cr = j2_obj_new(vm, NULL), *su = j2_obj_new(vm, NULL);
    su->is_crypto_subtle = 1u;
    j2_obj_set_c(vm, cr, "subtle", j2_v_obj(su));
    j2_obj_set_c(vm, vm->window_obj, "crypto", j2_v_obj(cr));
    j2_env_def(vm, vm->global_env, "crypto", 6u, j2_v_obj(cr), 0);
  }
}

struct j2_val j2_make_dom_exception(struct j2_vm *vm, const char *msg,
                                    const char *name) {
  struct j2_obj *e = j2_obj_new(vm, NULL);
  e->is_error = 1u;
  j2_obj_set_c(vm, e, "name", j2_v_str(j2_str_c(vm, name ? name : "Error")));
  j2_obj_set_c(vm, e, "message", j2_v_str(j2_str_c(vm, msg ? msg : "")));
  return j2_v_obj(e);
}

int j2_signal_is_aborted(struct j2_val sig_v) {
  return (sig_v.kind == J2_OBJ && ((struct j2_obj *)sig_v.u.ptr)->aborted) ? 1 : 0;
}

int j2_signal_aborted_cb(void *sig_ctx) {
  return (sig_ctx && ((struct j2_obj *)sig_ctx)->aborted) ? 1 : 0;
}

void j2_headers_parse_raw(struct j2_vm *vm, struct j2_obj *hdr, const char *raw) {
  const char *p = raw;
  if (!vm || !hdr || !raw) return;
  while (*p) {
    const char *le = p, *col = NULL, *ns, *ne, *vs, *ve;
    while (*le && *le != '\r' && *le != '\n') {
      if (*le == ':' && !col) col = le;
      le++;
    }
    if (col && col > p) {
      ns = p; ne = col;
      vs = col + 1; ve = le;
      while (ns < ne && (*ns == ' ' || *ns == '\t')) ns++;
      while (ne > ns && (ne[-1] == ' ' || ne[-1] == '\t')) ne--;
      while (vs < ve && (*vs == ' ' || *vs == '\t')) vs++;
      while (ve > vs && (ve[-1] == ' ' || ve[-1] == '\t')) ve--;
      if (ne > ns) {
        j2_obj_set(vm, hdr, ns, (size_t)(ne - ns),
                   j2_v_str(j2_str_new(vm, vs, (size_t)(ve - vs))));
      }
    }
    p = le;
    while (*p == '\r' || *p == '\n') p++;
  }
}

void j2_headers_serialize(struct j2_vm *vm, struct j2_obj *ho, char *out,
                          size_t cap, const char **out_ct) {
  size_t pos = 0u, i;
  if (out && cap > 0u) out[0] = '\0';
  if (out_ct) *out_ct = NULL;
  if (!vm || !ho || !out || cap < 4u) return;
  for (i = 0u; i < ho->cap; ++i) {
    struct j2_str *ks, *vs;
    if (!ho->props[i].used || !ho->props[i].key) continue;
    ks = ho->props[i].key;
    vs = j2_to_str(vm, ho->props[i].val);
    if (ks->len == 0u) continue;
    if (out_ct && j2_mem_eq_ci(ks->data, ks->len, "content-type"))
      *out_ct = vs->data;
    if (pos + ks->len + vs->len + 5u > cap) break;
    memcpy(out + pos, ks->data, ks->len); pos += ks->len;
    out[pos++] = ':'; out[pos++] = ' ';
    memcpy(out + pos, vs->data, vs->len); pos += vs->len;
    out[pos++] = '\r'; out[pos++] = '\n';
    out[pos] = '\0';
  }
}

static void wa_et_key(const char *t, size_t tlen, char *out, size_t cap) {
  size_t i, p = 3u;
  if (cap < 5u) { out[0] = '\0'; return; }
  out[0] = '_'; out[1] = 'l'; out[2] = '_';
  for (i = 0u; i < tlen && p + 1u < cap; ++i) {
    char c = t[i];
    if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    out[p++] = c;
  }
  out[p] = '\0';
}

static void wa_et_add(struct j2_vm *vm, struct j2_obj *o, const char *t,
                      size_t tlen, struct j2_val fn, int once) {
  char key[48];
  struct j2_val av;
  struct j2_arr *arr;
  struct j2_obj *ent;
  if (fn.kind != J2_FN && fn.kind != J2_NATFN) return;
  wa_et_key(t, tlen, key, sizeof(key));
  if (j2_obj_get_raw(o, key, strlen(key), &av, NULL) && av.kind == J2_ARR) {
    arr = (struct j2_arr *)av.u.ptr;
  } else {
    arr = j2_arr_new(vm, 2u);
    j2_obj_set_c(vm, o, key, j2_v_arr(arr));
  }
  ent = j2_obj_new(vm, NULL);
  j2_obj_set_c(vm, ent, "fn", fn);
  j2_obj_set_c(vm, ent, "once", j2_v_bool(once));
  j2_arr_push(vm, arr, j2_v_obj(ent));
}

static void wa_et_emit(struct j2_vm *vm, struct j2_obj *o, const char *t,
                       size_t tlen) {
  char key[48];
  struct j2_val av;
  struct j2_arr *arr, *keep;
  struct j2_obj *ev;
  size_t i;
  wa_et_key(t, tlen, key, sizeof(key));
  if (!j2_obj_get_raw(o, key, strlen(key), &av, NULL) || av.kind != J2_ARR)
    return;
  arr = (struct j2_arr *)av.u.ptr;
  keep = j2_arr_new(vm, arr->len);
  for (i = 0u; i < arr->len; ++i) {
    struct j2_val ov;
    if (arr->items[i].kind != J2_OBJ) continue;
    if (!j2_obj_get_raw((struct j2_obj *)arr->items[i].u.ptr, "once", 4u, &ov, NULL) ||
        !j2_to_bool(ov)) j2_arr_push(vm, keep, arr->items[i]);
  }
  j2_obj_set_c(vm, o, key, j2_v_arr(keep));
  ev = j2_obj_new(vm, NULL); ev->is_event = 1u;
  j2_obj_set_c(vm, ev, "type", j2_v_str(j2_str_new(vm, t, tlen)));
  j2_obj_set_c(vm, ev, "target", j2_v_obj(o));
  for (i = 0u; i < arr->len; ++i) {
    struct j2_val fn, ev_v = j2_v_obj(ev);
    if (arr->items[i].kind == J2_OBJ &&
        j2_obj_get_raw((struct j2_obj *)arr->items[i].u.ptr, "fn", 2u, &fn, NULL))
      (void)j2_call(vm, fn, j2_v_obj(o), &ev_v, 1u);
  }
}

static int wa_opts_once(const struct j2_val *args, size_t argc) {
  struct j2_val ov;
  if (argc >= 3u && args[2].kind == J2_OBJ &&
      j2_obj_get_raw((struct j2_obj *)args[2].u.ptr, "once", 4u, &ov, NULL))
    return j2_to_bool(ov);
  return 0;
}

static void wa_queue_ev(struct j2_vm *vm, struct j2_obj *o, uint16_t code) {
  j2_mtask_push(vm, j2_v_nat(J2N_MSE_EMIT_EV, code, 0u), j2_v_obj(o));
}

struct j2_val j2_webapi_get_prop(struct j2_vm *vm, struct j2_obj *o,
                                 const char *k, size_t klen) {
  if (o->is_arraybuf && j2_mem_eq_ci(k, klen, "bytelength"))
    return j2_v_num(o->backing ? (double)o->backing->len : 0.0);
  if (o->is_abort_sig && j2_mem_eq_ci(k, klen, "aborted"))
    return j2_v_bool(o->aborted ? 1 : 0);
  if (o->is_mediasource) {
    if (j2_mem_eq_ci(k, klen, "readystate")) {
      if (o->mse_ext) {
        struct j2_val ev;
        int ended = j2_obj_get_raw(o, "_ended", 6u, &ev, NULL) && j2_to_bool(ev);
        return j2_v_str(j2_str_c(vm, ended ? "ended" : "open"));
      }
      return j2_v_str(j2_str_c(vm, vm->mse_slots[o->mse_id].ended ? "ended" : "open"));
    }
  }
  if (o->is_selection) return j2_sel_get_prop(vm, o, k, klen);
  if (o->is_range) return j2_range_get_prop(vm, o, k, klen);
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
    if (j2_mem_eq_ci(m, mlen, "get") && argc) { struct j2_str *k = j2_to_str(vm, args[0]); struct j2_val v; return j2_obj_get_raw(o, k->data, k->len, &v, NULL) ? v : j2_v_null(); }
    if ((j2_mem_eq_ci(m, mlen, "set") || j2_mem_eq_ci(m, mlen, "append")) && argc >= 2u) { struct j2_str *k = j2_to_str(vm, args[0]), *v = j2_to_str(vm, args[1]); j2_obj_set(vm, o, k->data, k->len, j2_v_str(v)); return j2_v_undef(); }
    if (j2_mem_eq_ci(m, mlen, "has") && argc) { struct j2_str *k = j2_to_str(vm, args[0]); return j2_v_bool(j2_obj_get_raw(o, k->data, k->len, NULL, NULL)); }
    if (j2_mem_eq_ci(m, mlen, "delete") && argc) { struct j2_str *k = j2_to_str(vm, args[0]); j2_obj_del(o, k->data, k->len); return j2_v_undef(); }
    if (j2_mem_eq_ci(m, mlen, "tostring")) return j2_v_str(wa_usp_to_str(vm, o));
    if (j2_mem_eq_ci(m, mlen, "foreach") && argc && o->props) {
      size_t i;
      for (i = 0u; i < o->cap; ++i) if (o->props[i].used && o->props[i].key) {
        struct j2_val ca[2] = {o->props[i].val, j2_v_str(o->props[i].key)};
        (void)j2_call(vm, args[0], j2_v_undef(), ca, 2u);
        if (vm->flow == 4) break;
      }
      return j2_v_undef();
    }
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
    struct j2_val res;
    if (j2_sel_call_method(vm, o, m, mlen, args, argc, &res)) return res;
  }
  if (o->is_range) {
    struct j2_val res;
    if (j2_range_call_method(vm, o, m, mlen, args, argc, &res)) return res;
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
  if (o->is_perf && j2_mem_eq_ci(m, mlen, "now"))
    return j2_v_num((double)vm->now_ms);
  if (o->is_crypto_subtle && j2_mem_eq_ci(m, mlen, "digest"))
    return j2_crypto_digest(vm, args, argc);
  if (o->is_time_ranges && (j2_mem_eq_ci(m, mlen, "start") || j2_mem_eq_ci(m, mlen, "end"))) {
    struct j2_val v;
    if (argc && (size_t)j2_to_num(args[0]) == 0u &&
        j2_obj_get_raw(o, j2_mem_eq_ci(m, mlen, "start") ? "_s" : "_e", 2u, &v, NULL))
      return v;
    return j2_v_num(0.0);
  }
  if (o->is_abort_ctrl && j2_mem_eq_ci(m, mlen, "abort")) {
    struct j2_val sv;
    if (j2_obj_get_raw(o, "signal", 6u, &sv, NULL) && sv.kind == J2_OBJ) {
      struct j2_obj *sig = (struct j2_obj *)sv.u.ptr;
      if (!sig->aborted) {
        struct j2_val rsn = argc ? args[0] : j2_make_dom_exception(vm, "Aborted", "AbortError");
        sig->aborted = 1u;
        j2_obj_set_c(vm, sig, "reason", rsn);
        wa_et_emit(vm, sig, "abort", 5u);
      }
    }
    return j2_v_undef();
  }
  if (o->is_event_target) { int h = 0; struct j2_val r = j2_et_call_es(vm, o, m, mlen, args, argc, &h); if (h) return r; }
  if (o->is_abort_sig && j2_mem_eq_ci(m, mlen, "addeventlistener") && argc >= 2u) {
    struct j2_str *tp = j2_to_str(vm, args[0]);
    wa_et_add(vm, o, tp->data, tp->len, args[1], wa_opts_once(args, argc));
    return j2_v_undef();
  }
  if (o->is_mediasource) {
    if (j2_mem_eq_ci(m, mlen, "addeventlistener") && argc >= 2u) {
      struct j2_str *tp = j2_to_str(vm, args[0]);
      struct j2_val ev;
      wa_et_add(vm, o, tp->data, tp->len, args[1], wa_opts_once(args, argc));
      if (j2_mem_eq_ci(tp->data, tp->len, "sourceopen") &&
          !(o->mse_ext
                ? (j2_obj_get_raw(o, "_ended", 6u, &ev, NULL) && j2_to_bool(ev))
                : vm->mse_slots[o->mse_id].ended)) {
        wa_queue_ev(vm, o, 1u);
      }
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "addsourcebuffer") && argc) {
      struct j2_str *mime = j2_to_str(vm, args[0]);
      struct j2_obj *sb = j2_obj_new(vm, NULL);
      sb->is_sourcebuffer = 1u;
      sb->mse_id = o->mse_id;
      j2_obj_set_c(vm, sb, "updating", j2_v_bool(0));
      if (o->mse_ext && vm->hooks.mse_add_buf) {
        int sbi = -1;
        if (vm->hooks.mse_add_buf(vm->hooks.user_ctx, o->mse_ext_id,
                                  mime->data, &sbi) != 0 || sbi < 0) {
          j2_throw(vm, j2_make_dom_exception(vm, "Unsupported MIME", "NotSupportedError"));
          return j2_v_undef();
        }
        sb->mse_ext = 1u;
        sb->mse_ext_id = o->mse_ext_id;
        sb->sb_idx = (uint8_t)sbi;
      } else {
        wa_copy(vm->mse_slots[o->mse_id].mime, sizeof(vm->mse_slots[o->mse_id].mime), mime->data, mime->len);
      }
      return j2_v_obj(sb);
    }
    if (j2_mem_eq_ci(m, mlen, "endofstream")) {
      if (o->mse_ext) {
        if (vm->hooks.mse_end) (void)vm->hooks.mse_end(vm->hooks.user_ctx, o->mse_ext_id);
        j2_obj_set_c(vm, o, "_ended", j2_v_bool(1));
      } else {
        vm->mse_slots[o->mse_id].ended = 1;
      }
      vm->media_dirty = 1;
      return j2_v_undef();
    }
  }
  if (o->is_sourcebuffer) {
    if (j2_mem_eq_ci(m, mlen, "addeventlistener") && argc >= 2u) {
      struct j2_str *tp = j2_to_str(vm, args[0]);
      wa_et_add(vm, o, tp->data, tp->len, args[1], wa_opts_once(args, argc));
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "appendbuffer") && argc) {
      const uint8_t *src = NULL;
      size_t slen = 0u;
      int ok = 1;
      if (args[0].kind == J2_TYPED) {
        struct j2_typed *t = (struct j2_typed *)args[0].u.ptr;
        src = t->bytes;
        slen = t->len * (t->elem_kind == 5 ? 4u : (size_t)t->elem_kind);
      } else if (args[0].kind == J2_OBJ && ((struct j2_obj *)args[0].u.ptr)->backing) {
        struct j2_typed *b = ((struct j2_obj *)args[0].u.ptr)->backing;
        src = b->bytes;
        slen = b->len;
      }
      j2_obj_set_c(vm, o, "updating", j2_v_bool(1));
      if (o->mse_ext && vm->hooks.mse_append) {
        ok = (vm->hooks.mse_append(vm->hooks.user_ctx, o->mse_ext_id,
                                   (int)o->sb_idx, src, slen) == 0);
        if (ok) vm->media_dirty = 1;
      } else if (src && slen > 0u) {
        wa_mse_append(vm, o->mse_id, src, slen);
      }
      wa_queue_ev(vm, o, ok ? 2u : 3u);
      return j2_v_undef();
    }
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
  case J2N_EVENT_TARGET_CTOR: { struct j2_obj *et = j2_obj_new(vm, NULL); if (et) et->is_event_target = 1u; return j2_v_obj(et); }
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
  case J2N_ABORT_CTRL_CTOR: {
    struct j2_obj *ac = j2_obj_new(vm, NULL), *sig = j2_obj_new(vm, NULL);
    ac->is_abort_ctrl = 1u; sig->is_abort_sig = 1u; sig->aborted = 0u;
    j2_obj_set_c(vm, ac, "signal", j2_v_obj(sig));
    return j2_v_obj(ac);
  }
  case J2N_DOM_EXC_CTOR: {
    struct j2_str *ms = argc >= 1u ? j2_to_str(vm, args[0]) : j2_str_c(vm, "");
    struct j2_str *ns = argc >= 2u ? j2_to_str(vm, args[1]) : j2_str_c(vm, "Error");
    return j2_make_dom_exception(vm, ms->data, ns->data);
  }
  case J2N_PERF_NOW: return j2_v_num((double)vm->now_ms);
  case J2N_MSE_EMIT_EV:
    if (argc >= 1u && args[0].kind == J2_OBJ) {
      struct j2_obj *tgt = (struct j2_obj *)args[0].u.ptr;
      if (aux == 1u) wa_et_emit(vm, tgt, "sourceopen", 10u);
      else if (aux == 2u || aux == 3u) {
        j2_obj_set_c(vm, tgt, "updating", j2_v_bool(0));
        wa_et_emit(vm, tgt, aux == 2u ? "updateend" : "error", aux == 2u ? 9u : 5u);
      }
    }
    return j2_v_undef();
  case J2N_MEDIA_SOURCE_CTOR: {
    size_t i;
    struct j2_obj *ms = j2_obj_new(vm, NULL);
    ms->is_mediasource = 1u;
    if (vm->hooks.mse_create) {
      uint32_t ext_id = 0u;
      char ubuf[96];
      ubuf[0] = '\0';
      if (vm->hooks.mse_create(vm->hooks.user_ctx, &ext_id, ubuf, sizeof(ubuf)) == 0 &&
          ubuf[0] != '\0') {
        ms->mse_ext = 1u;
        ms->mse_ext_id = ext_id;
        j2_obj_set_c(vm, ms, "_blob_url", j2_v_str(j2_str_c(vm, ubuf)));
        j2_obj_set_c(vm, ms, "_ended", j2_v_bool(0));
        return j2_v_obj(ms);
      }
    }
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
    int ok;
    if (vm->hooks.mse_is_supported)
      return j2_v_bool(vm->hooks.mse_is_supported(vm->hooks.user_ctx, mt->data));
    ok = (j2_find_sub(mt->data, mt->len, "mp4", 3u) != NULL ||
          j2_find_sub(mt->data, mt->len, "webm", 4u) != NULL ||
          j2_find_sub(mt->data, mt->len, "avc", 3u) != NULL ||
          j2_find_sub(mt->data, mt->len, "mp4a", 4u) != NULL);
    return j2_v_bool(ok);
  }
  case J2N_URL_CREATE_OBJ:
    if (argc && args[0].kind == J2_OBJ && ((struct j2_obj *)args[0].u.ptr)->is_mediasource) {
      struct j2_obj *ms = (struct j2_obj *)args[0].u.ptr;
      struct j2_val uv;
      char ubuf[32];
      uint8_t idv = ms->mse_id;
      size_t p = 14u;
      if (ms->mse_ext && j2_obj_get_raw(ms, "_blob_url", 9u, &uv, NULL) && uv.kind == J2_STR)
        return uv;
      memcpy(ubuf, "blob:capy-mse/", 14u);
      ubuf[p++] = (char)('0' + (idv % 10u));
      ubuf[p] = '\0';
      return j2_v_str(j2_str_new(vm, ubuf, p));
    }
    return j2_v_str(j2_str_c(vm, "blob:capy-null/0"));
  case J2N_URL_REVOKE_OBJ:
    if (argc && vm->hooks.mse_revoke) {
      struct j2_str *us = j2_to_str(vm, args[0]);
      (void)vm->hooks.mse_revoke(vm->hooks.user_ctx, us->data);
    }
    return j2_v_undef();
  case J2N_WORKER_CTOR: return j2_worker_ctor(vm, args, argc);
  case J2N_WORKER_PUMP: j2_worker_pump(vm); return j2_v_undef();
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
      } else if (vm->style_sheet && vm->style_tree &&
                 el->dom_node != CAPY_DOM_NONE &&
                 el->dom_node < vm->doc->node_count) {
        struct wa_style_emit_ctx ectx;
        int want_pseudo = 0;
        if (vm->style_dirty || vm->style_tree->node_count != vm->doc->node_count) {
          if (capy_style_compute(vm->doc, vm->style_sheet, vm->style_tree) == 0) {
            vm->style_dirty = 0;
            vm->style_recompute_count++;
          }
        }
        if (argc >= 2u && args[1].kind == J2_STR) {
          struct j2_str *ps = (struct j2_str *)args[1].u.ptr;
          if (j2_mem_eq_ci(ps->data, ps->len, "::before") ||
              j2_mem_eq_ci(ps->data, ps->len, ":before"))
            want_pseudo = 1;
          else if (j2_mem_eq_ci(ps->data, ps->len, "::after") ||
                   j2_mem_eq_ci(ps->data, ps->len, ":after"))
            want_pseudo = 2;
        }
        ectx.vm = vm;
        ectx.cs = cs;
        if (want_pseudo > 0) {
          const struct capy_style_pseudo *p = capy_style_find_pseudo(
              vm->style_tree, el->dom_node, want_pseudo == 2);
          if (p) {
            j2_obj_set_c(vm, cs, "content",
                         j2_v_str(j2_str_new(vm, p->content, p->content_len)));
            j2_obj_set_c(vm, cs, "display",
                         j2_v_str(j2_str_c(vm, p->display == CAPY_DISP_BLOCK ? "block" : "inline")));
          } else {
            j2_obj_set_c(vm, cs, "content", j2_v_str(j2_str_c(vm, "none")));
          }
        } else {
          capy_style_emit_computed(&vm->style_tree->styles[el->dom_node],
                                   wa_emit_style_cb, &ectx);
        }
        used_hook = 1;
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
    j2_obj_set_c(vm, sel, "rangeCount",
                 j2_v_num((vm->sel_has_range || vm->selection_text[0]) ? 1.0 : 0.0));
    return j2_v_obj(sel);
  }
  case J2N_CREATE_RANGE: {
    struct j2_obj *rng = j2_obj_new(vm, NULL);
    j2_range_init_obj(vm, rng);
    return j2_v_obj(rng);
  }
  default: return j2_v_undef();
  }
}
