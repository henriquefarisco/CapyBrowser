/*
 * CapyJS 2.0: freestanding, GC-heap, ES6+ JavaScript engine & Web API runtime.
 * Zero libc malloc/stdio/libm — caller supplies alloc/free hooks (malloc/free
 * on host tests, capy_mmap pool up to 32 MiB on CapyOS ring-3).
 */
#ifndef CAPY_JS2_H
#define CAPY_JS2_H

#include <stddef.h>
#include <stdint.h>

#include "capy_js.h"
#include "dom.h"

#define J2_MAX_STEPS_DEFAULT 1000000u
#define J2_MAX_CALL_DEPTH 64u
#define J2_CONSOLE_MAX 2048u

typedef void *(*j2_alloc_fn)(void *ctx, size_t size);
typedef void (*j2_free_fn)(void *ctx, void *ptr, size_t size);
typedef void (*j2_yield_fn)(void *ctx);

/* Host network fetch hook for JS fetch() / XMLHttpRequest.
 * Must enforce CSP/SSRF/anti-tracking before performing I/O.
 * Returns HTTP status (e.g. 200) on success and populates *out_body via
 * alloc_cb (or static buffer freed? Here caller copies into JS string before
 * free_body_cb or passes heap buffer allocated with vm->alloc!). */
typedef int (*j2_fetch_fn)(void *ctx, const char *method, const char *url,
                           const char *content_type, const char *req_body,
                           size_t req_body_len, char **out_body,
                           size_t *out_len, int *out_status);

/* Origin-scoped storage hooks (localStorage / sessionStorage). */
typedef int (*j2_storage_get_fn)(void *ctx, int is_session, const char *key,
                                 char *out_val, size_t out_cap);
typedef void (*j2_storage_set_fn)(void *ctx, int is_session, const char *key,
                                  const char *val);
typedef void (*j2_storage_del_fn)(void *ctx, int is_session, const char *key);
typedef void (*j2_storage_clr_fn)(void *ctx, int is_session);

/* Optional CSS selector query hook (wired to capy_style_query_all). */
typedef size_t (*j2_query_fn)(void *ctx, const struct capy_dom_doc *doc,
                              size_t scope_root, const char *sel,
                              size_t sel_len, size_t *out_nodes,
                              size_t max_out);

/* Optional layout rect query hook for getBoundingClientRect(). */
typedef int (*j2_rect_fn)(void *ctx, size_t dom_node, int32_t *x, int32_t *y,
                          int32_t *w, int32_t *h);

/* Optional document.cookie hooks (RFC 6265 jar hiding HttpOnly cookies). */
typedef int (*j2_cookie_get_fn)(void *ctx, char *out, size_t cap);
typedef void (*j2_cookie_set_fn)(void *ctx, const char *hdr_line);

/* Optional computed style query hook for window.getComputedStyle(el). */
typedef void (*j2_style_emit_fn)(void *emit_ctx, const char *prop,
                                 const char *val);
typedef int (*j2_computed_style_fn)(void *ctx, size_t dom_node,
                                    j2_style_emit_fn emit, void *emit_ctx);

struct capy_mod_graph;
struct capy_style_sheet;
struct capy_style_tree;
struct j2_worker_slot;
struct j2_edit_history;

typedef int (*j2_ext_fetch_fn)(void *ctx, const char *url,
                               const char **out_src, size_t *out_len);
typedef int (*j2_ext_allow_inline_fn)(void *ctx);

/* Wave 2 additive extended fetch + MSE + media capability hooks. */
struct j2_fetch_req {
  const char *method;
  const char *url;
  const char *content_type;
  const char *headers_raw; /* "Name: Value\r\n..." or NULL */
  const char *body;
  size_t body_len;
  int (*is_aborted)(void *sig_ctx);
  void *sig_ctx;
};

struct j2_fetch_resp {
  int status;
  int aborted;
  char *body;
  size_t body_len;
  const char *headers_raw; /* "Name: Value\r\n..." or NULL (valid during call) */
};

typedef int (*j2_fetch_ex_fn)(void *ctx, const struct j2_fetch_req *req,
                              struct j2_fetch_resp *resp);
typedef const char *(*j2_media_can_play_fn)(void *ctx, const char *mime);
typedef int (*j2_mse_create_fn)(void *ctx, uint32_t *out_id,
                                char *out_url, size_t url_cap);
typedef int (*j2_mse_is_supported_fn)(void *ctx, const char *mime);
typedef int (*j2_mse_add_buf_fn)(void *ctx, uint32_t src_id, const char *mime,
                                 int *out_sb_idx);
typedef int (*j2_mse_append_fn)(void *ctx, uint32_t src_id, int sb_idx,
                                const uint8_t *data, size_t len);
typedef int (*j2_mse_end_fn)(void *ctx, uint32_t src_id);
typedef int (*j2_mse_revoke_fn)(void *ctx, const char *blob_url);

/* Wave 3 additive: host SHA-256 (BearSSL) + <video>/<audio> state bridge. */
struct j2_media_state {
  int ready_state;
  double current_time;
  double duration;
  int video_width;
  int video_height;
  int error_code;
  double buffered_start;
  double buffered_end;
  int has_buffered;
};
typedef int (*j2_sha256_fn)(void *ctx, const uint8_t *data, size_t len,
                            uint8_t out[32]);
typedef int (*j2_media_get_state_fn)(void *ctx, uint32_t node_id,
                                     const char *src,
                                     struct j2_media_state *out);

/* Wave 6b additive: cross-origin iframe/window postMessage hook.
 * `iframe_node_id` is the DOM node index of the target <iframe> (or
 * CAPY_DOM_NONE for non-iframe target). `msg_json` is JSON-encoded payload
 * (valid only during the call). Return 0 on delivery/accept. */
typedef int (*j2_iframe_post_message_fn)(void *ctx, size_t iframe_node_id,
                                         const char *target_origin,
                                         const char *msg_json,
                                         size_t msg_len);

struct j2_hooks {
  j2_alloc_fn alloc;
  j2_free_fn free;
  j2_yield_fn yield;
  j2_fetch_fn fetch;
  j2_storage_get_fn storage_get;
  j2_storage_set_fn storage_set;
  j2_storage_del_fn storage_del;
  j2_storage_clr_fn storage_clr;
  j2_query_fn query_all;
  j2_rect_fn get_rect;
  j2_cookie_get_fn cookie_get;
  j2_cookie_set_fn cookie_set;
  j2_computed_style_fn get_computed_style;
  void *user_ctx;
  /* P15b-2g additive hooks (zero-initialized when omitted). */
  j2_ext_fetch_fn mod_fetch;
  j2_ext_allow_inline_fn mod_allow_inline;
  j2_ext_fetch_fn worker_fetch;
  void *mod_ctx;
  /* Wave 2 additive hooks (zero-initialized when omitted). */
  j2_fetch_ex_fn fetch_ex;
  j2_media_can_play_fn media_can_play;
  j2_mse_create_fn mse_create;
  j2_mse_is_supported_fn mse_is_supported;
  j2_mse_add_buf_fn mse_add_buf;
  j2_mse_append_fn mse_append;
  j2_mse_end_fn mse_end;
  j2_mse_revoke_fn mse_revoke;
  /* Wave 3 additive hooks (zero-initialized when omitted). */
  j2_sha256_fn sha256;
  j2_media_get_state_fn media_get_state;
  /* Wave 6b additive hooks (zero-initialized when omitted). */
  j2_iframe_post_message_fn iframe_post_message;
};

/* ---- Dynamic GC value model --------------------------------------------- */

enum j2_val_kind {
  J2_UNDEF = 0,
  J2_NULL,
  J2_BOOL,
  J2_NUM,
  J2_STR,
  J2_OBJ,
  J2_ARR,
  J2_FN,
  J2_NATFN,
  J2_ENV,
  J2_PROMISE,
  J2_REGEX,
  J2_MAP,
  J2_SET,
  J2_TYPED,
  J2_DOM_NODE,
  J2_SYMBOL
};

struct j2_gc_hdr {
  enum j2_val_kind kind;
  uint8_t marked;
  uint8_t pad[3];
  size_t alloc_size;
  struct j2_gc_hdr *next;
};

struct j2_str {
  struct j2_gc_hdr hdr;
  size_t len;
  char data[1]; /* flexible tail */
};

struct j2_val {
  enum j2_val_kind kind;
  union {
    int b;
    double n;
    struct j2_gc_hdr *ptr;
    struct {
      uint16_t id;
      uint16_t aux;
      size_t node;
    } nat;
    size_t dom_node;
  } u;
};

struct j2_prop {
  struct j2_str *key;
  struct j2_val val;
  struct j2_val getter;
  struct j2_val setter;
  uint8_t used;
  uint8_t is_const;
  uint8_t has_get;
  uint8_t has_set;
};

struct j2_obj {
  struct j2_gc_hdr hdr;
  struct j2_obj *proto;
  struct j2_prop *props;
  size_t cap;
  size_t count;
  uint8_t frozen;
  uint8_t is_style_proxy;
  uint8_t is_classlist;
  uint8_t is_dataset;
  uint8_t is_storage;
  uint8_t storage_is_session;
  size_t dom_node;
  size_t canvas_idx;
  uint8_t is_canvas_ctx;
  uint8_t is_xhr;
  uint8_t is_headers;
  uint8_t is_url;
  uint8_t is_usp;
  uint8_t is_mediasource;
  uint8_t is_sourcebuffer;
  uint8_t is_observer;
  uint8_t is_selection;
  uint8_t is_range;
  uint8_t is_clipboard;
  uint8_t is_arraybuf;
  uint8_t is_dataview;
  uint8_t is_textenc;
  uint8_t is_textdec;
  uint8_t is_domparser;
  uint8_t is_shadow_root;
  uint8_t is_custom_elements;
  uint8_t mse_id;
  uint8_t is_event;
  uint8_t ev_prevented;
  uint8_t ev_stopped;
  uint8_t ev_bubbles;
  uint8_t is_error;
  uint8_t is_date;
  double date_ms;
  struct j2_typed *backing;
  /* P15b-2g additive: Web Worker handle. */
  uint8_t is_worker;
  uint8_t worker_id;
  /* Wave 2 additive: AbortController / AbortSignal / performance / MSE host ID. */
  uint8_t is_abort_ctrl;
  uint8_t is_abort_sig;
  uint8_t is_perf;
  uint8_t aborted;
  uint8_t mse_ext;
  uint8_t sb_idx;
  uint32_t mse_ext_id;
  uint8_t is_crypto_subtle;
  uint8_t is_time_ranges;
  /* Wave 6b additive: HTMLIFrameElement.contentWindow / ev.source proxy. */
  uint8_t is_iframe_win;
  /* Wave 14 additive: standalone EventTarget instance. */
  uint8_t is_event_target;
};

struct j2_arr {
  struct j2_gc_hdr hdr;
  struct j2_val *items;
  size_t len;
  size_t cap;
};

struct j2_env_slot {
  struct j2_str *name;
  struct j2_val val;
  uint8_t is_const;
  uint8_t used;
};

struct j2_env {
  struct j2_gc_hdr hdr;
  struct j2_env *parent;
  struct j2_env_slot *slots;
  size_t cap;
  size_t count;
};

struct j2_fn {
  struct j2_gc_hdr hdr;
  struct j2_str *name;
  struct j2_env *closure;
  struct j2_str **params;
  const char **def_src;
  size_t *def_len;
  size_t param_count;
  int rest_idx; /* -1 or index of ...rest param */
  const char *body_src;
  size_t body_len;
  int is_expr_body;
  int is_arrow;
  int is_async;
  struct j2_obj *prototype;
  struct j2_obj *super_ctor;
  struct j2_fn *super_ctor_fn;
  struct j2_obj *static_obj;
  struct j2_val bound_this;
  int has_bound_this;
  struct j2_val *bound_args;
  size_t bound_argc;
  /* Wave 6 additive: pre-tokenized body slice (references owning script_chunk). */
  const struct j2_tokbuf *body_tb;
  size_t body_tpos;
  size_t body_tend;
  /* Wave 8 additive: lazily compiled bytecode (owned by vm->bc_list). */
  struct j2_bc *bc;
  uint8_t bc_tried; /* 0 = untried, 1 = compiled, 2 = unsupported */
  /* Wave 16 additive: bound native function metadata (GC-safe via bound_this/args). */
  uint8_t is_bound_nat;
  uint16_t bound_nat_id;
  uint16_t bound_nat_aux;
  size_t bound_nat_node;
};

struct j2_promise_waiter {
  struct j2_val on_fulfill;
  struct j2_val on_reject;
  struct j2_promise *next_promise;
};

struct j2_promise {
  struct j2_gc_hdr hdr;
  int state; /* 0 = pending, 1 = fulfilled, 2 = rejected */
  struct j2_val value;
  struct j2_promise_waiter *waiters;
  size_t waiter_count;
  size_t waiter_cap;
};

struct j2_regex {
  struct j2_gc_hdr hdr;
  struct j2_str *pattern;
  int flag_i;
  int flag_g;
  int flag_m;
  size_t last_index;
};

struct j2_map_entry {
  struct j2_val key;
  struct j2_val val;
  uint8_t used;
};

struct j2_map {
  struct j2_gc_hdr hdr;
  struct j2_map_entry *entries;
  size_t count;
  size_t cap;
  int is_set;
  uint8_t is_weak;
};

struct j2_typed {
  struct j2_gc_hdr hdr;
  int elem_kind; /* 1=Uint8, 4=Int32, 5=Float32, 8=Float64 */
  size_t len;
  uint8_t *bytes;
};

struct j2_microtask {
  struct j2_val fn;
  struct j2_val arg;
};

struct j2_timer {
  uint32_t id;
  int active;
  int repeat;
  uint64_t interval_ms;
  uint64_t next_fire_ms;
  struct j2_val fn;
};

#define J2_MSE_MAX_SLOTS 8u
#define J2_MSE_SLOT_CAP (8u * 1024u * 1024u)
#define J2_PENDING_SCRIPTS_MAX 16u
#define J2_SHADOW_HOSTS_MAX 32u

struct j2_mse_slot {
  int active;
  int ended;
  char mime[64];
  uint8_t *bytes;
  size_t len;
  size_t cap;
};

struct j2_observer {
  int active;
  int kind; /* 1=Mutation, 2=Resize, 3=Intersection */
  struct j2_val cb;
  size_t target_node;
};

struct j2_listener {
  int active;
  uint8_t capture;
  char event_type[24];
  size_t target_node; /* CAPY_DOM_NONE = window/document */
  struct j2_val fn;
};

struct j2_tokbuf;
struct j2_bc;
struct j2_bc_frame;

struct j2_script_chunk {
  char *buf;
  size_t len;
  struct j2_tokbuf *tb;
  struct j2_script_chunk *next;
};

struct j2_vm {
  struct j2_hooks hooks;
  struct capy_dom_doc *doc;
  struct j2_gc_hdr *gc_head;
  size_t gc_bytes;
  size_t gc_threshold;
  size_t gc_allocs;

  struct j2_env *global_env;
  struct j2_env *cur_env;
  struct j2_val cur_this;
  struct j2_obj *cur_super_proto;
  struct j2_fn *cur_super_ctor;
  struct j2_obj *obj_proto;
  struct j2_obj *arr_proto;
  struct j2_obj *str_proto;
  struct j2_obj *fn_proto;

  /* Global singletons */
  struct j2_obj *window_obj;
  struct j2_obj *doc_obj;
  struct j2_obj *location_obj;
  struct j2_obj *history_obj;
  struct j2_obj *navigator_obj;
  struct j2_obj *console_obj;
  struct j2_obj *math_obj;
  struct j2_obj *promise_ns;
  struct j2_obj *date_ns;
  struct j2_obj *local_storage;
  struct j2_obj *session_storage;

  /* Microtask queue */
  struct j2_microtask mtasks[128];
  size_t mtask_head;
  size_t mtask_tail;

  /* Timers, rAF, listeners, observers */
  struct j2_timer timers[32];
  struct j2_timer rafs[16];
  struct j2_listener listeners[64];
  struct j2_observer observers[16];
  uint32_t next_timer_id;
  uint32_t next_sym_id;

  /* Live scripts retained so closures/functions reference valid source text */
  struct j2_script_chunk *scripts;

  /* Execution & flow control */
  uint32_t steps;
  uint32_t max_steps;
  uint32_t depth;
  int flow; /* 0=none, 1=return, 2=break, 3=continue, 4=throw */
  char flow_label[32];
  struct j2_val flow_val;
  struct j2_val thrown_val;
  int has_error;
  char last_error[192];

  /* Runtime state */
  char page_url[CAPY_URL_MAX_LEN + 1u];
  char pending_redirect[CAPY_URL_MAX_LEN + 1u];
  int has_pending_redirect;
  char cookie_jar[512];
  char clipboard[2048];
  char selection_text[1024];
  size_t selection_node;
  size_t shadow_sr_nodes[J2_SHADOW_HOSTS_MAX];
  size_t shadow_host_nodes[J2_SHADOW_HOSTS_MAX];
  size_t shadow_host_count;
  size_t active_edit_node;
  size_t edit_text_node, edit_offset; /* UTF-8 byte offset within one text leaf */
  int edit_busy;
  int dom_dirty;
  int canvas_dirty;
  int media_dirty;
  char pending_scripts[J2_PENDING_SCRIPTS_MAX][CAPY_URL_MAX_LEN + 1u];
  size_t pending_script_nodes[J2_PENDING_SCRIPTS_MAX];
  size_t pending_script_head;
  size_t pending_script_tail;
  struct j2_mse_slot mse_slots[J2_MSE_MAX_SLOTS];
  uint64_t now_ms;
  uint32_t prng;
  uint32_t vp_w, vp_h;
  char console_log[J2_CONSOLE_MAX];
  size_t console_len;
  struct capy_js_canvas canvases[CAPY_JS_MAX_CANVASES];

  /* P15b-2g / P17b additive state (zero-initialized by j2_init). */
  uint64_t total_steps;
  uint32_t yield_interval; /* 0 = default 16384 steps */
  uint32_t yield_count;
  uint32_t max_tick_steps; /* 0 = default max_steps */
  int yielded_abort;
  struct j2_worker_slot *workers; /* lazy-allocated */
  struct capy_mod_graph *mod_graph; /* lazy-allocated for dynamic import / modules */
  char cur_module_url[CAPY_URL_MAX_LEN + 1u];
  const struct capy_style_sheet *style_sheet;
  struct capy_style_tree *style_tree;
  int style_dirty;
  uint64_t style_recompute_count;
  size_t sel_start_node;
  size_t sel_start_off; /* UTF-8 byte offset inside sel_start_node */
  size_t sel_end_node;
  size_t sel_end_off;   /* UTF-8 byte offset inside sel_end_node */
  int sel_has_range;
  struct j2_edit_history *edit_hist; /* lazy-allocated undo/redo stack */
  /* Wave 2 additive: persistent shadowRoot wrappers across getElementById(). */
  struct j2_obj *shadow_sr_objs[J2_SHADOW_HOSTS_MAX];
  uint8_t shadow_sr_open[J2_SHADOW_HOSTS_MAX];
  /* Wave 3 additive: callable String namespace + non-reentrant fetch timer poll. */
  struct j2_obj *str_ns;
  int in_fetch_poll;
  /* Wave 8 additive: compiled bytecode list & reusable operand/local slab. */
  struct j2_bc *bc_list;
  struct j2_bc_frame *bc_top;
  struct j2_val *bc_stack;
  uint32_t bc_stack_cap;
  uint32_t bc_sp;
  /* Wave 12b additive: non-zero prevents mid-expression GC sweeps. */
  uint32_t gc_lock;
  /* Wave 16 additive: built-in primitive/regex prototypes + Object/Array ns. */
  struct j2_obj *num_proto;
  struct j2_obj *bool_proto;
  struct j2_obj *regex_proto;
  struct j2_obj *obj_ns;
  struct j2_obj *arr_ns;
};

/* ---- Public Lifecycle & Execution API ----------------------------------- */

int j2_init(struct j2_vm *vm, struct capy_dom_doc *doc, const char *page_url,
            const struct j2_hooks *hooks);
void j2_destroy(struct j2_vm *vm);
int j2_eval(struct j2_vm *vm, const char *src, size_t len, struct j2_val *out);
int j2_run_inline_scripts(struct j2_vm *vm);
int j2_run_page_scripts(struct j2_vm *vm);
int j2_tick(struct j2_vm *vm, uint64_t now_ms);
int j2_pump_timers_abort(struct j2_vm *vm, uint64_t now_ms);
int j2_dispatch_key(struct j2_vm *vm, const char *type, const char *key,
                    int key_code);
int j2_dispatch_mouse(struct j2_vm *vm, const char *type, int x, int y,
                      int button, size_t target_node);
int j2_dispatch_simple(struct j2_vm *vm, const char *type, size_t target_node);
int j2_dispatch_event_obj(struct j2_vm *vm, const char *type,
                          size_t target_node, struct j2_obj *ev);
size_t j2_edit_host(const struct j2_vm *vm, size_t node);
void j2_edit_focus(struct j2_vm *vm, size_t node);
int j2_edit_text(struct j2_vm *vm, const char *text, size_t len, int backspace);
int j2_edit_key(struct j2_vm *vm, const char *key);
const struct capy_js_canvas *j2_get_canvas(const struct j2_vm *vm,
                                           size_t dom_node);
int j2_take_redirect(struct j2_vm *vm, char *out_url, size_t out_cap);
int j2_take_pending_script(struct j2_vm *vm, char *out_url, size_t out_cap,
                           size_t *out_node);
int j2_take_media_dirty(struct j2_vm *vm);
const struct j2_mse_slot *j2_get_mse_slot(const struct j2_vm *vm,
                                          const char *blob_url);
void j2_queue_pending_script(struct j2_vm *vm, const char *url, size_t ulen,
                             size_t dom_node);
void j2_notify_mutation(struct j2_vm *vm, size_t target_node);
void j2_drain_microtasks(struct j2_vm *vm);
void j2_gc(struct j2_vm *vm);
void j2_gc_safepoint(struct j2_vm *vm);

/* P15b-2g / P17b additive APIs. */
void j2_set_stylesheet(struct j2_vm *vm, const struct capy_style_sheet *sheet,
                       struct capy_style_tree *tree);
void j2_request_abort(struct j2_vm *vm);
int j2_edit_undo(struct j2_vm *vm);
int j2_edit_redo(struct j2_vm *vm);
size_t j2_edit_get_utf16_offset(const struct j2_vm *vm);
int j2_edit_set_utf16_offset(struct j2_vm *vm, size_t utf16_off);
struct j2_val j2_dynamic_import(struct j2_vm *vm, struct j2_val spec_val);
struct j2_val j2_worker_ctor(struct j2_vm *vm, const struct j2_val *args,
                             size_t argc);
struct j2_val j2_worker_call_method(struct j2_vm *vm, struct j2_obj *o,
                                    const char *m, size_t mlen,
                                    const struct j2_val *args, size_t argc);
void j2_worker_pump(struct j2_vm *vm);
void j2_worker_gc_mark(struct j2_vm *vm, void (*mark_val)(struct j2_val));
void j2_worker_destroy_all(struct j2_vm *vm);
void j2_edit_history_destroy(struct j2_vm *vm);
void j2_mod_graph_destroy(struct j2_vm *vm);

/* Wave 6b additive: cross-origin iframe/window messaging helpers. */
int j2_dispatch_message_event(struct j2_vm *vm, size_t source_iframe_node_id,
                              const char *origin, const char *data_json,
                              size_t data_len);
int j2_dispatch_iframe_load(struct j2_vm *vm, size_t iframe_node_id);

/* Internal P17b editing helpers (capy_js2_edit.c). */
size_t j2_utf8_to_utf16_off(const char *s, size_t byte_len, size_t byte_off);
size_t j2_utf16_to_utf8_off(const char *s, size_t byte_len, size_t utf16_off);
size_t j2_utf16_len(const char *s, size_t byte_len);
int j2_edit_text_ex(struct j2_vm *vm, const char *text, size_t len,
                    int backspace, const char *input_type, int record_undo);
int j2_edit_shift_arrow(struct j2_vm *vm, int right);
void j2_range_init_obj(struct j2_vm *vm, struct j2_obj *rng);
int j2_range_call_method(struct j2_vm *vm, struct j2_obj *o,
                         const char *m, size_t mlen,
                         const struct j2_val *args, size_t argc,
                         struct j2_val *out);
int j2_sel_call_method(struct j2_vm *vm, struct j2_obj *o,
                       const char *m, size_t mlen,
                       const struct j2_val *args, size_t argc,
                       struct j2_val *out);
struct j2_val j2_sel_get_prop(struct j2_vm *vm, struct j2_obj *o,
                              const char *k, size_t klen);
struct j2_val j2_range_get_prop(struct j2_vm *vm, struct j2_obj *o,
                                const char *k, size_t klen);

/* ---- Internal Heap / Math / Conversions (capy_js2_heap.c) --------------- */

void *j2_raw_alloc(struct j2_vm *vm, size_t size);
void j2_raw_free(struct j2_vm *vm, void *p, size_t size);
struct j2_str *j2_str_new(struct j2_vm *vm, const char *s, size_t len);
struct j2_str *j2_str_c(struct j2_vm *vm, const char *s);
struct j2_str *j2_str_cat(struct j2_vm *vm, const struct j2_str *a,
                          const struct j2_str *b);
struct j2_obj *j2_obj_new(struct j2_vm *vm, struct j2_obj *proto);
struct j2_arr *j2_arr_new(struct j2_vm *vm, size_t cap);
struct j2_env *j2_env_new(struct j2_vm *vm, struct j2_env *parent);
struct j2_fn *j2_fn_new(struct j2_vm *vm);
struct j2_promise *j2_promise_new(struct j2_vm *vm);
struct j2_regex *j2_regex_new(struct j2_vm *vm, const char *pat, size_t plen,
                              const char *flags, size_t flen);
struct j2_map *j2_map_new(struct j2_vm *vm, int is_set);
struct j2_typed *j2_typed_new(struct j2_vm *vm, int elem_kind, size_t len);

struct j2_val j2_v_undef(void);
struct j2_val j2_v_null(void);
struct j2_val j2_v_bool(int b);
struct j2_val j2_v_num(double n);
struct j2_val j2_v_str(struct j2_str *s);
struct j2_val j2_v_obj(struct j2_obj *o);
struct j2_val j2_v_arr(struct j2_arr *a);
struct j2_val j2_v_fn(struct j2_fn *f);
struct j2_val j2_v_nat(uint16_t id, uint16_t aux, size_t node);

int j2_to_bool(struct j2_val v);
double j2_to_num(struct j2_val v);
struct j2_str *j2_to_str(struct j2_vm *vm, struct j2_val v);
int j2_strict_eq(struct j2_val a, struct j2_val b);
int j2_loose_eq(struct j2_val a, struct j2_val b);

void j2_obj_set(struct j2_vm *vm, struct j2_obj *o, const char *k, size_t klen,
                struct j2_val v);
void j2_obj_set_c(struct j2_vm *vm, struct j2_obj *o, const char *k,
                  struct j2_val v);
int j2_obj_get_raw(struct j2_obj *o, const char *k, size_t klen,
                   struct j2_val *out, struct j2_prop **prop_out);
struct j2_val j2_obj_get(struct j2_vm *vm, struct j2_obj *o, const char *k,
                         size_t klen);
void j2_obj_del(struct j2_obj *o, const char *k, size_t klen);
void j2_arr_push(struct j2_vm *vm, struct j2_arr *a, struct j2_val v);
struct j2_val j2_arr_get(const struct j2_arr *a, size_t i);
void j2_arr_set(struct j2_vm *vm, struct j2_arr *a, size_t i, struct j2_val v);

void j2_env_def(struct j2_vm *vm, struct j2_env *env, const char *name,
                size_t nlen, struct j2_val v, int is_const);
int j2_env_assign(struct j2_vm *vm, struct j2_env *env, const char *name,
                  size_t nlen, struct j2_val v);
int j2_env_get(struct j2_env *env, const char *name, size_t nlen,
               struct j2_val *out);

void j2_throw(struct j2_vm *vm, struct j2_val v);
void j2_throw_err(struct j2_vm *vm, const char *type, const char *msg);
void j2_console_append(struct j2_vm *vm, const char *s, size_t len);
size_t j2_cstr_len(const char *s);
int j2_str_eq_c(const struct j2_str *s, const char *lit);
int j2_mem_eq_ci(const char *a, size_t alen, const char *b);
const char *j2_find_sub(const char *hay, size_t hlen, const char *needle,
                        size_t nlen);
int j2_parse_num(const char *s, size_t len, double *out);
size_t j2_fmt_num(double v, char *out, size_t cap);

/* Freestanding Math helpers */
int j2_isnan(double x);
int j2_isinf(double x);
double j2_abs(double x);
double j2_floor(double x);
double j2_ceil(double x);
double j2_round(double x);
double j2_fmod(double x, double y);
double j2_sqrt(double x);
double j2_sin(double x);
double j2_cos(double x);
double j2_exp(double x);
double j2_log(double x);
double j2_pow(double b, double e);
double j2_rand(struct j2_vm *vm);

/* ---- RegExp (capy_js2_regex.c) ------------------------------------------ */
int j2_re_match(const struct j2_regex *re, const char *s, size_t slen,
                size_t start_pos, size_t *m_start, size_t *m_end,
                size_t cap_s[10], size_t cap_e[10], int *ncap);

/* ---- Evaluator (capy_js2_eval.c) ---------------------------------------- */
struct j2_val j2_call(struct j2_vm *vm, struct j2_val fn, struct j2_val this_v,
                      const struct j2_val *args, size_t argc);
struct j2_val j2_construct(struct j2_vm *vm, struct j2_val ctor,
                           const struct j2_val *args, size_t argc);
struct j2_val j2_get_prop(struct j2_vm *vm, struct j2_val obj, const char *k,
                          size_t klen);
void j2_set_prop(struct j2_vm *vm, struct j2_val obj, const char *k,
                 size_t klen, struct j2_val val);
struct j2_val j2_call_method(struct j2_vm *vm, struct j2_val obj,
                             const char *k, size_t klen,
                             const struct j2_val *args, size_t argc);
int j2_eval_slice(struct j2_vm *vm, const char *src, size_t len,
                  struct j2_val *out);
void j2_register_globals(struct j2_vm *vm);

/* ---- Stdlib (capy_js2_stdlib.c) ----------------------------------------- */
void j2_promise_resolve(struct j2_vm *vm, struct j2_promise *p,
                        struct j2_val v);
void j2_promise_reject(struct j2_vm *vm, struct j2_promise *p, struct j2_val v);
struct j2_promise *j2_promise_then(struct j2_vm *vm, struct j2_promise *p,
                                   struct j2_val on_f, struct j2_val on_r);
struct j2_val j2_json_parse(struct j2_vm *vm, const char *s, size_t len);
struct j2_str *j2_json_stringify(struct j2_vm *vm, struct j2_val v, int depth);
void j2_stdlib_register_globals(struct j2_vm *vm);
void j2_stdlib_mirror_window(struct j2_vm *vm);
struct j2_val j2_stdlib_call_nat(struct j2_vm *vm, uint16_t id, uint16_t aux,
                                 struct j2_val this_v,
                                 const struct j2_val *args, size_t argc);
struct j2_val j2_stdlib_call_arr(struct j2_vm *vm, struct j2_arr *a,
                                 const char *m, size_t mlen,
                                 const struct j2_val *args, size_t argc);
struct j2_val j2_stdlib_call_str(struct j2_vm *vm, struct j2_str *s,
                                 const char *m, size_t mlen,
                                 const struct j2_val *args, size_t argc);
struct j2_val j2_stdlib_call_num(struct j2_vm *vm, double num,
                                 const char *m, size_t mlen,
                                 const struct j2_val *args, size_t argc);
struct j2_val j2_stdlib_call_obj(struct j2_vm *vm, struct j2_obj *o,
                                 const char *m, size_t mlen,
                                 const struct j2_val *args, size_t argc);
struct j2_val j2_stdlib_call_re(struct j2_vm *vm, struct j2_regex *re,
                                const char *m, size_t mlen,
                                const struct j2_val *args, size_t argc);
struct j2_val j2_stdlib_call_map(struct j2_vm *vm, struct j2_map *mp,
                                 const char *m, size_t mlen,
                                 const struct j2_val *args, size_t argc);
struct j2_val j2_stdlib_call_promise(struct j2_vm *vm, struct j2_promise *p,
                                     const char *m, size_t mlen,
                                     const struct j2_val *args, size_t argc);
struct j2_val j2_stdlib_call_typed(struct j2_vm *vm, struct j2_typed *t,
                                   const char *m, size_t mlen,
                                   const struct j2_val *args, size_t argc);
void j2_stdlib_register_extra(struct j2_vm *vm, struct j2_obj *obj_ns,
                              struct j2_obj *prom_ns);
struct j2_val j2_stdlib_call_extra_nat(struct j2_vm *vm, uint16_t id,
                                       uint16_t aux, const struct j2_val *args,
                                       size_t argc);
void j2_stdlib_register_es(struct j2_vm *vm, struct j2_obj *obj_ns,
                           struct j2_obj *prom_ns);
struct j2_val j2_stdlib_call_es_nat(struct j2_vm *vm, uint16_t id,
                                    uint16_t aux, const struct j2_val *args,
                                    size_t argc);
struct j2_val j2_stdlib_call_arr_es(struct j2_vm *vm, struct j2_arr *a,
                                    const char *m, size_t mlen,
                                    const struct j2_val *args, size_t argc,
                                    int *handled);
struct j2_val j2_dom_call_child_es(struct j2_vm *vm, struct j2_obj *o,
                                   const char *m, size_t mlen,
                                   const struct j2_val *args, size_t argc,
                                   int *handled);
struct j2_val j2_et_call_es(struct j2_vm *vm, struct j2_obj *o,
                            const char *m, size_t mlen,
                            const struct j2_val *args, size_t argc,
                            int *handled);
struct j2_val j2_stdlib_es_get_prop(struct j2_vm *vm, struct j2_val obj,
                                    const char *k, size_t klen);
struct j2_val j2_stdlib_es_call_nat(struct j2_vm *vm, uint16_t id,
                                    uint16_t aux, size_t node,
                                    struct j2_val this_v,
                                    const struct j2_val *args, size_t argc,
                                    int *handled);
struct j2_val j2_stdlib_es_call_method(struct j2_vm *vm, struct j2_val obj,
                                       const char *k, size_t klen,
                                       const struct j2_val *args, size_t argc,
                                       int *handled);
struct j2_val j2_stdlib_es_call_bound_fn(struct j2_vm *vm, struct j2_fn *f,
                                         struct j2_val this_v,
                                         const struct j2_val *args,
                                         size_t argc);
void j2_mtask_push(struct j2_vm *vm, struct j2_val fn, struct j2_val arg);

/* ---- DOM & Web APIs (capy_js2_dom.c / capy_js2_webapi.c) ---------------- */
void j2_dom_init_globals(struct j2_vm *vm);
void j2_webapi_init_globals(struct j2_vm *vm);
struct j2_val j2_dom_wrap_elem(struct j2_vm *vm, size_t dom_node);
struct j2_val j2_dom_get_prop(struct j2_vm *vm, struct j2_obj *o, const char *k,
                              size_t klen);
void j2_dom_set_prop(struct j2_vm *vm, struct j2_obj *o, const char *k,
                     size_t klen, struct j2_val val);
struct j2_val j2_dom_call_method(struct j2_vm *vm, struct j2_obj *o,
                                 const char *m, size_t mlen,
                                 const struct j2_val *args, size_t argc);
struct j2_val j2_webapi_get_prop(struct j2_vm *vm, struct j2_obj *o,
                                 const char *k, size_t klen);
int j2_webapi_set_prop(struct j2_vm *vm, struct j2_obj *o, const char *k,
                       size_t klen, struct j2_val val);
struct j2_val j2_webapi_call_method(struct j2_vm *vm, struct j2_obj *o,
                                    const char *m, size_t mlen,
                                    const struct j2_val *args, size_t argc);
struct j2_val j2_webapi_call_nat(struct j2_vm *vm, uint16_t id, uint16_t aux,
                                 size_t node, const struct j2_val *args,
                                 size_t argc);
struct j2_val j2_dom_call_nat(struct j2_vm *vm, uint16_t id, uint16_t aux,
                              size_t node, const struct j2_val *args,
                              size_t argc);

/* Native function IDs */
enum j2_nat_id {
  J2N_NONE = 0,
  J2N_PARSE_INT, J2N_PARSE_FLOAT, J2N_IS_NAN, J2N_IS_FINITE,
  J2N_NUMBER, J2N_STRING, J2N_BOOLEAN,
  J2N_ENCODE_URI, J2N_DECODE_URI, J2N_BTOA, J2N_ATOB,
  J2N_JSON_PARSE, J2N_JSON_STRINGIFY,
  J2N_OBJ_KEYS, J2N_OBJ_VALUES, J2N_OBJ_ENTRIES, J2N_OBJ_ASSIGN,
  J2N_OBJ_CREATE, J2N_OBJ_FREEZE, J2N_OBJ_HAS_OWN, J2N_OBJ_FROM_ENTRIES,
  J2N_OBJ_DEF_PROP, J2N_OBJ_GET_OWN_NAMES, J2N_OBJ_GET_PROTO, J2N_OBJ_IS,
  J2N_OBJ_DEF_PROPS, J2N_OBJ_GET_OWN_DESC, J2N_OBJ_SET_PROTO,
  J2N_ARR_IS_ARRAY, J2N_ARR_FROM,
  J2N_STR_FROM_CHAR,
  J2N_MATH_FN, J2N_DATE_NOW, J2N_DATE_CTOR,
  J2N_PROMISE_CTOR, J2N_PROMISE_RESOLVE, J2N_PROMISE_REJECT,
  J2N_PROMISE_ALL, J2N_PROMISE_RACE, J2N_PROMISE_ALL_SETTLED, J2N_PROMISE_ANY,
  J2N_QUEUE_MICROTASK, J2N_SYMBOL_CTOR, J2N_WEAKMAP_CTOR, J2N_WEAKSET_CTOR,
  J2N_ARRAYBUF_CTOR, J2N_DATAVIEW_CTOR, J2N_TEXTENC_CTOR, J2N_TEXTDEC_CTOR,
  J2N_PROMISE_RESOLVE_CB, J2N_PROMISE_REJECT_CB,
  J2N_ERROR_CTOR, J2N_MAP_CTOR, J2N_SET_CTOR, J2N_REGEXP_CTOR,
  J2N_TYPED_CTOR,
  J2N_FETCH, J2N_XHR_CTOR, J2N_URL_CTOR,
  J2N_SET_TIMEOUT, J2N_CLEAR_TIMEOUT, J2N_SET_INTERVAL, J2N_CLEAR_INTERVAL,
  J2N_RAF, J2N_CANCEL_RAF,
  J2N_RESP_TEXT, J2N_RESP_JSON, J2N_RESP_ARRAYBUF,
  J2N_EV_PREVENT, J2N_EV_STOP,
  J2N_CONSOLE_LOG,
  J2N_HIST_PUSH, J2N_HIST_REPLACE, J2N_HIST_BACK, J2N_HIST_FWD,
  J2N_FN_CALL, J2N_FN_APPLY, J2N_FN_BIND,
  J2N_DOM_GET_CONTEXT, J2N_DOM_ADD_LISTENER, J2N_DOM_QS, J2N_DOM_QSA,
  J2N_DOM_GET_BY_ID,
  J2N_EVENT_CTOR, J2N_CUSTOM_EVENT_CTOR, J2N_EVENT_TARGET_CTOR,
  J2N_HEADERS_CTOR, J2N_USP_CTOR, J2N_DOM_PARSER_CTOR,
  J2N_DOM_PARSER_QS, J2N_DOM_PARSER_GEBI,
  J2N_MUT_OBS_CTOR, J2N_RESIZE_OBS_CTOR, J2N_INTER_OBS_CTOR,
  J2N_MEDIA_SOURCE_CTOR, J2N_MS_IS_SUPPORTED,
  J2N_URL_CREATE_OBJ, J2N_URL_REVOKE_OBJ,
  J2N_GET_COMPUTED_STYLE, J2N_GET_SELECTION, J2N_CREATE_RANGE,
  J2N_DOM_EXEC_CMD, J2N_CLIP_READ, J2N_CLIP_WRITE,
  J2N_WORKER_CTOR, J2N_WORKER_PUMP,
  J2N_ABORT_CTRL_CTOR, J2N_DOM_EXC_CTOR, J2N_PERF_NOW, J2N_HTML_ELEM_CTOR,
  J2N_MSE_EMIT_EV,
  J2N_POST_MESSAGE,
  J2N_PROTO_METHOD, J2N_FN_PROTO_CALL, J2N_FN_PROTO_APPLY, J2N_FN_PROTO_BIND,
  J2N_FUNC_CTOR
};

/* Wave 2 helpers (capy_js2_webapi.c / capy_js2_dom_call.c). */
struct j2_val j2_make_dom_exception(struct j2_vm *vm, const char *msg,
                                    const char *name);
int j2_signal_is_aborted(struct j2_val sig_v);
int j2_signal_aborted_cb(void *sig_ctx);
void j2_headers_parse_raw(struct j2_vm *vm, struct j2_obj *hdr,
                          const char *raw);
void j2_headers_serialize(struct j2_vm *vm, struct j2_obj *ho,
                          char *out, size_t cap, const char **out_ct);
struct j2_val j2_crypto_digest(struct j2_vm *vm, const struct j2_val *args,
                               size_t argc);

#endif /* CAPY_JS2_H */
