#ifndef CAPY_JS_H
#define CAPY_JS_H

/*
 * CapyJS: freestanding, allocation-free, zero-syscall sandboxed JavaScript
 * engine (Etapa 12 + persistent live runtime & Canvas 2D extensions).
 *
 * Execution never accesses OS syscalls, host libc allocation, sockets, files,
 * timers, or environment state. Every DOM/Canvas/event/navigation operation
 * passes through the versioned `capy-js-dom-bridge` ABI gated by caller
 * capability flags and deterministic execution budgets.
 */

#include <stddef.h>
#include <stdint.h>

#include "dom.h"

#ifndef CAPY_URL_MAX_LEN
#define CAPY_URL_MAX_LEN 2048u
#endif

#define CAPY_JS_DOM_BRIDGE_ABI_VERSION 1u

#define CAPY_JS_DEFAULT_MAX_STEPS 4096u
#define CAPY_JS_DEFAULT_MAX_CALL_DEPTH 16u
#define CAPY_JS_DEFAULT_MAX_DOM_MUTATIONS 64u
#define CAPY_JS_DEFAULT_MAX_STRING_BYTES 8192u
#define CAPY_JS_DEFAULT_MAX_SCRIPTS 16u
#define CAPY_JS_CONSOLE_MAX 512u

/* Capability bitmask controlling what scripts may access via the bridge. */
enum capy_js_capability {
  CAPY_JS_CAP_NONE = 0u,
  CAPY_JS_CAP_READ_TITLE = (1u << 0),
  CAPY_JS_CAP_WRITE_TITLE = (1u << 1),
  CAPY_JS_CAP_GET_BY_ID = (1u << 2),
  CAPY_JS_CAP_READ_TEXT = (1u << 3),
  CAPY_JS_CAP_WRITE_TEXT = (1u << 4),
  CAPY_JS_CAP_READ_ATTR = (1u << 5),
  CAPY_JS_CAP_WRITE_ATTR = (1u << 6),
  CAPY_JS_CAP_CONSOLE_LOG = (1u << 7),
  CAPY_JS_CAP_CREATE_ELEM = (1u << 8),
  CAPY_JS_CAP_MEDIA_CTRL = (1u << 9),
  /* Additive capabilities for interactive pages, canvas games, and navigation. */
  CAPY_JS_CAP_CANVAS = (1u << 10),
  CAPY_JS_CAP_RUNTIME_EVENTS = (1u << 11),
  CAPY_JS_CAP_NAVIGATE = (1u << 12)
};

#define CAPY_JS_CAP_SAFE_DOM_DEFAULT                                          \
  (CAPY_JS_CAP_READ_TITLE | CAPY_JS_CAP_WRITE_TITLE | CAPY_JS_CAP_GET_BY_ID | \
   CAPY_JS_CAP_READ_TEXT | CAPY_JS_CAP_WRITE_TEXT | CAPY_JS_CAP_READ_ATTR |   \
   CAPY_JS_CAP_WRITE_ATTR | CAPY_JS_CAP_CONSOLE_LOG |                         \
   CAPY_JS_CAP_CREATE_ELEM | CAPY_JS_CAP_MEDIA_CTRL)

#define CAPY_JS_CAP_INTERACTIVE_DEFAULT                                       \
  (CAPY_JS_CAP_SAFE_DOM_DEFAULT | CAPY_JS_CAP_CANVAS |                        \
   CAPY_JS_CAP_RUNTIME_EVENTS | CAPY_JS_CAP_NAVIGATE)

enum capy_js_status {
  CAPY_JS_OK = 0,
  CAPY_JS_ERR_INVALID = -1,
  CAPY_JS_ERR_ABI_MISMATCH = -2,
  CAPY_JS_ERR_DISABLED = -3,
  CAPY_JS_ERR_SYNTAX = -4,
  CAPY_JS_ERR_BUDGET_STEPS = -5,
  CAPY_JS_ERR_BUDGET_DEPTH = -6,
  CAPY_JS_ERR_BUDGET_MEMORY = -7,
  CAPY_JS_ERR_BUDGET_MUTATIONS = -8,
  CAPY_JS_ERR_SANDBOX = -9,
  CAPY_JS_ERR_CAPABILITY = -10,
  CAPY_JS_ERR_RUNTIME = -11
};

struct capy_js_budget {
  uint32_t max_steps;
  uint32_t max_call_depth;
  uint32_t max_dom_mutations;
  uint32_t max_string_bytes;
  uint32_t max_scripts;
};

struct capy_js_policy {
  uint32_t bridge_abi_version;
  int enabled;
  uint32_t capabilities;
  struct capy_js_budget budget;
};

struct capy_js_report {
  int status;
  uint32_t bridge_abi_version;
  uint32_t scripts_found;
  uint32_t scripts_executed;
  uint32_t scripts_failed;
  uint32_t steps_used;
  uint32_t max_depth_reached;
  uint32_t dom_mutations;
  uint32_t sandbox_violations;
  uint32_t capability_denials;
  size_t string_bytes_used;
  size_t console_len;
  char console_log[CAPY_JS_CONSOLE_MAX];
  uint32_t media_play_requests;
  uint32_t media_pause_requests;
};

/* ---- Canvas 2D & Persistent Live Runtime storage (caller-owned) ---------- */

#define CAPY_JS_MAX_CANVASES 2u
#define CAPY_JS_CANVAS_MAX_W 480u
#define CAPY_JS_CANVAS_MAX_H 320u
#define CAPY_JS_CANVAS_MAX_PATH 128u
#define CAPY_JS_CANVAS_MAX_SAVE 8u

#define CAPY_JS_IDENT_MAX 32u
#define CAPY_JS_PROP_KEY_MAX 24u
#define CAPY_JS_MAX_PARAMS 6u
#define CAPY_JS_RT_SCRIPT_CAP (64u * 1024u)
#define CAPY_JS_RT_STR_CAP (32u * 1024u)
#define CAPY_JS_RT_MAX_VARS 128u
#define CAPY_JS_RT_MAX_FUNCS 64u
#define CAPY_JS_RT_MAX_ARRAYS 48u
#define CAPY_JS_RT_ARRAY_CAP 128u
#define CAPY_JS_RT_MAX_OBJECTS 192u
#define CAPY_JS_RT_OBJ_PROPS 16u
#define CAPY_JS_RT_MAX_TIMERS 16u
#define CAPY_JS_RT_MAX_RAF 8u
#define CAPY_JS_RT_MAX_LISTENERS 24u

struct capy_js_canvas_point {
  double x;
  double y;
  int is_move;
};

struct capy_js_canvas_state {
  uint32_t fill_color;
  uint32_t stroke_color;
  double line_width;
  double tx;
  double ty;
  int font_scale;
};

struct capy_js_canvas {
  int in_use;
  size_t dom_node;
  uint32_t width;
  uint32_t height;
  int dirty;
  uint32_t fill_color;
  uint32_t stroke_color;
  double line_width;
  double tx;
  double ty;
  double sx;
  double sy;
  double rot;
  int font_scale;
  char fill_style_str[32];
  char stroke_style_str[32];
  char font_str[48];
  struct capy_js_canvas_point path[CAPY_JS_CANVAS_MAX_PATH];
  size_t path_count;
  struct capy_js_canvas_state save_stack[CAPY_JS_CANVAS_MAX_SAVE];
  size_t save_depth;
  uint32_t pixels[CAPY_JS_CANVAS_MAX_W * CAPY_JS_CANVAS_MAX_H];
};

/* Standalone Canvas 2D helpers shared with CapyJS 2.0 (zero VM dependency). */
void capy_js_canvas2d_init(struct capy_js_canvas *cv, size_t dom_node,
                           uint32_t w, uint32_t h);
void capy_js_canvas2d_set_prop(struct capy_js_canvas *cv, const char *prop,
                               size_t prop_len, const char *sval, size_t slen,
                               double nval);
double capy_js_canvas2d_measure_text(const struct capy_js_canvas *cv,
                                     const char *s, size_t len);
void capy_js_canvas2d_op(struct capy_js_canvas *cv, const char *method,
                         size_t method_len, const double *nums, size_t ncount,
                         const char *text, size_t tlen);
void capy_js_canvas2d_draw_pixels(struct capy_js_canvas *cv,
                                  const uint32_t *src, uint32_t sw, uint32_t sh,
                                  int32_t dx, int32_t dy, int32_t dw,
                                  int32_t dh);

enum capy_js_val_kind {
  CAPY_JSV_UNDEFINED = 0,
  CAPY_JSV_NULL,
  CAPY_JSV_BOOL,
  CAPY_JSV_INT,
  CAPY_JSV_FLOAT,
  CAPY_JSV_STRING,
  CAPY_JSV_ARRAY,
  CAPY_JSV_OBJECT,
  CAPY_JSV_FUNC,
  CAPY_JSV_NATIVE_FN,
  CAPY_JSV_DOCUMENT,
  CAPY_JSV_CONSOLE,
  CAPY_JSV_ELEMENT,
  CAPY_JSV_WINDOW,
  CAPY_JSV_LOCATION,
  CAPY_JSV_MATH,
  CAPY_JSV_DATE,
  CAPY_JSV_PERFORMANCE,
  CAPY_JSV_CANVAS_CTX
};

struct capy_js_val {
  enum capy_js_val_kind kind;
  union {
    int64_t i;
    double f;
    size_t idx;
    struct {
      size_t off;
      size_t len;
    } str;
  } u;
};

struct capy_js_var {
  char name[CAPY_JS_IDENT_MAX + 1u];
  uint32_t scope_depth;
  int is_const;
  struct capy_js_val val;
};

struct capy_js_func {
  char name[CAPY_JS_IDENT_MAX + 1u];
  size_t param_count;
  char params[CAPY_JS_MAX_PARAMS][CAPY_JS_IDENT_MAX + 1u];
  size_t src_off;
  size_t src_len;
  size_t body_pos;
  int is_expr_body;
};

struct capy_js_prop {
  char key[CAPY_JS_PROP_KEY_MAX];
  struct capy_js_val val;
};

struct capy_js_array_hdr {
  size_t len;
  uint8_t in_use;
  uint8_t marked;
};

struct capy_js_object_hdr {
  size_t count;
  uint8_t in_use;
  uint8_t marked;
};

struct capy_js_timer {
  uint32_t id;
  int active;
  int repeat;
  uint64_t interval_ms;
  uint64_t next_fire_ms;
  size_t func_idx;
};

struct capy_js_raf_entry {
  uint32_t id;
  int active;
  size_t func_idx;
};

struct capy_js_listener {
  int active;
  char event_type[24];
  size_t target_dom_node; /* CAPY_DOM_NONE for window/document */
  size_t func_idx;
};

/* Persistent caller-owned CapyJS live runtime (place in static/heap storage). */
struct capy_js_runtime {
  struct capy_dom_doc *doc;
  struct capy_js_policy policy;
  int initialized;
  char page_url[CAPY_URL_MAX_LEN + 1u];
  char pending_redirect[CAPY_URL_MAX_LEN + 1u];
  int has_pending_redirect;
  int dom_dirty;
  int canvas_dirty;
  uint64_t now_ms;
  uint32_t prng_seed;
  uint32_t viewport_width;
  uint32_t viewport_height;
  uint32_t next_timer_id;
  uint32_t next_raf_id;

  struct capy_js_canvas canvases[CAPY_JS_MAX_CANVASES];

  char script_buf[CAPY_JS_RT_SCRIPT_CAP];
  size_t script_used;

  char strings[CAPY_JS_RT_STR_CAP];
  size_t str_used;

  struct capy_js_var vars[CAPY_JS_RT_MAX_VARS];
  size_t var_count;
  struct capy_js_func funcs[CAPY_JS_RT_MAX_FUNCS];
  size_t func_count;

  struct capy_js_array_hdr arrays[CAPY_JS_RT_MAX_ARRAYS];
  struct capy_js_val array_elems[CAPY_JS_RT_MAX_ARRAYS][CAPY_JS_RT_ARRAY_CAP];

  struct capy_js_object_hdr objects[CAPY_JS_RT_MAX_OBJECTS];
  struct capy_js_prop obj_props[CAPY_JS_RT_MAX_OBJECTS][CAPY_JS_RT_OBJ_PROPS];

  struct capy_js_timer timers[CAPY_JS_RT_MAX_TIMERS];
  struct capy_js_raf_entry rafs[CAPY_JS_RT_MAX_RAF];
  struct capy_js_listener listeners[CAPY_JS_RT_MAX_LISTENERS];
};

/* ---- Policy & One-Shot API (100% v1 ABI compatible) ---------------------- */

void capy_js_policy_init_default(struct capy_js_policy *policy);
void capy_js_policy_init_disabled(struct capy_js_policy *policy);
void capy_js_policy_init_interactive(struct capy_js_policy *policy);

/* Evaluate a single script against `doc` under `policy`. Fail-closed. */
int capy_js_eval(struct capy_dom_doc *doc, const char *script,
                 size_t script_len, const struct capy_js_policy *policy,
                 struct capy_js_report *report);

/* Execute inline <script> elements in `doc` under shared `policy` budget.
 * External <script src="..."> elements are never fetched or executed. */
int capy_js_run_page_scripts(struct capy_dom_doc *doc,
                             const struct capy_js_policy *policy,
                             struct capy_js_report *report);

/* ---- Persistent Live Runtime API (additive) ------------------------------ */

int capy_js_runtime_init(struct capy_js_runtime *rt, struct capy_dom_doc *doc,
                         const struct capy_js_policy *policy,
                         const char *page_url);
int capy_js_runtime_run_scripts(struct capy_js_runtime *rt,
                                struct capy_js_report *report);
int capy_js_runtime_eval(struct capy_js_runtime *rt, const char *script,
                         size_t len, struct capy_js_report *report);
int capy_js_runtime_tick(struct capy_js_runtime *rt, uint64_t now_ms,
                         struct capy_js_report *report);
int capy_js_runtime_dispatch_key(struct capy_js_runtime *rt,
                                 const char *event_type, const char *key,
                                 int key_code, struct capy_js_report *report);
int capy_js_runtime_dispatch_mouse(struct capy_js_runtime *rt,
                                   const char *event_type, int x, int y,
                                   int button, size_t target_dom_node,
                                   struct capy_js_report *report);
const struct capy_js_canvas *capy_js_runtime_get_canvas(
    const struct capy_js_runtime *rt, size_t dom_node);
int capy_js_runtime_take_redirect(struct capy_js_runtime *rt, char *out_url,
                                  size_t out_cap);

const char *capy_js_status_name(int status);

#endif /* CAPY_JS_H */
