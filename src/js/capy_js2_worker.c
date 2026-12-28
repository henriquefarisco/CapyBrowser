/*
 * CapyJS 2.0 (P15b-2g, Etapa 16B): Isolated Web Worker runtime + JS2
 * `new Worker(url)` binding with structured-clone JSON postMessage, isolated
 * GC heap, step budget, and terminate().
 */
#include "capy_js2_worker.h"
#include "capy_js2_modules.h"

#include <string.h>

struct j2_worker_slot {
  int used;
  struct j2_obj *handle;
  struct capy_worker worker;
};

static int wk_enqueue_out(struct capy_worker *w, const char *s, size_t len,
                          int is_json) {
  struct capy_worker_msg *slot;
  if (!w || w->terminated || !s) return -1;
  if (w->out_count >= CAPY_WORKER_QUEUE_MAX) return -2;
  if (len >= CAPY_WORKER_MSG_MAX) len = CAPY_WORKER_MSG_MAX - 1u;
  slot = &w->out_q[w->out_tail];
  memcpy(slot->data, s, len);
  slot->data[len] = '\0';
  slot->len = len;
  slot->is_json = (uint8_t)(is_json ? 1 : 0);
  w->out_tail = (w->out_tail + 1u) % CAPY_WORKER_QUEUE_MAX;
  w->out_count++;
  w->msgs_sent++;
  return 0;
}

static void wk_flush_replies(struct capy_worker *w) {
  struct j2_val arrv, jarrv;
  if (!w || w->terminated) return;
  if (j2_env_get(w->vm.global_env, "__capy_wk_out", 13u, &arrv) &&
      arrv.kind == J2_ARR) {
    struct j2_arr *a = (struct j2_arr *)arrv.u.ptr;
    struct j2_arr *ja = NULL;
    size_t i;
    if (j2_env_get(w->vm.global_env, "__capy_wk_json", 14u, &jarrv) &&
        jarrv.kind == J2_ARR) {
      ja = (struct j2_arr *)jarrv.u.ptr;
    }
    for (i = 0u; i < a->len; ++i) {
      struct j2_str *s = j2_to_str(&w->vm, a->items[i]);
      int is_j = (ja && i < ja->len) ? j2_to_bool(ja->items[i]) : 0;
      if (s) (void)wk_enqueue_out(w, s->data, s->len, is_j);
    }
    a->len = 0u;
    if (ja) ja->len = 0u;
  }
}

static int wk_build_js_escaped(char *dst, size_t cap, const char *s, size_t len) {
  size_t i, p = 0u;
  if (cap < 3u) return -1;
  dst[p++] = '"';
  for (i = 0u; i < len; ++i) {
    unsigned char c = (unsigned char)s[i];
    if (p + 3u >= cap) return -2;
    if (c == '\\' || c == '"') {
      dst[p++] = '\\'; dst[p++] = (char)c;
    } else if (c == '\n') {
      dst[p++] = '\\'; dst[p++] = 'n';
    } else if (c == '\r') {
      dst[p++] = '\\'; dst[p++] = 'r';
    } else if (c == '\t') {
      dst[p++] = '\\'; dst[p++] = 't';
    } else {
      dst[p++] = (char)c;
    }
  }
  dst[p++] = '"';
  dst[p] = '\0';
  return (int)p;
}

int capy_worker_create(struct capy_worker *w, const char *script_url,
                       const char *script_src, size_t script_len,
                       const struct j2_hooks *mem_hooks) {
  static const char prelude[] =
      "var __capy_wk_out = [];"
      "var __capy_wk_json = [];"
      "var self = { onmessage: null, postMessage: function(m) {"
      "  if (typeof m === 'string') { __capy_wk_out.push(m); __capy_wk_json.push(false); }"
      "  else { __capy_wk_out.push(JSON.stringify(m)); __capy_wk_json.push(true); }"
      "} };"
      "function postMessage(m) { self.postMessage(m); }"
      "var document = undefined; var window = self;";
  struct j2_hooks hk;
  struct j2_val rv;
  if (!w || !script_src || !mem_hooks || !mem_hooks->alloc || !mem_hooks->free)
    return -1;
  memset(w, 0, sizeof(*w));
  memset(&hk, 0, sizeof(hk));
  /* Copy only memory/storage-neutral hooks; never expose DOM/cookie/fetch directly. */
  hk.alloc = mem_hooks->alloc;
  hk.free = mem_hooks->free;
  hk.user_ctx = mem_hooks->user_ctx;
  if (j2_init(&w->vm, NULL, script_url ? script_url : "worker://local", &hk) != 0)
    return -1;
  w->vm.max_steps = CAPY_WORKER_MAX_STEPS;
  w->active = 1;
  if (j2_eval(&w->vm, prelude, sizeof(prelude) - 1u, &rv) != 0) {
    capy_worker_terminate(w);
    return -1;
  }
  if (script_len > 0u) {
    (void)j2_eval(&w->vm, script_src, script_len, &rv);
    wk_flush_replies(w);
  }
  return 0;
}

static int wk_deliver_expr(struct capy_worker *w, const char *expr_pfx,
                           const char *payload, size_t len, const char *expr_sfx) {
  char call_buf[CAPY_WORKER_MSG_MAX * 2u + 160u];
  char esc[CAPY_WORKER_MSG_MAX * 2u + 8u];
  size_t p = 0u, pl, el, sl;
  struct j2_val rv;
  int n;
  if (!w || !w->active || w->terminated || (!payload && len > 0u)) return -1;
  if (len >= CAPY_WORKER_MSG_MAX) return -2;
  n = wk_build_js_escaped(esc, sizeof(esc), payload ? payload : "", len);
  if (n < 0) return -2;
  pl = strlen(expr_pfx);
  el = (size_t)n;
  sl = strlen(expr_sfx);
  if (pl + el + sl + 1u > sizeof(call_buf)) return -2;
  memcpy(call_buf + p, expr_pfx, pl); p += pl;
  memcpy(call_buf + p, esc, el); p += el;
  memcpy(call_buf + p, expr_sfx, sl); p += sl;
  call_buf[p] = '\0';
  w->msgs_recv++;
  w->vm.max_steps = CAPY_WORKER_MAX_STEPS;
  if (j2_eval(&w->vm, call_buf, p, &rv) != 0) return -1;
  wk_flush_replies(w);
  return 0;
}

int capy_worker_post_message(struct capy_worker *w, const char *msg, size_t len) {
  return wk_deliver_expr(
      w, "if (typeof self.onmessage === 'function') { self.onmessage({ data: ",
      msg, len, " }); }");
}

int capy_worker_post_json(struct capy_worker *w, const char *json, size_t len) {
  return wk_deliver_expr(
      w, "if (typeof self.onmessage === 'function') { self.onmessage({ data: JSON.parse(",
      json, len, ") }); }");
}

int capy_worker_poll_message_ex(struct capy_worker *w,
                                char *out_buf, size_t out_cap,
                                size_t *out_len, int *out_is_json) {
  struct capy_worker_msg *slot;
  size_t n;
  if (!w || w->out_count == 0u || !out_buf || out_cap == 0u) return 0;
  slot = &w->out_q[w->out_head];
  n = slot->len < out_cap - 1u ? slot->len : out_cap - 1u;
  memcpy(out_buf, slot->data, n);
  out_buf[n] = '\0';
  if (out_len) *out_len = n;
  if (out_is_json) *out_is_json = (int)slot->is_json;
  w->out_head = (w->out_head + 1u) % CAPY_WORKER_QUEUE_MAX;
  w->out_count--;
  return 1;
}

int capy_worker_poll_message(struct capy_worker *w,
                             char *out_buf, size_t out_cap, size_t *out_len) {
  return capy_worker_poll_message_ex(w, out_buf, out_cap, out_len, NULL);
}

void capy_worker_terminate(struct capy_worker *w) {
  if (!w || w->terminated) return;
  w->terminated = 1;
  w->active = 0;
  w->out_head = 0u;
  w->out_tail = 0u;
  w->out_count = 0u;
  j2_destroy(&w->vm);
}

/* ---- CapyJS 2.0 `new Worker(url)` integration ---------------------------- */

static void wk_emit_error(struct j2_vm *vm, struct j2_obj *handle,
                          const char *msg) {
  struct j2_val cb;
  if (j2_obj_get_raw(handle, "onerror", 7u, &cb, NULL) &&
      (cb.kind == J2_FN || cb.kind == J2_NATFN)) {
    struct j2_obj *ev = j2_obj_new(vm, NULL);
    struct j2_val evv;
    j2_obj_set_c(vm, ev, "message", j2_v_str(j2_str_c(vm, msg)));
    evv = j2_v_obj(ev);
    (void)j2_call(vm, cb, j2_v_obj(handle), &evv, 1u);
  }
}

void j2_worker_pump(struct j2_vm *vm) {
  size_t i;
  char buf[CAPY_WORKER_MSG_MAX];
  size_t len = 0u;
  int is_json = 0;
  if (!vm || !vm->workers) return;
  for (i = 0u; i < CAPY_WORKER_MAX_SLOTS; ++i) {
    struct j2_worker_slot *sl = &vm->workers[i];
    if (!sl->used || sl->worker.terminated || !sl->handle) continue;
    while (capy_worker_poll_message_ex(&sl->worker, buf, sizeof(buf), &len, &is_json)) {
      struct j2_val cb;
      if (j2_obj_get_raw(sl->handle, "onmessage", 9u, &cb, NULL) &&
          (cb.kind == J2_FN || cb.kind == J2_NATFN)) {
        struct j2_obj *ev = j2_obj_new(vm, NULL);
        struct j2_val data = is_json ? j2_json_parse(vm, buf, len)
                                     : j2_v_str(j2_str_new(vm, buf, len));
        struct j2_val evv;
        j2_obj_set_c(vm, ev, "data", data);
        evv = j2_v_obj(ev);
        (void)j2_call(vm, cb, j2_v_obj(sl->handle), &evv, 1u);
      }
    }
  }
}

struct j2_val j2_worker_ctor(struct j2_vm *vm, const struct j2_val *args,
                             size_t argc) {
  struct j2_str *us;
  j2_ext_fetch_fn fetch_fn;
  void *fctx;
  const char *src = NULL;
  size_t src_len = 0u, i;
  char resolved[CAPY_MOD_URL_MAX];
  struct j2_obj *wo;
  if (!vm || argc < 1u) {
    j2_throw_err(vm, "TypeError", "Worker requires script URL");
    return j2_v_undef();
  }
  fetch_fn = vm->hooks.worker_fetch ? vm->hooks.worker_fetch : vm->hooks.mod_fetch;
  fctx = vm->hooks.mod_ctx ? vm->hooks.mod_ctx : vm->hooks.user_ctx;
  if (!fetch_fn) {
    j2_throw_err(vm, "SecurityError", "Worker fetch hook not configured");
    return j2_v_undef();
  }
  us = j2_to_str(vm, args[0]);
  if (capy_mod_resolve_url(vm->page_url, us->data, resolved, sizeof(resolved)) != 0) {
    j2_throw_err(vm, "SyntaxError", "Invalid Worker URL");
    return j2_v_undef();
  }
  if (!vm->workers) {
    vm->workers = (struct j2_worker_slot *)j2_raw_alloc(
        vm, sizeof(struct j2_worker_slot) * CAPY_WORKER_MAX_SLOTS);
    if (!vm->workers) {
      j2_throw_err(vm, "RangeError", "Worker pool OOM");
      return j2_v_undef();
    }
    memset(vm->workers, 0, sizeof(struct j2_worker_slot) * CAPY_WORKER_MAX_SLOTS);
  }
  for (i = 0u; i < CAPY_WORKER_MAX_SLOTS; ++i) {
    if (!vm->workers[i].used) break;
  }
  if (i >= CAPY_WORKER_MAX_SLOTS) {
    j2_throw_err(vm, "RangeError", "Worker limit exceeded");
    return j2_v_undef();
  }
  if (fetch_fn(fctx, resolved, &src, &src_len) != 0 || !src) {
    j2_throw_err(vm, "NetworkError", "Worker script fetch failed");
    return j2_v_undef();
  }
  wo = j2_obj_new(vm, NULL);
  wo->is_worker = 1u;
  wo->worker_id = (uint8_t)i;
  vm->workers[i].used = 1;
  vm->workers[i].handle = wo;
  if (capy_worker_create(&vm->workers[i].worker, resolved, src, src_len,
                         &vm->hooks) != 0 ||
      vm->workers[i].worker.vm.has_error) {
    j2_obj_set_c(vm, wo, "terminated", j2_v_bool(1));
    if (vm->workers[i].worker.vm.has_error)
      j2_obj_set_c(vm, wo, "lastError",
                   j2_v_str(j2_str_c(vm, vm->workers[i].worker.vm.last_error)));
    capy_worker_terminate(&vm->workers[i].worker);
    vm->workers[i].used = 0;
    vm->workers[i].handle = NULL;
    return j2_v_obj(wo);
  }
  j2_obj_set_c(vm, wo, "terminated", j2_v_bool(0));
  j2_mtask_push(vm, j2_v_nat(J2N_WORKER_PUMP, 0u, 0u), j2_v_undef());
  return j2_v_obj(wo);
}

struct j2_val j2_worker_call_method(struct j2_vm *vm, struct j2_obj *o,
                                    const char *m, size_t mlen,
                                    const struct j2_val *args, size_t argc) {
  struct j2_worker_slot *sl;
  if (!vm || !o || !o->is_worker || !vm->workers ||
      o->worker_id >= CAPY_WORKER_MAX_SLOTS)
    return j2_v_undef();
  sl = &vm->workers[o->worker_id];
  if (j2_mem_eq_ci(m, mlen, "terminate")) {
    if (sl->used) {
      capy_worker_terminate(&sl->worker);
      sl->used = 0;
      sl->handle = NULL;
    }
    j2_obj_set_c(vm, o, "terminated", j2_v_bool(1));
    return j2_v_undef();
  }
  if (j2_mem_eq_ci(m, mlen, "postmessage") && argc >= 1u) {
    int rc;
    if (!sl->used || sl->worker.terminated) return j2_v_undef();
    if (args[0].kind == J2_FN || args[0].kind == J2_NATFN ||
        (args[0].kind == J2_OBJ &&
         ((struct j2_obj *)args[0].u.ptr)->dom_node != CAPY_DOM_NONE)) {
      j2_throw_err(vm, "DataCloneError", "Object could not be cloned");
      return j2_v_undef();
    }
    if (args[0].kind == J2_STR) {
      struct j2_str *s = (struct j2_str *)args[0].u.ptr;
      rc = capy_worker_post_message(&sl->worker, s->data, s->len);
    } else {
      struct j2_str *js = j2_json_stringify(vm, args[0], 0);
      if (!js) {
        j2_throw_err(vm, "DataCloneError", "Structured clone failed");
        return j2_v_undef();
      }
      rc = capy_worker_post_json(&sl->worker, js->data, js->len);
    }
    if (rc != 0) {
      wk_emit_error(vm, o, sl->worker.vm.has_error
                               ? sl->worker.vm.last_error
                               : "Worker message failed");
    } else {
      j2_mtask_push(vm, j2_v_nat(J2N_WORKER_PUMP, 0u, 0u), j2_v_undef());
    }
    return j2_v_undef();
  }
  return j2_v_undef();
}

void j2_worker_gc_mark(struct j2_vm *vm, void (*mark_val)(struct j2_val)) {
  size_t i;
  if (!vm || !vm->workers || !mark_val) return;
  for (i = 0u; i < CAPY_WORKER_MAX_SLOTS; ++i) {
    if (vm->workers[i].used && vm->workers[i].handle)
      mark_val(j2_v_obj(vm->workers[i].handle));
  }
}

void j2_worker_destroy_all(struct j2_vm *vm) {
  size_t i;
  if (!vm || !vm->workers) return;
  for (i = 0u; i < CAPY_WORKER_MAX_SLOTS; ++i) {
    if (vm->workers[i].used && !vm->workers[i].worker.terminated)
      capy_worker_terminate(&vm->workers[i].worker);
  }
  j2_raw_free(vm, vm->workers,
              sizeof(struct j2_worker_slot) * CAPY_WORKER_MAX_SLOTS);
  vm->workers = NULL;
}
