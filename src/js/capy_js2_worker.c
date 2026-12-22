/*
 * CapyJS 2.0 (P15b-2d, Etapa 16B): Isolated Web Worker runtime.
 */
#include "capy_js2_worker.h"

#include <string.h>

static int wk_enqueue_out(struct capy_worker *w, const char *s, size_t len) {
  struct capy_worker_msg *slot;
  if (!w || w->terminated || !s) return -1;
  if (w->out_count >= CAPY_WORKER_QUEUE_MAX) return -2;
  if (len >= CAPY_WORKER_MSG_MAX) len = CAPY_WORKER_MSG_MAX - 1u;
  slot = &w->out_q[w->out_tail];
  memcpy(slot->data, s, len);
  slot->data[len] = '\0';
  slot->len = len;
  w->out_tail = (w->out_tail + 1u) % CAPY_WORKER_QUEUE_MAX;
  w->out_count++;
  w->msgs_sent++;
  return 0;
}

static void wk_flush_replies(struct capy_worker *w) {
  struct j2_val arrv;
  if (!w || w->terminated) return;
  if (j2_env_get(w->vm.global_env, "__capy_wk_out", 13u, &arrv) &&
      arrv.kind == J2_ARR) {
    struct j2_arr *a = (struct j2_arr *)arrv.u.ptr;
    size_t i;
    for (i = 0u; i < a->len; ++i) {
      struct j2_str *s = j2_to_str(&w->vm, a->items[i]);
      if (s) (void)wk_enqueue_out(w, s->data, s->len);
    }
    a->len = 0u;
  }
}

int capy_worker_create(struct capy_worker *w, const char *script_url,
                       const char *script_src, size_t script_len,
                       const struct j2_hooks *mem_hooks) {
  static const char prelude[] =
      "var __capy_wk_out = [];"
      "var self = { onmessage: null, postMessage: function(m) { __capy_wk_out.push(m); } };"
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
    j2_drain_microtasks(&w->vm);
  }
  wk_flush_replies(w);
  return 0;
}

static size_t wk_escape_js(const char *src, size_t len, char *out, size_t cap) {
  size_t i, p = 0u;
  for (i = 0u; i < len && p + 3u < cap; ++i) {
    unsigned char c = (unsigned char)src[i];
    if (c == '\\' || c == '\'') { out[p++] = '\\'; out[p++] = (char)c; }
    else if (c == '\n') { out[p++] = '\\'; out[p++] = 'n'; }
    else if (c == '\r') { out[p++] = '\\'; out[p++] = 'r'; }
    else if (c >= 0x20u && c != 0x7fu) { out[p++] = (char)c; }
  }
  out[p] = '\0';
  return p;
}

int capy_worker_post_message(struct capy_worker *w, const char *msg, size_t len) {
  char esc[CAPY_WORKER_MSG_MAX * 2u];
  char code[CAPY_WORKER_MSG_MAX * 2u + 160u];
  const char *p1 = "if (typeof self.onmessage === 'function') { self.onmessage({ data: '";
  const char *p2 = "' }); } else if (typeof onmessage === 'function') { onmessage({ data: '";
  const char *p3 = "' }); }";
  size_t elen, pos = 0u, l1, l2, l3;
  struct j2_val rv;
  if (!w || !w->active || w->terminated || (!msg && len > 0u)) return -1;
  if (len >= CAPY_WORKER_MSG_MAX) len = CAPY_WORKER_MSG_MAX - 1u;
  elen = wk_escape_js(msg ? msg : "", len, esc, sizeof(esc));
  l1 = strlen(p1); l2 = strlen(p2); l3 = strlen(p3);
  if (l1 + elen + l2 + elen + l3 + 1u > sizeof(code)) return -1;
  memcpy(code + pos, p1, l1); pos += l1;
  memcpy(code + pos, esc, elen); pos += elen;
  memcpy(code + pos, p2, l2); pos += l2;
  memcpy(code + pos, esc, elen); pos += elen;
  memcpy(code + pos, p3, l3); pos += l3;
  code[pos] = '\0';
  w->msgs_recv++;
  w->vm.steps = 0u;
  (void)j2_eval(&w->vm, code, pos, &rv);
  j2_drain_microtasks(&w->vm);
  wk_flush_replies(w);
  return 0;
}

int capy_worker_poll_message(struct capy_worker *w,
                             char *out_buf, size_t out_cap, size_t *out_len) {
  struct capy_worker_msg *m;
  size_t n;
  if (!w || !out_buf || out_cap == 0u || w->out_count == 0u) return 0;
  m = &w->out_q[w->out_head];
  n = m->len < out_cap - 1u ? m->len : out_cap - 1u;
  memcpy(out_buf, m->data, n);
  out_buf[n] = '\0';
  if (out_len) *out_len = n;
  w->out_head = (w->out_head + 1u) % CAPY_WORKER_QUEUE_MAX;
  w->out_count--;
  return 1;
}

void capy_worker_terminate(struct capy_worker *w) {
  if (!w) return;
  if (!w->terminated && w->active) {
    j2_destroy(&w->vm);
  }
  w->terminated = 1;
  w->active = 0;
  w->out_count = 0u;
  w->out_head = 0u;
  w->out_tail = 0u;
}
