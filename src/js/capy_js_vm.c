#include "capy_js_internal.h"

int capy_js_fail(struct capy_js_vm *vm, int err) {
  if (vm->error == CAPY_JS_OK) vm->error = err;
  return vm->error;
}

int capy_js_charge_step(struct capy_js_vm *vm) {
  uint32_t max_steps = vm->policy->budget.max_steps;
  if (max_steps == 0) max_steps = CAPY_JS_DEFAULT_MAX_STEPS;
  if (vm->error != CAPY_JS_OK) return vm->error;
  if (vm->report->steps_used >= max_steps) {
    return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_STEPS);
  }
  vm->report->steps_used++;
  return CAPY_JS_OK;
}

int capy_js_alloc_string(struct capy_js_vm *vm, const char *bytes, size_t len,
                         struct capy_js_val *out) {
  size_t i;
  if (len > vm->max_str_bytes ||
      vm->str_used > vm->max_str_bytes - len ||
      vm->str_used + len > CAPY_JS_STR_ARENA_CAP) {
    return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
  }
  out->kind = VAL_STRING;
  out->num = 0;
  out->off = vm->str_used;
  out->len = len;
  out->node_idx = CAPY_DOM_NONE;
  for (i = 0; i < len; i++) {
    vm->strings[vm->str_used + i] = bytes[i];
  }
  vm->str_used += len;
  vm->report->string_bytes_used = vm->str_used;
  return CAPY_JS_OK;
}

const char *capy_js_val_bytes(const struct capy_js_vm *vm,
                              const struct capy_js_val *v, size_t *len_out) {
  if (!v || v->kind != VAL_STRING || v->off > vm->str_used ||
      v->len > vm->str_used - v->off) {
    *len_out = 0;
    return "";
  }
  *len_out = v->len;
  return vm->strings + v->off;
}

int capy_js_to_bool(const struct capy_js_val *v) {
  if (!v) return 0;
  switch (v->kind) {
    case VAL_UNDEFINED:
    case VAL_NULL: return 0;
    case VAL_BOOL:
    case VAL_INT: return v->num != 0;
    case VAL_STRING: return v->len != 0;
    case VAL_DOCUMENT:
    case VAL_CONSOLE:
    case VAL_ELEMENT: return 1;
  }
  return 0;
}

static size_t format_i64(int64_t val, char *buf, size_t cap) {
  char rev[24];
  size_t r = 0;
  size_t w = 0;
  uint64_t mag;
  int neg = 0;
  if (cap == 0) return 0;
  if (val < 0) {
    neg = 1;
    mag = (uint64_t)(-(val + 1)) + 1ULL;
  } else {
    mag = (uint64_t)val;
  }
  if (mag == 0) {
    rev[r++] = '0';
  } else {
    while (mag > 0 && r < sizeof(rev)) {
      rev[r++] = (char)('0' + (mag % 10ULL));
      mag /= 10ULL;
    }
  }
  if (neg && w < cap) buf[w++] = '-';
  while (r > 0 && w < cap) buf[w++] = rev[--r];
  return w;
}

int capy_js_to_string(struct capy_js_vm *vm, const struct capy_js_val *v,
                      struct capy_js_val *out) {
  char num[32];
  size_t n;
  switch (v->kind) {
    case VAL_STRING:
      *out = *v;
      return CAPY_JS_OK;
    case VAL_INT:
      n = format_i64(v->num, num, sizeof(num));
      return capy_js_alloc_string(vm, num, n, out);
    case VAL_BOOL:
      return v->num ? capy_js_alloc_string(vm, "true", 4u, out)
                    : capy_js_alloc_string(vm, "false", 5u, out);
    case VAL_NULL:
      return capy_js_alloc_string(vm, "null", 4u, out);
    case VAL_UNDEFINED:
      return capy_js_alloc_string(vm, "undefined", 9u, out);
    case VAL_DOCUMENT:
      return capy_js_alloc_string(vm, "[object Document]", 17u, out);
    case VAL_CONSOLE:
      return capy_js_alloc_string(vm, "[object Console]", 16u, out);
    case VAL_ELEMENT:
      return capy_js_alloc_string(vm, "[object Element]", 16u, out);
  }
  return capy_js_alloc_string(vm, "", 0u, out);
}

static void report_reset(struct capy_js_report *r,
                         const struct capy_js_policy *p) {
  size_t i;
  uint8_t *raw = (uint8_t *)r;
  for (i = 0; i < sizeof(*r); i++) raw[i] = 0;
  r->bridge_abi_version = p ? p->bridge_abi_version : 0u;
  r->status = CAPY_JS_OK;
}

void capy_js_policy_init_default(struct capy_js_policy *policy) {
  if (!policy) return;
  policy->bridge_abi_version = CAPY_JS_DOM_BRIDGE_ABI_VERSION;
  policy->enabled = 1;
  policy->capabilities = CAPY_JS_CAP_SAFE_DOM_DEFAULT;
  policy->budget.max_steps = CAPY_JS_DEFAULT_MAX_STEPS;
  policy->budget.max_call_depth = CAPY_JS_DEFAULT_MAX_CALL_DEPTH;
  policy->budget.max_dom_mutations = CAPY_JS_DEFAULT_MAX_DOM_MUTATIONS;
  policy->budget.max_string_bytes = CAPY_JS_DEFAULT_MAX_STRING_BYTES;
  policy->budget.max_scripts = CAPY_JS_DEFAULT_MAX_SCRIPTS;
}

void capy_js_policy_init_disabled(struct capy_js_policy *policy) {
  if (!policy) return;
  policy->bridge_abi_version = CAPY_JS_DOM_BRIDGE_ABI_VERSION;
  policy->enabled = 0;
  policy->capabilities = CAPY_JS_CAP_NONE;
  policy->budget.max_steps = 0u;
  policy->budget.max_call_depth = 0u;
  policy->budget.max_dom_mutations = 0u;
  policy->budget.max_string_bytes = 0u;
  policy->budget.max_scripts = 0u;
}

const char *capy_js_status_name(int status) {
  switch (status) {
    case CAPY_JS_OK: return "OK";
    case CAPY_JS_ERR_INVALID: return "INVALID";
    case CAPY_JS_ERR_ABI_MISMATCH: return "ABI_MISMATCH";
    case CAPY_JS_ERR_DISABLED: return "DISABLED";
    case CAPY_JS_ERR_SYNTAX: return "SYNTAX";
    case CAPY_JS_ERR_BUDGET_STEPS: return "BUDGET_STEPS";
    case CAPY_JS_ERR_BUDGET_DEPTH: return "BUDGET_DEPTH";
    case CAPY_JS_ERR_BUDGET_MEMORY: return "BUDGET_MEMORY";
    case CAPY_JS_ERR_BUDGET_MUTATIONS: return "BUDGET_MUTATIONS";
    case CAPY_JS_ERR_SANDBOX: return "SANDBOX";
    case CAPY_JS_ERR_CAPABILITY: return "CAPABILITY";
    case CAPY_JS_ERR_RUNTIME: return "RUNTIME";
    default: return "UNKNOWN";
  }
}

int capy_js_eval_with_report(struct capy_dom_doc *doc, const char *script,
                             size_t script_len,
                             const struct capy_js_policy *policy,
                             struct capy_js_report *report);

int capy_js_run_page_scripts(struct capy_dom_doc *doc,
                             const struct capy_js_policy *policy,
                             struct capy_js_report *report) {
  struct capy_js_report local_report;
  struct capy_js_report *out = report ? report : &local_report;
  uint32_t max_scripts;
  size_t i;
  int first_err = CAPY_JS_OK;

  report_reset(out, policy);
  if (!doc || !policy) {
    out->status = CAPY_JS_ERR_INVALID;
    return out->status;
  }
  if (policy->bridge_abi_version != CAPY_JS_DOM_BRIDGE_ABI_VERSION) {
    out->status = CAPY_JS_ERR_ABI_MISMATCH;
    return out->status;
  }
  if (!policy->enabled) {
    out->status = CAPY_JS_ERR_DISABLED;
    return out->status;
  }

  max_scripts = policy->budget.max_scripts;
  if (max_scripts == 0) max_scripts = CAPY_JS_DEFAULT_MAX_SCRIPTS;

  for (i = 0; i < doc->node_count; i++) {
    const struct capy_dom_node *n = &doc->nodes[i];
    size_t child;
    size_t dummy_off = 0, dummy_len = 0;
    if (n->type != CAPY_DOM_ELEMENT || !capy_js_str_eq(n->name, "script")) {
      continue;
    }
    out->scripts_found++;
    /* Never fetch or run external <script src="..."> inside the core. */
    if (capy_dom_find_attr(doc, n, "src", &dummy_off, &dummy_len)) {
      continue;
    }
    if (out->scripts_executed >= max_scripts) {
      if (first_err == CAPY_JS_OK) first_err = CAPY_JS_ERR_BUDGET_STEPS;
      break;
    }
    child = n->first_child;
    while (child != CAPY_DOM_NONE && child < doc->node_count) {
      const struct capy_dom_node *cn = &doc->nodes[child];
      if (cn->type == CAPY_DOM_TEXT && cn->text_len > 0 &&
          cn->text_off <= doc->string_len &&
          cn->text_len <= doc->string_len - cn->text_off) {
        int rc = capy_js_eval_with_report(
            doc, doc->strings + cn->text_off, cn->text_len, policy, out);
        out->scripts_executed++;
        if (rc != CAPY_JS_OK) {
          out->scripts_failed++;
          if (first_err == CAPY_JS_OK) first_err = rc;
          if (rc == CAPY_JS_ERR_BUDGET_STEPS ||
              rc == CAPY_JS_ERR_BUDGET_MEMORY ||
              rc == CAPY_JS_ERR_BUDGET_MUTATIONS) {
            out->status = first_err;
            return out->status;
          }
        }
      }
      child = cn->next_sibling;
    }
  }
  out->status = first_err;
  return out->status;
}
