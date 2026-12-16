#include "capy_js_internal.h"

static void rt_zero_bytes(void *p, size_t n) {
  uint8_t *b = (uint8_t *)p;
  size_t i;
  for (i = 0; i < n; i++) b[i] = 0;
}

static void rt_bind_vm(struct capy_js_runtime *rt, struct capy_js_vm *vm,
                       struct capy_js_report *rep) {
  rt_zero_bytes(vm, sizeof(*vm));
  vm->doc = rt->doc;
  vm->policy = &rt->policy;
  vm->report = rep;
  vm->rt = rt;
  vm->strings = rt->strings;
  vm->str_cap = CAPY_JS_RT_STR_CAP;
  vm->str_used = rt->str_used;
  vm->max_str_bytes = rt->policy.budget.max_string_bytes;
  if (vm->max_str_bytes == 0 || vm->max_str_bytes > CAPY_JS_RT_STR_CAP) {
    vm->max_str_bytes = CAPY_JS_RT_STR_CAP;
  }
  vm->vars = rt->vars;
  vm->var_cap = CAPY_JS_RT_MAX_VARS;
  vm->var_count = rt->var_count;
  vm->funcs = rt->funcs;
  vm->func_cap = CAPY_JS_RT_MAX_FUNCS;
  vm->func_count = rt->func_count;
  vm->arrays = rt->arrays;
  vm->array_elems = &rt->array_elems[0][0];
  vm->array_cap = CAPY_JS_RT_MAX_ARRAYS;
  vm->array_elem_cap = CAPY_JS_RT_ARRAY_CAP;
  vm->objects = rt->objects;
  vm->obj_props = &rt->obj_props[0][0];
  vm->object_cap = CAPY_JS_RT_MAX_OBJECTS;
  vm->obj_prop_cap = CAPY_JS_RT_OBJ_PROPS;
  vm->prng_state = rt->prng_seed;
}

static void rt_sync_vm(struct capy_js_runtime *rt, const struct capy_js_vm *vm) {
  rt->str_used = vm->str_used;
  rt->var_count = vm->var_count;
  rt->func_count = vm->func_count;
  rt->prng_seed = vm->prng_state;
}

/* ---- Deterministic mark-and-sweep GC + in-place string compaction -------- */

static void rt_gc_mark_val(struct capy_js_runtime *rt,
                           const struct capy_js_val *v, int depth) {
  size_t i;
  if (depth > 16 || !v) return;
  if (v->kind == CAPY_JSV_ARRAY && v->u.idx < CAPY_JS_RT_MAX_ARRAYS) {
    struct capy_js_array_hdr *a = &rt->arrays[v->u.idx];
    if (!a->in_use || a->marked) return;
    a->marked = 1;
    for (i = 0; i < a->len && i < CAPY_JS_RT_ARRAY_CAP; i++) {
      rt_gc_mark_val(rt, &rt->array_elems[v->u.idx][i], depth + 1);
    }
  } else if (v->kind == CAPY_JSV_OBJECT && v->u.idx < CAPY_JS_RT_MAX_OBJECTS) {
    struct capy_js_object_hdr *o = &rt->objects[v->u.idx];
    if (!o->in_use || o->marked) return;
    o->marked = 1;
    for (i = 0; i < o->count && i < CAPY_JS_RT_OBJ_PROPS; i++) {
      rt_gc_mark_val(rt, &rt->obj_props[v->u.idx][i].val, depth + 1);
    }
  }
}

static void rt_gc_update_str_ref(struct capy_js_val *v, size_t old_off,
                                 size_t len, size_t new_off) {
  if (v->kind == CAPY_JSV_STRING && v->u.str.off == old_off &&
      v->u.str.len == len) {
    v->u.str.off = new_off;
  }
}

static void rt_gc_find_next_str(const struct capy_js_runtime *rt,
                                size_t min_floor, int *found,
                                size_t *best_off, size_t *best_len) {
  size_t i, j;
  *found = 0;
  *best_off = CAPY_JS_RT_STR_CAP;
  *best_len = 0;
  for (i = 0; i < rt->var_count; i++) {
    const struct capy_js_val *v = &rt->vars[i].val;
    if (v->kind == CAPY_JSV_STRING && v->u.str.len > 0 &&
        v->u.str.off >= min_floor && v->u.str.off < *best_off) {
      *found = 1; *best_off = v->u.str.off; *best_len = v->u.str.len;
    }
  }
  for (i = 0; i < CAPY_JS_RT_MAX_ARRAYS; i++) {
    if (!rt->arrays[i].in_use) continue;
    for (j = 0; j < rt->arrays[i].len; j++) {
      const struct capy_js_val *v = &rt->array_elems[i][j];
      if (v->kind == CAPY_JSV_STRING && v->u.str.len > 0 &&
          v->u.str.off >= min_floor && v->u.str.off < *best_off) {
        *found = 1; *best_off = v->u.str.off; *best_len = v->u.str.len;
      }
    }
  }
  for (i = 0; i < CAPY_JS_RT_MAX_OBJECTS; i++) {
    if (!rt->objects[i].in_use) continue;
    for (j = 0; j < rt->objects[i].count; j++) {
      const struct capy_js_val *v = &rt->obj_props[i][j].val;
      if (v->kind == CAPY_JSV_STRING && v->u.str.len > 0 &&
          v->u.str.off >= min_floor && v->u.str.off < *best_off) {
        *found = 1; *best_off = v->u.str.off; *best_len = v->u.str.len;
      }
    }
  }
}

static void rt_gc_collect(struct capy_js_runtime *rt) {
  size_t i, j;
  for (i = 0; i < CAPY_JS_RT_MAX_ARRAYS; i++) rt->arrays[i].marked = 0;
  for (i = 0; i < CAPY_JS_RT_MAX_OBJECTS; i++) rt->objects[i].marked = 0;
  for (i = 0; i < rt->var_count; i++) {
    rt_gc_mark_val(rt, &rt->vars[i].val, 0);
  }
  for (i = 0; i < CAPY_JS_RT_MAX_ARRAYS; i++) {
    if (rt->arrays[i].in_use && !rt->arrays[i].marked) {
      rt->arrays[i].in_use = 0;
      rt->arrays[i].len = 0;
    }
  }
  for (i = 0; i < CAPY_JS_RT_MAX_OBJECTS; i++) {
    if (rt->objects[i].in_use && !rt->objects[i].marked) {
      rt->objects[i].in_use = 0;
      rt->objects[i].count = 0;
    }
  }
  if (rt->str_used > CAPY_JS_RT_STR_CAP / 2u) {
    size_t write_pos = 0, floor_off = 0, guard = 0;
    int completed = 0;
    while (guard++ < 4096u) {
      int found = 0;
      size_t off = 0, len = 0, k;
      rt_gc_find_next_str(rt, floor_off, &found, &off, &len);
      if (!found) {
        completed = 1;
        break;
      }
      if (off + len > rt->str_used) break;
      if (write_pos < off) {
        for (k = 0; k < len; k++) rt->strings[write_pos + k] = rt->strings[off + k];
        for (i = 0; i < rt->var_count; i++) {
          rt_gc_update_str_ref(&rt->vars[i].val, off, len, write_pos);
        }
        for (i = 0; i < CAPY_JS_RT_MAX_ARRAYS; i++) {
          if (!rt->arrays[i].in_use) continue;
          for (j = 0; j < rt->arrays[i].len; j++) {
            rt_gc_update_str_ref(&rt->array_elems[i][j], off, len, write_pos);
          }
        }
        for (i = 0; i < CAPY_JS_RT_MAX_OBJECTS; i++) {
          if (!rt->objects[i].in_use) continue;
          for (j = 0; j < rt->objects[i].count; j++) {
            rt_gc_update_str_ref(&rt->obj_props[i][j].val, off, len, write_pos);
          }
        }
      }
      write_pos += len;
      floor_off = off + len;
    }
    if (completed) {
      rt->str_used = write_pos;
      for (i = 0; i < rt->var_count; i++) {
        if (rt->vars[i].val.kind == CAPY_JSV_STRING &&
            rt->vars[i].val.u.str.len == 0) {
          rt->vars[i].val.u.str.off = 0;
        }
      }
    }
  }
}

/* ---- Timer, rAF, and Event Listener registration ------------------------- */

int capy_js_rt_add_timer(struct capy_js_runtime *rt, size_t func_idx,
                         uint64_t delay_ms, int repeat, uint32_t *id_out) {
  size_t i;
  for (i = 0; i < CAPY_JS_RT_MAX_TIMERS; i++) {
    if (!rt->timers[i].active) {
      uint32_t id = rt->next_timer_id++;
      if (rt->next_timer_id == 0) rt->next_timer_id = 1u;
      rt->timers[i].id = id;
      rt->timers[i].active = 1;
      rt->timers[i].repeat = repeat ? 1 : 0;
      rt->timers[i].interval_ms = delay_ms > 0 ? delay_ms : 1u;
      rt->timers[i].next_fire_ms = rt->now_ms + delay_ms;
      rt->timers[i].func_idx = func_idx;
      if (id_out) *id_out = id;
      return 1;
    }
  }
  return 0;
}

void capy_js_rt_clear_timer(struct capy_js_runtime *rt, uint32_t id) {
  size_t i;
  for (i = 0; i < CAPY_JS_RT_MAX_TIMERS; i++) {
    if (rt->timers[i].active && rt->timers[i].id == id) {
      rt->timers[i].active = 0;
    }
  }
}

int capy_js_rt_add_raf(struct capy_js_runtime *rt, size_t func_idx,
                       uint32_t *id_out) {
  size_t i;
  for (i = 0; i < CAPY_JS_RT_MAX_RAF; i++) {
    if (!rt->rafs[i].active) {
      uint32_t id = rt->next_raf_id++;
      if (rt->next_raf_id == 0) rt->next_raf_id = 1u;
      rt->rafs[i].id = id;
      rt->rafs[i].active = 1;
      rt->rafs[i].func_idx = func_idx;
      if (id_out) *id_out = id;
      return 1;
    }
  }
  return 0;
}

void capy_js_rt_cancel_raf(struct capy_js_runtime *rt, uint32_t id) {
  size_t i;
  for (i = 0; i < CAPY_JS_RT_MAX_RAF; i++) {
    if (rt->rafs[i].active && rt->rafs[i].id == id) {
      rt->rafs[i].active = 0;
    }
  }
}

int capy_js_rt_add_listener(struct capy_js_runtime *rt, const char *type,
                            size_t type_len, size_t target_node,
                            size_t func_idx) {
  size_t i;
  if (type_len == 0) return 0;
  for (i = 0; i < CAPY_JS_RT_MAX_LISTENERS; i++) {
    if (!rt->listeners[i].active) {
      rt->listeners[i].active = 1;
      capy_js_copy_cstr(rt->listeners[i].event_type,
                        sizeof(rt->listeners[i].event_type), type, type_len);
      rt->listeners[i].target_dom_node = target_node;
      rt->listeners[i].func_idx = func_idx;
      return 1;
    }
  }
  return 0;
}

void capy_js_rt_remove_listener(struct capy_js_runtime *rt, const char *type,
                                size_t type_len, size_t target_node,
                                size_t func_idx) {
  size_t i;
  for (i = 0; i < CAPY_JS_RT_MAX_LISTENERS; i++) {
    if (rt->listeners[i].active &&
        rt->listeners[i].target_dom_node == target_node &&
        rt->listeners[i].func_idx == func_idx &&
        capy_js_mem_eq(rt->listeners[i].event_type,
                       capy_js_cstr_len(rt->listeners[i].event_type), type,
                       type_len)) {
      rt->listeners[i].active = 0;
    }
  }
}

/* ---- Public Persistent Live Runtime API ---------------------------------- */

int capy_js_runtime_init(struct capy_js_runtime *rt, struct capy_dom_doc *doc,
                         const struct capy_js_policy *policy,
                         const char *page_url) {
  if (!rt || !doc || !policy) return CAPY_JS_ERR_INVALID;
  rt_zero_bytes(rt, sizeof(*rt));
  if (policy->bridge_abi_version != CAPY_JS_DOM_BRIDGE_ABI_VERSION) {
    return CAPY_JS_ERR_ABI_MISMATCH;
  }
  if (!policy->enabled) return CAPY_JS_ERR_DISABLED;
  rt->doc = doc;
  rt->policy = *policy;
  if (page_url) {
    capy_js_copy_cstr(rt->page_url, sizeof(rt->page_url), page_url,
                      capy_js_cstr_len(page_url));
  }
  rt->prng_seed = 0x13579BDFu;
  rt->viewport_width = 800u;
  rt->viewport_height = 600u;
  rt->next_timer_id = 1u;
  rt->next_raf_id = 1u;
  rt->initialized = 1;
  return CAPY_JS_OK;
}

static int rt_eval_chunk(struct capy_js_runtime *rt, const char *script,
                         size_t len, struct capy_js_report *rep) {
  struct capy_js_vm vm;
  size_t off, i;
  if (len + 1u > CAPY_JS_RT_SCRIPT_CAP - rt->script_used) {
    return CAPY_JS_ERR_BUDGET_MEMORY;
  }
  off = rt->script_used;
  for (i = 0; i < len; i++) rt->script_buf[off + i] = script[i];
  rt->script_buf[off + len] = '\n';
  rt->script_used = off + len + 1u;

  rt_bind_vm(rt, &vm, rep);
  vm.src = rt->script_buf + off;
  vm.src_len = len;
  vm.src_off = off;
  capy_js_lex_seek(&vm, 0u);
  while (vm.error == CAPY_JS_OK && vm.cur.kind != TOK_EOF &&
         vm.flow == FLOW_NONE) {
    capy_js_exec_stmt(&vm);
  }
  if (vm.error == CAPY_JS_OK && vm.flow != FLOW_NONE) {
    vm.error = CAPY_JS_ERR_SYNTAX;
  }
  rt_sync_vm(rt, &vm);
  return vm.error;
}

int capy_js_runtime_eval(struct capy_js_runtime *rt, const char *script,
                         size_t len, struct capy_js_report *report) {
  struct capy_js_report local_rep;
  struct capy_js_report *out = report ? report : &local_rep;
  capy_js_report_reset(out, rt ? &rt->policy : NULL);
  if (!rt || !rt->initialized || !script) {
    out->status = CAPY_JS_ERR_INVALID;
    return out->status;
  }
  out->scripts_found = 1u;
  out->scripts_executed = 1u;
  out->status = rt_eval_chunk(rt, script, len, out);
  if (out->status != CAPY_JS_OK) out->scripts_failed = 1u;
  return out->status;
}

int capy_js_runtime_run_scripts(struct capy_js_runtime *rt,
                                struct capy_js_report *report) {
  struct capy_js_report local_rep;
  struct capy_js_report *out = report ? report : &local_rep;
  uint32_t max_scripts;
  size_t i;
  int first_err = CAPY_JS_OK;

  capy_js_report_reset(out, rt ? &rt->policy : NULL);
  if (!rt || !rt->initialized || !rt->doc) {
    out->status = CAPY_JS_ERR_INVALID;
    return out->status;
  }
  max_scripts = rt->policy.budget.max_scripts;
  if (max_scripts == 0) max_scripts = CAPY_JS_DEFAULT_MAX_SCRIPTS;

  for (i = 0; i < rt->doc->node_count; i++) {
    const struct capy_dom_node *n = &rt->doc->nodes[i];
    size_t child, dummy_off = 0, dummy_len = 0;
    if (n->type != CAPY_DOM_ELEMENT || !capy_js_str_eq(n->name, "script")) {
      continue;
    }
    out->scripts_found++;
    if (capy_dom_find_attr(rt->doc, n, "src", &dummy_off, &dummy_len)) {
      continue;
    }
    if (out->scripts_executed >= max_scripts) {
      if (first_err == CAPY_JS_OK) first_err = CAPY_JS_ERR_BUDGET_STEPS;
      break;
    }
    child = n->first_child;
    while (child != CAPY_DOM_NONE && child < rt->doc->node_count) {
      const struct capy_dom_node *cn = &rt->doc->nodes[child];
      if (cn->type == CAPY_DOM_TEXT && cn->text_len > 0 &&
          cn->text_off <= rt->doc->string_len &&
          cn->text_len <= rt->doc->string_len - cn->text_off) {
        int rc = rt_eval_chunk(rt, rt->doc->strings + cn->text_off,
                               cn->text_len, out);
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

int capy_js_runtime_tick(struct capy_js_runtime *rt, uint64_t now_ms,
                         struct capy_js_report *report) {
  struct capy_js_report local_rep;
  struct capy_js_report *out = report ? report : &local_rep;
  struct capy_js_vm vm;
  size_t due_funcs[CAPY_JS_RT_MAX_TIMERS];
  size_t due_count = 0;
  size_t raf_funcs[CAPY_JS_RT_MAX_RAF];
  size_t raf_count = 0;
  size_t i;
  int first_err = CAPY_JS_OK;

  capy_js_report_reset(out, rt ? &rt->policy : NULL);
  if (!rt || !rt->initialized) {
    out->status = CAPY_JS_ERR_INVALID;
    return out->status;
  }
  rt->now_ms = now_ms;

  for (i = 0; i < CAPY_JS_RT_MAX_TIMERS; i++) {
    if (rt->timers[i].active && rt->timers[i].next_fire_ms <= now_ms) {
      due_funcs[due_count++] = rt->timers[i].func_idx;
      if (rt->timers[i].repeat) {
        rt->timers[i].next_fire_ms = now_ms + rt->timers[i].interval_ms;
      } else {
        rt->timers[i].active = 0;
      }
    }
  }
  for (i = 0; i < CAPY_JS_RT_MAX_RAF; i++) {
    if (rt->rafs[i].active) {
      raf_funcs[raf_count++] = rt->rafs[i].func_idx;
      rt->rafs[i].active = 0;
    }
  }

  for (i = 0; i < due_count; i++) {
    struct capy_js_val res;
    rt_bind_vm(rt, &vm, out);
    (void)capy_js_call_func_idx(&vm, due_funcs[i], NULL, 0u, &res);
    rt_sync_vm(rt, &vm);
    if (vm.error != CAPY_JS_OK) {
      if (first_err == CAPY_JS_OK) first_err = vm.error;
      if (vm.error == CAPY_JS_ERR_BUDGET_STEPS ||
          vm.error == CAPY_JS_ERR_BUDGET_MEMORY) {
        break;
      }
    }
  }

  for (i = 0; i < raf_count && first_err != CAPY_JS_ERR_BUDGET_STEPS &&
              first_err != CAPY_JS_ERR_BUDGET_MEMORY;
       i++) {
    struct capy_js_val arg, res;
    capy_js_val_num(&arg, (double)now_ms);
    rt_bind_vm(rt, &vm, out);
    (void)capy_js_call_func_idx(&vm, raf_funcs[i], &arg, 1u, &res);
    rt_sync_vm(rt, &vm);
    if (vm.error != CAPY_JS_OK && first_err == CAPY_JS_OK) {
      first_err = vm.error;
    }
  }

  rt_gc_collect(rt);
  out->status = first_err;
  return out->status;
}

static int rt_node_matches_target(const struct capy_dom_doc *doc,
                                  size_t listener_target, size_t event_target) {
  size_t cur = event_target, guard = 0;
  if (listener_target == CAPY_DOM_NONE) return 1;
  if (event_target == CAPY_DOM_NONE || !doc) return 0;
  while (cur != CAPY_DOM_NONE && cur < doc->node_count &&
         guard++ <= CAPY_DOM_MAX_NODES) {
    if (cur == listener_target) return 1;
    cur = doc->nodes[cur].parent;
  }
  return 0;
}

static void rt_set_obj_str(struct capy_js_vm *vm, size_t oid, const char *k,
                           const char *val) {
  struct capy_js_val sv;
  if (capy_js_alloc_string(vm, val ? val : "", capy_js_cstr_len(val), &sv) ==
      CAPY_JS_OK) {
    (void)capy_js_obj_set(vm, oid, k, capy_js_cstr_len(k), &sv);
  }
}

static void rt_set_obj_int(struct capy_js_vm *vm, size_t oid, const char *k,
                           int64_t val) {
  struct capy_js_val iv;
  iv.kind = CAPY_JSV_INT;
  iv.u.i = val;
  (void)capy_js_obj_set(vm, oid, k, capy_js_cstr_len(k), &iv);
}

int capy_js_runtime_dispatch_key(struct capy_js_runtime *rt,
                                 const char *event_type, const char *key,
                                 int key_code, struct capy_js_report *report) {
  struct capy_js_report local_rep;
  struct capy_js_report *out = report ? report : &local_rep;
  struct capy_js_vm vm;
  size_t matched[CAPY_JS_RT_MAX_LISTENERS];
  size_t mcount = 0, i;
  int first_err = CAPY_JS_OK;

  capy_js_report_reset(out, rt ? &rt->policy : NULL);
  if (!rt || !rt->initialized || !event_type) {
    out->status = CAPY_JS_ERR_INVALID;
    return out->status;
  }
  for (i = 0; i < CAPY_JS_RT_MAX_LISTENERS; i++) {
    if (rt->listeners[i].active &&
        capy_js_str_eq(rt->listeners[i].event_type, event_type)) {
      matched[mcount++] = rt->listeners[i].func_idx;
    }
  }
  for (i = 0; i < mcount; i++) {
    struct capy_js_val ev, noop, res;
    rt_bind_vm(rt, &vm, out);
    if (capy_js_obj_new(&vm, &ev) == CAPY_JS_OK) {
      rt_set_obj_str(&vm, ev.u.idx, "type", event_type);
      rt_set_obj_str(&vm, ev.u.idx, "key", key ? key : "");
      rt_set_obj_str(&vm, ev.u.idx, "code", key ? key : "");
      rt_set_obj_int(&vm, ev.u.idx, "keyCode", (int64_t)key_code);
      rt_set_obj_int(&vm, ev.u.idx, "which", (int64_t)key_code);
      noop.kind = CAPY_JSV_NATIVE_FN;
      noop.u.idx = (size_t)NAT_NOOP;
      (void)capy_js_obj_set(&vm, ev.u.idx, "preventDefault", 14u, &noop);
      (void)capy_js_obj_set(&vm, ev.u.idx, "stopPropagation", 15u, &noop);
      (void)capy_js_call_func_idx(&vm, matched[i], &ev, 1u, &res);
    }
    rt_sync_vm(rt, &vm);
    if (vm.error != CAPY_JS_OK && first_err == CAPY_JS_OK) first_err = vm.error;
  }
  rt_gc_collect(rt);
  out->status = first_err;
  return out->status;
}

int capy_js_runtime_dispatch_mouse(struct capy_js_runtime *rt,
                                   const char *event_type, int x, int y,
                                   int button, size_t target_dom_node,
                                   struct capy_js_report *report) {
  struct capy_js_report local_rep;
  struct capy_js_report *out = report ? report : &local_rep;
  struct capy_js_vm vm;
  size_t matched[CAPY_JS_RT_MAX_LISTENERS];
  size_t mcount = 0, i;
  int first_err = CAPY_JS_OK;

  capy_js_report_reset(out, rt ? &rt->policy : NULL);
  if (!rt || !rt->initialized || !event_type) {
    out->status = CAPY_JS_ERR_INVALID;
    return out->status;
  }
  for (i = 0; i < CAPY_JS_RT_MAX_LISTENERS; i++) {
    if (rt->listeners[i].active &&
        capy_js_str_eq(rt->listeners[i].event_type, event_type) &&
        rt_node_matches_target(rt->doc, rt->listeners[i].target_dom_node,
                               target_dom_node)) {
      matched[mcount++] = rt->listeners[i].func_idx;
    }
  }
  for (i = 0; i < mcount; i++) {
    struct capy_js_val ev, noop, res;
    rt_bind_vm(rt, &vm, out);
    if (capy_js_obj_new(&vm, &ev) == CAPY_JS_OK) {
      rt_set_obj_str(&vm, ev.u.idx, "type", event_type);
      rt_set_obj_int(&vm, ev.u.idx, "clientX", (int64_t)x);
      rt_set_obj_int(&vm, ev.u.idx, "clientY", (int64_t)y);
      rt_set_obj_int(&vm, ev.u.idx, "offsetX", (int64_t)x);
      rt_set_obj_int(&vm, ev.u.idx, "offsetY", (int64_t)y);
      rt_set_obj_int(&vm, ev.u.idx, "x", (int64_t)x);
      rt_set_obj_int(&vm, ev.u.idx, "y", (int64_t)y);
      rt_set_obj_int(&vm, ev.u.idx, "button", (int64_t)button);
      noop.kind = CAPY_JSV_NATIVE_FN;
      noop.u.idx = (size_t)NAT_NOOP;
      (void)capy_js_obj_set(&vm, ev.u.idx, "preventDefault", 14u, &noop);
      (void)capy_js_obj_set(&vm, ev.u.idx, "stopPropagation", 15u, &noop);
      (void)capy_js_call_func_idx(&vm, matched[i], &ev, 1u, &res);
    }
    rt_sync_vm(rt, &vm);
    if (vm.error != CAPY_JS_OK && first_err == CAPY_JS_OK) first_err = vm.error;
  }
  rt_gc_collect(rt);
  out->status = first_err;
  return out->status;
}

const struct capy_js_canvas *capy_js_runtime_get_canvas(
    const struct capy_js_runtime *rt, size_t dom_node) {
  size_t i;
  if (!rt || !rt->initialized) return NULL;
  for (i = 0; i < CAPY_JS_MAX_CANVASES; i++) {
    if (rt->canvases[i].in_use &&
        (dom_node == CAPY_DOM_NONE || rt->canvases[i].dom_node == dom_node)) {
      return &rt->canvases[i];
    }
  }
  return NULL;
}

int capy_js_runtime_take_redirect(struct capy_js_runtime *rt, char *out_url,
                                  size_t out_cap) {
  size_t len;
  if (out_url && out_cap > 0) out_url[0] = '\0';
  if (!rt || !rt->initialized || !rt->has_pending_redirect) return 0;
  len = capy_js_cstr_len(rt->pending_redirect);
  if (out_url) {
    if (out_cap == 0 || len >= out_cap) return 0;
    capy_js_copy_cstr(out_url, out_cap, rt->pending_redirect, len);
  }
  rt->has_pending_redirect = 0;
  rt->pending_redirect[0] = '\0';
  return 1;
}
