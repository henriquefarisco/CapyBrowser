#ifndef CAPY_JS_H
#define CAPY_JS_H

/*
 * CapyJS: freestanding, allocation-free, zero-syscall sandboxed JavaScript
 * engine (Etapa 12).
 *
 * Execution never accesses OS syscalls, host libc allocation, sockets, files,
 * timers, or environment state. Every DOM read/write passes through the
 * versioned `capy-js-dom-bridge` ABI (`CAPY_JS_DOM_BRIDGE_ABI_VERSION`) gated
 * by caller capability flags and deterministic execution budgets.
 */

#include <stddef.h>
#include <stdint.h>

#include "dom.h"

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
  CAPY_JS_CAP_MEDIA_CTRL = (1u << 9)
};

#define CAPY_JS_CAP_SAFE_DOM_DEFAULT                                          \
  (CAPY_JS_CAP_READ_TITLE | CAPY_JS_CAP_WRITE_TITLE | CAPY_JS_CAP_GET_BY_ID | \
   CAPY_JS_CAP_READ_TEXT | CAPY_JS_CAP_WRITE_TEXT | CAPY_JS_CAP_READ_ATTR |   \
   CAPY_JS_CAP_WRITE_ATTR | CAPY_JS_CAP_CONSOLE_LOG |                         \
   CAPY_JS_CAP_CREATE_ELEM | CAPY_JS_CAP_MEDIA_CTRL)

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

void capy_js_policy_init_default(struct capy_js_policy *policy);
void capy_js_policy_init_disabled(struct capy_js_policy *policy);

/* Evaluate a single script against `doc` under `policy`. Fail-closed. */
int capy_js_eval(struct capy_dom_doc *doc, const char *script,
                 size_t script_len, const struct capy_js_policy *policy,
                 struct capy_js_report *report);

/* Execute inline <script> elements in `doc` under shared `policy` budget.
 * External <script src="..."> elements are never fetched or executed. */
int capy_js_run_page_scripts(struct capy_dom_doc *doc,
                             const struct capy_js_policy *policy,
                             struct capy_js_report *report);

const char *capy_js_status_name(int status);

#endif /* CAPY_JS_H */
