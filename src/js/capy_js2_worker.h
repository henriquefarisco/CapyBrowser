/*
 * CapyJS 2.0 (P15b-2d, Etapa 16B): Isolated Web Worker runtime.
 * Runs worker scripts inside a dedicated `struct j2_vm` with NO DOM access,
 * bounded step budget, copy-based string message passing, and immediate
 * GC teardown on terminate(). Pure freestanding C11.
 */
#ifndef CAPY_JS2_WORKER_H
#define CAPY_JS2_WORKER_H

#include "capy_js2.h"

#define CAPY_WORKER_QUEUE_MAX  16u
#define CAPY_WORKER_MSG_MAX    512u
#define CAPY_WORKER_MAX_STEPS  200000u
#define CAPY_WORKER_MAX_SLOTS  4u

struct capy_worker_msg {
  char data[CAPY_WORKER_MSG_MAX];
  size_t len;
  uint8_t is_json; /* 1 when serialized via structured-clone JSON */
};

struct capy_worker {
  int active;
  int terminated;
  struct j2_vm vm;
  struct capy_worker_msg out_q[CAPY_WORKER_QUEUE_MAX];
  size_t out_head;
  size_t out_tail;
  size_t out_count;
  uint64_t msgs_sent;
  uint64_t msgs_recv;
};

/* Create an isolated worker VM (doc=NULL so DOM globals cannot be accessed).
 * Executes `script_src` within CAPY_WORKER_MAX_STEPS. Returns 0 on success. */
int capy_worker_create(struct capy_worker *w, const char *script_url,
                       const char *script_src, size_t script_len,
                       const struct j2_hooks *mem_hooks);

/* Deliver a copy-isolated message string into the worker's onmessage handler
 * and capture any reply emitted via postMessage(). Returns 0 on success. */
int capy_worker_post_message(struct capy_worker *w, const char *msg, size_t len);

/* Deliver a structured-clone JSON payload into the worker's onmessage handler. */
int capy_worker_post_json(struct capy_worker *w, const char *json, size_t len);

/* Pop the next message posted from the worker to its parent.
 * Returns 1 if a message was dequeued, 0 if queue empty. */
int capy_worker_poll_message(struct capy_worker *w,
                             char *out_buf, size_t out_cap, size_t *out_len);
int capy_worker_poll_message_ex(struct capy_worker *w,
                                char *out_buf, size_t out_cap,
                                size_t *out_len, int *out_is_json);

/* Terminate worker and free its entire isolated GC heap immediately. */
void capy_worker_terminate(struct capy_worker *w);

#endif /* CAPY_JS2_WORKER_H */
