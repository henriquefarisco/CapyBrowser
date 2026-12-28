/*
 * CapyJS 2.0 (Wave 8/9b/10): Stack VM executor for compiled j2_bc chunks.
 * Lazy vm->bc_stack slab, exact GC root marking (locals/stack/envs/tries/iters),
 * try/catch/finally, spread, regex, for..in/of, default/rest params, class.
 */
#include "capy_js2_bc.h"
#include "capy_js2_tokbuf.h"

#include <string.h>

#define BC_STACK_INIT 2048u

struct j2_bc_try_rt {
  uint32_t catch_pc, finally_pc, sp, env_sp;
  uint8_t has_catch, has_finally, in_finally, pend_flow;
  struct j2_val pend_val;
};

struct j2_bc_iter_rt {
  struct j2_arr *arr;
  uint32_t idx;
};

struct j2_bc_frame {
  struct j2_val *locals, *stack;
  uint16_t nlocals;
  uint32_t sp, env_sp, try_sp, iter_sp;
  struct j2_env *env_stk[BC_MAX_ENVS + 2u];
  struct j2_bc_try_rt try_stk[BC_MAX_TRIES];
  struct j2_bc_iter_rt iter_stk[BC_MAX_ITERS];
  struct j2_val caught_val;
  struct j2_bc_frame *prev;
};

static uint32_t bc_to_u32(double x) {
  if (x >= 0.0 && x < 2147483648.0) return (uint32_t)x;
  if (x > -2147483648.0 && x < 0.0) return (uint32_t)(int32_t)x;
  if (j2_isnan(x) || x == 0.0 || (x - x) != 0.0) return 0u;
  x = j2_fmod(x, 4294967296.0);
  if (x < 0.0) x += 4294967296.0;
  return (x >= 0.0 && x < 4294967296.0) ? (uint32_t)x : 0u;
}

static int bc_is_truthy(struct j2_val v) {
  if (v.kind == J2_NUM) return v.u.n != 0.0 && !j2_isnan(v.u.n);
  if (v.kind == J2_BOOL) return v.u.b;
  if (v.kind == J2_NULL || v.kind == J2_UNDEF) return 0;
  return j2_to_bool(v);
}

static struct j2_val bc_typeof(struct j2_vm *vm, struct j2_val v) {
  switch (v.kind) {
  case J2_UNDEF: return j2_v_str(j2_str_c(vm, "undefined"));
  case J2_BOOL: return j2_v_str(j2_str_c(vm, "boolean"));
  case J2_NUM: return j2_v_str(j2_str_c(vm, "number"));
  case J2_STR: return j2_v_str(j2_str_c(vm, "string"));
  case J2_SYMBOL: return j2_v_str(j2_str_c(vm, "symbol"));
  case J2_FN:
  case J2_NATFN: return j2_v_str(j2_str_c(vm, "function"));
  default: return j2_v_str(j2_str_c(vm, "object"));
  }
}

static struct j2_fn *bc_make_fn(struct j2_vm *vm, const struct j2_bc *bc,
                                uint32_t fn_idx, struct j2_env *env) {
  const struct j2_bc_fn_tmpl *ft = &bc->fns[fn_idx];
  struct j2_fn *f = j2_fn_new(vm);
  uint16_t i;
  int has_def = 0;
  if (!f) return NULL;
  f->closure = env; f->prototype = j2_obj_new(vm, NULL);
  f->is_arrow = ft->is_arrow; f->is_async = ft->is_async;
  f->is_expr_body = ft->is_expr_body; f->rest_idx = ft->rest_idx;
  f->body_src = ft->body_src; f->body_len = ft->body_len;
  f->body_tb = ft->body_tb; f->body_tpos = ft->body_tpos; f->body_tend = ft->body_tend;
  if (ft->name_idx != UINT32_MAX) {
    const struct j2_bc_str *ns = &bc->strs[ft->name_idx];
    f->name = j2_str_new(vm, bc->str_buf + ns->off, ns->len);
  }
  f->param_count = ft->param_count;
  if (ft->param_count > 0u) {
    f->params = (struct j2_str **)j2_raw_alloc(vm, (size_t)ft->param_count * sizeof(*f->params));
    if (f->params) {
      for (i = 0u; i < ft->param_count; ++i) {
        const struct j2_bc_str *ps = &bc->strs[ft->param_idx[i]];
        f->params[i] = j2_str_new(vm, bc->str_buf + ps->off, ps->len);
        if (ft->def_src[i] && ft->def_len[i] > 0u) has_def = 1;
      }
      if (has_def) {
        f->def_src = (const char **)j2_raw_alloc(vm, (size_t)ft->param_count * sizeof(*f->def_src));
        f->def_len = (size_t *)j2_raw_alloc(vm, (size_t)ft->param_count * sizeof(*f->def_len));
        if (f->def_src && f->def_len) {
          memcpy(f->def_src, ft->def_src, (size_t)ft->param_count * sizeof(*f->def_src));
          memcpy(f->def_len, ft->def_len, (size_t)ft->param_count * sizeof(*f->def_len));
        }
      }
    } else f->param_count = 0u;
  }
  return f;
}

static struct j2_arr *bc_build_iter(struct j2_vm *vm, struct j2_val v, int is_of) {
  struct j2_arr *a = j2_arr_new(vm, 8u);
  size_t i;
  if (!a) return NULL;
  if (!is_of) {
    if (v.kind == J2_OBJ && v.u.ptr) {
      struct j2_obj *o = (struct j2_obj *)v.u.ptr;
      if (o->props) for (i = 0u; i < o->cap; ++i)
        if (o->props[i].used && o->props[i].key) j2_arr_push(vm, a, j2_v_str(o->props[i].key));
    } else if (v.kind == J2_ARR && v.u.ptr) {
      struct j2_arr *src = (struct j2_arr *)v.u.ptr;
      char nb[24];
      for (i = 0u; i < src->len; ++i) {
        size_t x = i, p = 0u; char rev[24];
        if (x == 0u) nb[p++] = '0';
        else { size_t r = 0u; while (x > 0u) { rev[r++] = (char)('0' + (x % 10u)); x /= 10u; } while (r > 0u) nb[p++] = rev[--r]; }
        j2_arr_push(vm, a, j2_v_str(j2_str_new(vm, nb, p)));
      }
    }
  } else {
    if (v.kind == J2_ARR && v.u.ptr) {
      struct j2_arr *src = (struct j2_arr *)v.u.ptr;
      if (src->items) for (i = 0u; i < src->len; ++i) j2_arr_push(vm, a, src->items[i]);
    } else if (v.kind == J2_STR && v.u.ptr) {
      struct j2_str *s = (struct j2_str *)v.u.ptr;
      i = 0u;
      while (i < s->len) {
        size_t adv = 1u;
        while (i + adv < s->len && ((unsigned char)s->data[i + adv] & 0xC0u) == 0x80u) adv++;
        j2_arr_push(vm, a, j2_v_str(j2_str_new(vm, s->data + i, adv)));
        i += adv;
      }
    }
  }
  return a;
}

static void bc_spread_arr(struct j2_vm *vm, struct j2_arr *dst, struct j2_val src) {
  if (!dst) return;
  if (src.kind == J2_ARR && src.u.ptr) {
    struct j2_arr *sa = (struct j2_arr *)src.u.ptr;
    size_t i; if (sa->items) for (i = 0u; i < sa->len; ++i) j2_arr_push(vm, dst, sa->items[i]);
  } else if (src.kind == J2_STR && src.u.ptr) {
    struct j2_str *s = (struct j2_str *)src.u.ptr;
    size_t i = 0u;
    while (i < s->len) {
      size_t adv = 1u;
      while (i + adv < s->len && ((unsigned char)s->data[i + adv] & 0xC0u) == 0x80u) adv++;
      j2_arr_push(vm, dst, j2_v_str(j2_str_new(vm, s->data + i, adv))); i += adv;
    }
  }
}

void j2_bc_gc_mark(struct j2_vm *vm, void (*mark_val)(struct j2_val)) {
  struct j2_bc_frame *fr = vm->bc_top;
  while (fr) {
    uint32_t i;
    for (i = 0u; i < fr->nlocals; ++i) mark_val(fr->locals[i]);
    for (i = 0u; i < fr->sp; ++i) mark_val(fr->stack[i]);
    for (i = 0u; i <= fr->env_sp && i < BC_MAX_ENVS + 2u; ++i) {
      struct j2_env *e = fr->env_stk[i];
      while (e && !e->hdr.marked) {
        size_t k; e->hdr.marked = 1u;
        if (e->slots) for (k = 0u; k < e->cap; ++k)
          if (e->slots[k].used) {
            if (e->slots[k].name) e->slots[k].name->hdr.marked = 1u;
            mark_val(e->slots[k].val);
          }
        e = e->parent;
      }
    }
    for (i = 0u; i < fr->try_sp; ++i) mark_val(fr->try_stk[i].pend_val);
    for (i = 0u; i < fr->iter_sp; ++i)
      if (fr->iter_stk[i].arr) mark_val(j2_v_arr(fr->iter_stk[i].arr));
    mark_val(fr->caught_val);
    fr = fr->prev;
  }
}

void j2_bc_free_all(struct j2_vm *vm) {
  struct j2_bc *bc = vm->bc_list;
  vm->bc_top = NULL;
  while (bc) {
    struct j2_bc *nx = bc->next;
    if (bc->code) j2_raw_free(vm, bc->code, (size_t)bc->code_cap * sizeof(*bc->code));
    if (bc->nums) j2_raw_free(vm, bc->nums, (size_t)bc->num_cap * sizeof(*bc->nums));
    if (bc->strs) j2_raw_free(vm, bc->strs, (size_t)bc->str_cap * sizeof(*bc->strs));
    if (bc->str_buf) j2_raw_free(vm, bc->str_buf, bc->sbuf_cap);
    if (bc->tries) j2_raw_free(vm, bc->tries, (size_t)bc->try_cap * sizeof(*bc->tries));
    if (bc->fns) j2_raw_free(vm, bc->fns, (size_t)bc->fn_cap * sizeof(*bc->fns));
    if (bc->loc_const) j2_raw_free(vm, bc->loc_const, BC_MAX_LOCALS);
    j2_raw_free(vm, bc, sizeof(*bc));
    bc = nx;
  }
  vm->bc_list = NULL;
  if (vm->bc_stack) {
    j2_raw_free(vm, vm->bc_stack, (size_t)vm->bc_stack_cap * sizeof(*vm->bc_stack));
    vm->bc_stack = NULL; vm->bc_stack_cap = 0u; vm->bc_sp = 0u;
  }
}

int j2_bc_run(struct j2_vm *vm, const struct j2_bc *bc, struct j2_env *outer_env,
              struct j2_val this_v, const struct j2_val *args, size_t argc,
              struct j2_val *out) {
  struct j2_bc_frame fr;
  struct j2_val *slab = NULL, res = j2_v_undef();
  uint32_t need = (uint32_t)bc->nlocals + (uint32_t)bc->max_stack;
  uint32_t saved_bc_sp = vm->bc_sp, pc = 0u, i;
  int heap_frame = 0;
  struct j2_env *base_env = outer_env ? outer_env : vm->global_env, *env = base_env;

  if (!vm->bc_stack) {
    vm->bc_stack = (struct j2_val *)j2_raw_alloc(vm, BC_STACK_INIT * sizeof(*vm->bc_stack));
    if (!vm->bc_stack) return -1;
    vm->bc_stack_cap = BC_STACK_INIT;
  }
  if (vm->bc_sp + need <= vm->bc_stack_cap) { slab = vm->bc_stack + vm->bc_sp; vm->bc_sp += need; }
  else {
    slab = (struct j2_val *)j2_raw_alloc(vm, (size_t)(need ? need : 1u) * sizeof(*slab));
    if (!slab) return -1;
    heap_frame = 1;
  }
  fr.locals = slab; fr.nlocals = bc->nlocals; fr.stack = slab + bc->nlocals;
  fr.sp = 0u; fr.env_sp = 0u; fr.try_sp = 0u; fr.iter_sp = 0u;
  fr.caught_val = j2_v_undef(); fr.prev = vm->bc_top; vm->bc_top = &fr;
  fr.env_stk[0] = base_env;
  if (bc->has_closures) {
    base_env = j2_env_new(vm, base_env); env = base_env; fr.env_stk[0] = base_env;
    for (i = 0u; i < bc->nparams && i < BC_MAX_PARAMS; ++i) {
      const struct j2_bc_str *ps = &bc->strs[bc->param_str_idx[i]];
      struct j2_val pv;
      if (bc->rest_idx >= 0 && (int)i == bc->rest_idx) {
        struct j2_arr *ra = j2_arr_new(vm, argc > i ? argc - i : 0u);
        size_t k; for (k = i; k < argc; ++k) j2_arr_push(vm, ra, args[k]);
        pv = j2_v_arr(ra);
      } else pv = (i < argc) ? args[i] : j2_v_undef();
      j2_env_def(vm, base_env, bc->str_buf + ps->off, ps->len, pv, 0);
    }
  } else {
    for (i = 0u; i < bc->nlocals; ++i) {
      if (bc->rest_idx >= 0 && (int)i == bc->rest_idx) {
        struct j2_arr *ra = j2_arr_new(vm, argc > i ? argc - i : 0u);
        size_t k; for (k = i; k < argc; ++k) j2_arr_push(vm, ra, args[k]);
        fr.locals[i] = j2_v_arr(ra);
      } else fr.locals[i] = (i < bc->nparams && i < argc) ? args[i] : j2_v_undef();
    }
  }

  vm->gc_lock++;
  while (pc < bc->code_len) {
    const struct j2_bc_ins *in;
    if (vm->flow != 0) {
      if (vm->flow == 4 && fr.try_sp > 0u) {
        while (fr.try_sp > 0u) {
          struct j2_bc_try_rt *h = &fr.try_stk[fr.try_sp - 1u];
          if (h->in_finally) { fr.try_sp--; continue; }
          fr.sp = h->sp; fr.env_sp = h->env_sp; env = fr.env_stk[fr.env_sp];
          if (h->has_catch) {
            fr.caught_val = vm->thrown_val; vm->flow = 0; vm->has_error = 0; vm->last_error[0] = '\0';
            if (h->has_finally) h->has_catch = 0u; else fr.try_sp--;
            pc = h->catch_pc; break;
          }
          if (h->has_finally) {
            h->in_finally = 1u; h->pend_flow = 4u; h->pend_val = vm->thrown_val;
            vm->flow = 0; vm->has_error = 0; vm->last_error[0] = '\0';
            pc = h->finally_pc; break;
          }
          fr.try_sp--;
        }
        if (vm->flow != 0) goto done;
      } else goto done;
    }
    in = &bc->code[pc++];
    switch (in->op) {
    case OP_NOP: break;
    case OP_PUSH_UNDEF: fr.stack[fr.sp++] = j2_v_undef(); break;
    case OP_PUSH_NULL: fr.stack[fr.sp++] = j2_v_null(); break;
    case OP_PUSH_BOOL: fr.stack[fr.sp++] = j2_v_bool(in->a != 0u); break;
    case OP_PUSH_NUM: fr.stack[fr.sp++] = j2_v_num(bc->nums[in->b]); break;
    case OP_PUSH_STR: { const struct j2_bc_str *s = &bc->strs[in->b]; fr.stack[fr.sp++] = j2_v_str(j2_str_new(vm, bc->str_buf + s->off, s->len)); break; }
    case OP_PUSH_THIS: fr.stack[fr.sp++] = this_v; break;
    case OP_POP: if (fr.sp > 0u) fr.sp--; break;
    case OP_NIP: if (fr.sp >= 2u) { fr.stack[fr.sp - 2u] = fr.stack[fr.sp - 1u]; fr.sp--; } break;
    case OP_DUP: fr.stack[fr.sp] = fr.stack[fr.sp - 1u]; fr.sp++; break;
    case OP_DUP2: fr.stack[fr.sp] = fr.stack[fr.sp - 2u]; fr.stack[fr.sp + 1u] = fr.stack[fr.sp - 1u]; fr.sp += 2u; break;
    case OP_GET_LOC: fr.stack[fr.sp++] = fr.locals[in->a]; break;
    case OP_SET_LOC:
      if (bc->loc_const && bc->loc_const[in->a]) { j2_throw_err(vm, "TypeError", "Assignment to constant variable"); break; }
      fr.locals[in->a] = fr.stack[fr.sp - 1u]; break;
    case OP_SET_LOC_POP:
      if (in->aux == 0u && bc->loc_const && bc->loc_const[in->a]) { j2_throw_err(vm, "TypeError", "Assignment to constant variable"); fr.sp--; break; }
      fr.locals[in->a] = fr.stack[--fr.sp]; break;
    case OP_INC_LOC: {
      struct j2_val ov = fr.locals[in->a];
      double on = (ov.kind == J2_NUM ? ov.u.n : j2_to_num(ov)), nv = on + ((in->aux & 1u) ? -1.0 : 1.0);
      if (bc->loc_const && bc->loc_const[in->a]) { j2_throw_err(vm, "TypeError", "Assignment to constant variable"); break; }
      fr.locals[in->a] = j2_v_num(nv); fr.stack[fr.sp++] = j2_v_num((in->aux & 2u) ? nv : on); break;
    }
    case OP_GET_G: { const struct j2_bc_str *s = &bc->strs[in->b]; struct j2_val v = j2_v_undef(); (void)j2_env_get(env, bc->str_buf + s->off, s->len, &v); fr.stack[fr.sp++] = v; break; }
    case OP_SET_G: { const struct j2_bc_str *s = &bc->strs[in->b]; struct j2_val v = fr.stack[fr.sp - 1u]; if (!j2_env_assign(vm, env, bc->str_buf + s->off, s->len, v)) j2_env_def(vm, vm->global_env, bc->str_buf + s->off, s->len, v, 0); break; }
    case OP_DEF_G: { const struct j2_bc_str *s = &bc->strs[in->b]; j2_env_def(vm, (in->aux & 2u) ? base_env : env, bc->str_buf + s->off, s->len, fr.stack[--fr.sp], in->aux & 1u); break; }
    case OP_INC_G: {
      const struct j2_bc_str *s = &bc->strs[in->b]; struct j2_val ov = j2_v_undef(); double on, nv;
      (void)j2_env_get(env, bc->str_buf + s->off, s->len, &ov);
      on = (ov.kind == J2_NUM ? ov.u.n : j2_to_num(ov)); nv = on + ((in->aux & 1u) ? -1.0 : 1.0);
      if (!j2_env_assign(vm, env, bc->str_buf + s->off, s->len, j2_v_num(nv))) j2_env_def(vm, vm->global_env, bc->str_buf + s->off, s->len, j2_v_num(nv), 0);
      fr.stack[fr.sp++] = j2_v_num((in->aux & 2u) ? nv : on); break;
    }
    case OP_GET_PROP: { const struct j2_bc_str *s = &bc->strs[in->b]; fr.stack[fr.sp - 1u] = j2_get_prop(vm, fr.stack[fr.sp - 1u], bc->str_buf + s->off, s->len); break; }
    case OP_SET_PROP: { const struct j2_bc_str *s = &bc->strs[in->b]; struct j2_val v = fr.stack[--fr.sp]; j2_set_prop(vm, fr.stack[fr.sp - 1u], bc->str_buf + s->off, s->len, v); fr.stack[fr.sp - 1u] = v; break; }
    case OP_INC_PROP: {
      const struct j2_bc_str *s = &bc->strs[in->b]; struct j2_val o = fr.stack[fr.sp - 1u], ov = j2_get_prop(vm, o, bc->str_buf + s->off, s->len);
      double on = (ov.kind == J2_NUM ? ov.u.n : j2_to_num(ov)), nv = on + ((in->aux & 1u) ? -1.0 : 1.0);
      j2_set_prop(vm, o, bc->str_buf + s->off, s->len, j2_v_num(nv)); fr.stack[fr.sp - 1u] = j2_v_num((in->aux & 2u) ? nv : on); break;
    }
    case OP_DELETE_PROP: {
      const struct j2_bc_str *s = &bc->strs[in->b]; struct j2_val o = fr.stack[fr.sp - 1u];
      if (o.kind == J2_OBJ) j2_obj_del((struct j2_obj *)o.u.ptr, bc->str_buf + s->off, s->len);
      fr.stack[fr.sp - 1u] = j2_v_bool(1); break;
    }
    case OP_GET_IDX: {
      struct j2_val k = fr.stack[--fr.sp], o = fr.stack[fr.sp - 1u];
      if (o.kind == J2_ARR && k.kind == J2_NUM && k.u.n >= 0.0 && k.u.n < 16777216.0) {
        size_t idx = (size_t)k.u.n; struct j2_arr *a = (struct j2_arr *)o.u.ptr;
        if ((double)idx == k.u.n && idx < a->len) { fr.stack[fr.sp - 1u] = a->items[idx]; break; }
      }
      { struct j2_str *ks = j2_to_str(vm, k); fr.stack[fr.sp - 1u] = ks ? j2_get_prop(vm, o, ks->data, ks->len) : j2_v_undef(); } break;
    }
    case OP_SET_IDX: {
      struct j2_val v = fr.stack[--fr.sp], k = fr.stack[--fr.sp], o = fr.stack[fr.sp - 1u];
      if (o.kind == J2_ARR && o.u.ptr && k.kind == J2_NUM && k.u.n >= 0.0 && k.u.n < 16777216.0 && (double)(size_t)k.u.n == k.u.n) {
        j2_arr_set(vm, (struct j2_arr *)o.u.ptr, (size_t)k.u.n, v); fr.stack[fr.sp - 1u] = v; break;
      }
      { struct j2_str *ks = j2_to_str(vm, k); if (ks) j2_set_prop(vm, o, ks->data, ks->len, v); fr.stack[fr.sp - 1u] = v; } break;
    }
    case OP_INC_IDX: {
      struct j2_val k = fr.stack[--fr.sp], o = fr.stack[fr.sp - 1u], ov; double on, nv;
      if (o.kind == J2_ARR && o.u.ptr && k.kind == J2_NUM && k.u.n >= 0.0 && k.u.n < 16777216.0 && (double)(size_t)k.u.n == k.u.n) {
        size_t idx = (size_t)k.u.n; struct j2_arr *a = (struct j2_arr *)o.u.ptr;
        ov = (a->items && idx < a->len) ? a->items[idx] : j2_v_undef();
        on = (ov.kind == J2_NUM ? ov.u.n : j2_to_num(ov)); nv = on + ((in->aux & 1u) ? -1.0 : 1.0);
        j2_arr_set(vm, a, idx, j2_v_num(nv));
      } else {
        struct j2_str *ks = j2_to_str(vm, k); ov = ks ? j2_get_prop(vm, o, ks->data, ks->len) : j2_v_undef();
        on = (ov.kind == J2_NUM ? ov.u.n : j2_to_num(ov)); nv = on + ((in->aux & 1u) ? -1.0 : 1.0);
        if (ks) j2_set_prop(vm, o, ks->data, ks->len, j2_v_num(nv));
      }
      fr.stack[fr.sp - 1u] = j2_v_num((in->aux & 2u) ? nv : on); break;
    }
    case OP_DELETE_IDX: {
      struct j2_val k = fr.stack[--fr.sp], o = fr.stack[fr.sp - 1u];
      if (o.kind == J2_ARR && o.u.ptr && k.kind == J2_NUM && k.u.n >= 0.0 && k.u.n < 16777216.0 && (double)(size_t)k.u.n == k.u.n) {
        size_t idx = (size_t)k.u.n; struct j2_arr *a = (struct j2_arr *)o.u.ptr;
        if (a->items && idx < a->len) a->items[idx] = j2_v_undef();
      } else if (o.kind == J2_OBJ && o.u.ptr) { struct j2_str *ks = j2_to_str(vm, k); if (ks) j2_obj_del((struct j2_obj *)o.u.ptr, ks->data, ks->len); }
      fr.stack[fr.sp - 1u] = j2_v_bool(1); break;
    }
    case OP_NEW_ARR: {
      uint16_t cnt = in->a; struct j2_arr *a = j2_arr_new(vm, cnt > 8u ? cnt : 8u); uint32_t base = fr.sp - cnt;
      if (a) for (i = 0u; i < cnt; ++i) j2_arr_push(vm, a, fr.stack[base + i]);
      fr.sp = base; fr.stack[fr.sp++] = j2_v_arr(a); break;
    }
    case OP_ARR_PUSH: { struct j2_val v = fr.stack[--fr.sp]; if (fr.stack[fr.sp - 1u].kind == J2_ARR && fr.stack[fr.sp - 1u].u.ptr) j2_arr_push(vm, (struct j2_arr *)fr.stack[fr.sp - 1u].u.ptr, v); break; }
    case OP_ARR_SPREAD: { struct j2_val sv = fr.stack[--fr.sp]; if (fr.stack[fr.sp - 1u].kind == J2_ARR && fr.stack[fr.sp - 1u].u.ptr) bc_spread_arr(vm, (struct j2_arr *)fr.stack[fr.sp - 1u].u.ptr, sv); break; }
    case OP_NEW_OBJ: {
      uint16_t cnt = in->a; struct j2_obj *o = j2_obj_new(vm, NULL); uint32_t base = fr.sp - (uint32_t)cnt * 2u;
      if (o) for (i = 0u; i < cnt; ++i) {
        struct j2_str *k = j2_to_str(vm, fr.stack[base + i * 2u]);
        if (!k) break;
        j2_obj_set(vm, o, k->data, k->len, fr.stack[base + i * 2u + 1u]);
      }
      fr.sp = base; fr.stack[fr.sp++] = j2_v_obj(o); break;
    }
    case OP_OBJ_SET_DYN: {
      struct j2_val v = fr.stack[--fr.sp], k = fr.stack[--fr.sp], dst = fr.stack[fr.sp - 1u];
      struct j2_str *ks = j2_to_str(vm, k);
      if (dst.kind == J2_OBJ && dst.u.ptr && ks) j2_obj_set(vm, (struct j2_obj *)dst.u.ptr, ks->data, ks->len, v);
      break;
    }
    case OP_OBJ_SPREAD: {
      struct j2_val sv = fr.stack[--fr.sp], dv = fr.stack[fr.sp - 1u];
      if (dv.kind == J2_OBJ && dv.u.ptr && sv.kind == J2_OBJ && sv.u.ptr) {
        struct j2_obj *dst = (struct j2_obj *)dv.u.ptr, *so = (struct j2_obj *)sv.u.ptr; size_t k;
        if (so->props) for (k = 0u; k < so->cap; ++k)
          if (so->props[k].used && so->props[k].key) j2_obj_set(vm, dst, so->props[k].key->data, so->props[k].key->len, so->props[k].val);
      }
      break;
    }
    case OP_NEW_REGEX: {
      const struct j2_bc_str *ps = &bc->strs[in->b], *fs = &bc->strs[in->a];
      struct j2_regex *r = j2_regex_new(vm, bc->str_buf + ps->off, ps->len, bc->str_buf + fs->off, fs->len);
      if (r) { struct j2_val rv; memset(&rv, 0, sizeof(rv)); rv.kind = J2_REGEX; rv.u.ptr = &r->hdr; fr.stack[fr.sp++] = rv; }
      else fr.stack[fr.sp++] = j2_v_null();
      break;
    }
    case OP_NEG: { struct j2_val v = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_num(-(v.kind == J2_NUM ? v.u.n : j2_to_num(v))); break; }
    case OP_POS: { struct j2_val v = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_num(v.kind == J2_NUM ? v.u.n : j2_to_num(v)); break; }
    case OP_NOT: fr.stack[fr.sp - 1u] = j2_v_bool(!bc_is_truthy(fr.stack[fr.sp - 1u])); break;
    case OP_BIT_NOT: { struct j2_val v = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_num((double)(int32_t)(~bc_to_u32(v.kind == J2_NUM ? v.u.n : j2_to_num(v)))); break; }
    case OP_TYPEOF: fr.stack[fr.sp - 1u] = bc_typeof(vm, fr.stack[fr.sp - 1u]); break;
    case OP_ADD: {
      struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u];
      if (a.kind == J2_NUM && b.kind == J2_NUM) fr.stack[fr.sp - 1u] = j2_v_num(a.u.n + b.u.n);
      else if (a.kind == J2_STR || b.kind == J2_STR) fr.stack[fr.sp - 1u] = j2_v_str(j2_str_cat(vm, j2_to_str(vm, a), j2_to_str(vm, b)));
      else fr.stack[fr.sp - 1u] = j2_v_num(j2_to_num(a) + j2_to_num(b));
      break;
    }
    case OP_SUB: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_num((a.kind == J2_NUM && b.kind == J2_NUM) ? (a.u.n - b.u.n) : (j2_to_num(a) - j2_to_num(b))); break; }
    case OP_MUL: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_num((a.kind == J2_NUM && b.kind == J2_NUM) ? (a.u.n * b.u.n) : (j2_to_num(a) * j2_to_num(b))); break; }
    case OP_DIV: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_num((a.kind == J2_NUM && b.kind == J2_NUM) ? (a.u.n / b.u.n) : (j2_to_num(a) / j2_to_num(b))); break; }
    case OP_MOD: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_num(j2_fmod(j2_to_num(a), j2_to_num(b))); break; }
    case OP_POW: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_num(j2_pow(j2_to_num(a), j2_to_num(b))); break; }
    case OP_BAND: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_num((double)(int32_t)(bc_to_u32(a.kind == J2_NUM ? a.u.n : j2_to_num(a)) & bc_to_u32(b.kind == J2_NUM ? b.u.n : j2_to_num(b)))); break; }
    case OP_BOR: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_num((double)(int32_t)(bc_to_u32(a.kind == J2_NUM ? a.u.n : j2_to_num(a)) | bc_to_u32(b.kind == J2_NUM ? b.u.n : j2_to_num(b)))); break; }
    case OP_BXOR: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_num((double)(int32_t)(bc_to_u32(a.kind == J2_NUM ? a.u.n : j2_to_num(a)) ^ bc_to_u32(b.kind == J2_NUM ? b.u.n : j2_to_num(b)))); break; }
    case OP_SHL: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_num((double)(int32_t)(bc_to_u32(a.kind == J2_NUM ? a.u.n : j2_to_num(a)) << (bc_to_u32(b.kind == J2_NUM ? b.u.n : j2_to_num(b)) & 31u))); break; }
    case OP_SHR: {
      struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u];
      int32_t sa = (int32_t)bc_to_u32(a.kind == J2_NUM ? a.u.n : j2_to_num(a));
      uint32_t ub = bc_to_u32(b.kind == J2_NUM ? b.u.n : j2_to_num(b)) & 31u;
      fr.stack[fr.sp - 1u] = j2_v_num((double)(ub == 0u ? sa : (sa >= 0 ? (int32_t)((uint32_t)sa >> ub) : (int32_t)(~((~(uint32_t)sa) >> ub))))); break;
    }
    case OP_USHR: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_num((double)(bc_to_u32(a.kind == J2_NUM ? a.u.n : j2_to_num(a)) >> (bc_to_u32(b.kind == J2_NUM ? b.u.n : j2_to_num(b)) & 31u))); break; }
    case OP_LT: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_bool((a.kind == J2_NUM && b.kind == J2_NUM) ? (a.u.n < b.u.n) : (j2_to_num(a) < j2_to_num(b))); break; }
    case OP_LE: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_bool((a.kind == J2_NUM && b.kind == J2_NUM) ? (a.u.n <= b.u.n) : (j2_to_num(a) <= j2_to_num(b))); break; }
    case OP_GT: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_bool((a.kind == J2_NUM && b.kind == J2_NUM) ? (a.u.n > b.u.n) : (j2_to_num(a) > j2_to_num(b))); break; }
    case OP_GE: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_bool((a.kind == J2_NUM && b.kind == J2_NUM) ? (a.u.n >= b.u.n) : (j2_to_num(a) >= j2_to_num(b))); break; }
    case OP_EQ: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_bool(j2_loose_eq(a, b)); break; }
    case OP_NE: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_bool(!j2_loose_eq(a, b)); break; }
    case OP_EEE: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_bool((a.kind == J2_NUM && b.kind == J2_NUM) ? (a.u.n == b.u.n) : j2_strict_eq(a, b)); break; }
    case OP_NEE: { struct j2_val b = fr.stack[--fr.sp], a = fr.stack[fr.sp - 1u]; fr.stack[fr.sp - 1u] = j2_v_bool((a.kind == J2_NUM && b.kind == J2_NUM) ? (a.u.n != b.u.n) : !j2_strict_eq(a, b)); break; }
    case OP_INSTANCEOF: {
      struct j2_val rhs = fr.stack[--fr.sp], lhs = fr.stack[fr.sp - 1u];
      struct j2_obj *cp = lhs.kind == J2_OBJ ? ((struct j2_obj *)lhs.u.ptr)->proto : NULL;
      int matched = 0, d = 0;
      if (rhs.kind == J2_FN) { struct j2_obj *want = ((struct j2_fn *)rhs.u.ptr)->prototype; while (cp && d++ < 16) { if (cp == want) { matched = 1; break; } cp = cp->proto; } }
      fr.stack[fr.sp - 1u] = j2_v_bool(matched); break;
    }
    case OP_IN: {
      struct j2_val rhs = fr.stack[--fr.sp], lhs = fr.stack[fr.sp - 1u]; struct j2_str *ks = j2_to_str(vm, lhs);
      fr.stack[fr.sp - 1u] = j2_v_bool(ks && rhs.kind == J2_OBJ && rhs.u.ptr && j2_obj_get_raw((struct j2_obj *)rhs.u.ptr, ks->data, ks->len, NULL, NULL)); break;
    }
    case OP_JMP: pc = in->b; break;
    case OP_JMP_IF_FALSE: if (!bc_is_truthy(fr.stack[--fr.sp])) pc = in->b; break;
    case OP_JMP_IF_TRUE: if (bc_is_truthy(fr.stack[--fr.sp])) pc = in->b; break;
    case OP_JMP_IF_FALSE_K: if (!bc_is_truthy(fr.stack[fr.sp - 1u])) pc = in->b; else fr.sp--; break;
    case OP_JMP_IF_TRUE_K: if (bc_is_truthy(fr.stack[fr.sp - 1u])) pc = in->b; else fr.sp--; break;
    case OP_JMP_IF_NN_K: { struct j2_val v = fr.stack[fr.sp - 1u]; if (v.kind != J2_NULL && v.kind != J2_UNDEF) pc = in->b; else fr.sp--; break; }
    case OP_JMP_IF_NULLISH_U: { struct j2_val v = fr.stack[fr.sp - 1u]; if (v.kind == J2_NULL || v.kind == J2_UNDEF) { fr.stack[fr.sp - 1u] = j2_v_undef(); pc = in->b; } break; }
    case OP_CALL: {
      uint16_t ac = in->a; uint32_t base = fr.sp - ac - 1u;
      struct j2_val r = j2_call(vm, fr.stack[base], j2_v_undef(), fr.stack + base + 1u, ac);
      fr.sp = base; fr.stack[fr.sp++] = r; break;
    }
    case OP_CALL_SPREAD: {
      struct j2_val sv = fr.stack[--fr.sp];
      struct j2_arr *a = (sv.kind == J2_ARR && sv.u.ptr) ? (struct j2_arr *)sv.u.ptr : NULL;
      fr.stack[fr.sp - 1u] = j2_call(vm, fr.stack[fr.sp - 1u], j2_v_undef(), (a && a->items) ? a->items : NULL, (a && a->items) ? (a->len < 64u ? a->len : 64u) : 0u); break;
    }
    case OP_CALL_METHOD: {
      uint16_t ac = in->a; uint32_t base = fr.sp - ac - 1u; const struct j2_bc_str *s = &bc->strs[in->b];
      struct j2_val r = j2_call_method(vm, fr.stack[base], bc->str_buf + s->off, s->len, fr.stack + base + 1u, ac);
      fr.sp = base; fr.stack[fr.sp++] = r; break;
    }
    case OP_CALL_METHOD_SPREAD: {
      struct j2_val sv = fr.stack[--fr.sp]; const struct j2_bc_str *s = &bc->strs[in->b];
      struct j2_arr *a = (sv.kind == J2_ARR && sv.u.ptr) ? (struct j2_arr *)sv.u.ptr : NULL;
      fr.stack[fr.sp - 1u] = j2_call_method(vm, fr.stack[fr.sp - 1u], bc->str_buf + s->off, s->len, (a && a->items) ? a->items : NULL, (a && a->items) ? (a->len < 64u ? a->len : 64u) : 0u); break;
    }
    case OP_NEW: {
      uint16_t ac = in->a; uint32_t base = fr.sp - ac - 1u;
      struct j2_val r = j2_construct(vm, fr.stack[base], fr.stack + base + 1u, ac);
      fr.sp = base; fr.stack[fr.sp++] = r; break;
    }
    case OP_NEW_SPREAD: {
      struct j2_val sv = fr.stack[--fr.sp];
      struct j2_arr *a = (sv.kind == J2_ARR && sv.u.ptr) ? (struct j2_arr *)sv.u.ptr : NULL;
      fr.stack[fr.sp - 1u] = j2_construct(vm, fr.stack[fr.sp - 1u], (a && a->items) ? a->items : NULL, (a && a->items) ? (a->len < 64u ? a->len : 64u) : 0u); break;
    }
    case OP_TRY_PUSH:
      if (fr.try_sp < BC_MAX_TRIES) {
        const struct j2_bc_try *t = &bc->tries[in->b]; struct j2_bc_try_rt *h = &fr.try_stk[fr.try_sp++];
        h->catch_pc = t->catch_pc; h->finally_pc = t->finally_pc; h->sp = fr.sp; h->env_sp = fr.env_sp;
        h->has_catch = t->has_catch; h->has_finally = t->has_finally;
        h->in_finally = 0u; h->pend_flow = 0u; h->pend_val = j2_v_undef();
      }
      break;
    case OP_TRY_POP: if (fr.try_sp > 0u) fr.try_sp--; break;
    case OP_FIN_ENTER:
      if (fr.try_sp > 0u) { struct j2_bc_try_rt *h = &fr.try_stk[fr.try_sp - 1u]; h->has_catch = 0u; h->in_finally = 1u; h->pend_flow = 0u; }
      break;
    case OP_FIN_END:
      if (fr.try_sp > 0u) {
        struct j2_bc_try_rt dh = fr.try_stk[--fr.try_sp];
        if (dh.pend_flow == 4u) j2_throw(vm, dh.pend_val);
        else if (dh.pend_flow == 1u) { res = dh.pend_val; goto do_ret; }
      }
      break;
    case OP_THROW: j2_throw(vm, fr.stack[--fr.sp]); break;
    case OP_CATCH_VAL: fr.stack[fr.sp++] = fr.caught_val; break;
    case OP_ITER_PUSH:
      if (fr.iter_sp < BC_MAX_ITERS) {
        fr.iter_stk[fr.iter_sp].arr = bc_build_iter(vm, fr.stack[--fr.sp], in->aux);
        fr.iter_stk[fr.iter_sp].idx = 0u; fr.iter_sp++;
      }
      break;
    case OP_ITER_NEXT:
      if (fr.iter_sp > 0u) {
        struct j2_bc_iter_rt *it = &fr.iter_stk[fr.iter_sp - 1u];
        if (it->arr && it->idx < it->arr->len) fr.stack[fr.sp++] = it->arr->items[it->idx++];
        else { fr.iter_sp--; pc = in->b; }
      } else pc = in->b;
      break;
    case OP_ITER_POP: if (fr.iter_sp > 0u) fr.iter_sp--; break;
    case OP_PUSH_ENV:
      if (fr.env_sp + 1u < BC_MAX_ENVS + 2u) { env = j2_env_new(vm, env); fr.env_stk[++fr.env_sp] = env; }
      break;
    case OP_POP_ENV: if (fr.env_sp > 0u) env = fr.env_stk[--fr.env_sp]; break;
    case OP_MAKE_FN: fr.stack[fr.sp++] = j2_v_fn(bc_make_fn(vm, bc, in->b, env)); break;
    case OP_MAKE_CLASS: {
      struct j2_fn *sfn = NULL, *cfn; struct j2_obj *sproto = NULL;
      if (in->aux & 1u) {
        struct j2_val sv = fr.stack[--fr.sp];
        if (sv.kind == J2_FN) { sfn = (struct j2_fn *)sv.u.ptr; sproto = sfn->prototype; }
      }
      cfn = (in->b != UINT32_MAX) ? bc_make_fn(vm, bc, in->b, env) : j2_fn_new(vm);
      if (cfn) {
        if (in->b == UINT32_MAX) { cfn->closure = env; cfn->body_src = ""; }
        cfn->prototype = j2_obj_new(vm, sproto); cfn->super_ctor = sproto; cfn->super_ctor_fn = sfn;
        if (!(in->aux & 2u)) { const struct j2_bc_str *ns = &bc->strs[in->a]; cfn->name = j2_str_new(vm, bc->str_buf + ns->off, ns->len); }
      }
      fr.stack[fr.sp++] = j2_v_fn(cfn); break;
    }
    case OP_CLASS_METHOD: {
      struct j2_val mv = fr.stack[--fr.sp], cv = fr.stack[fr.sp - 1u];
      const struct j2_bc_str *ms = &bc->strs[in->b];
      if (cv.kind == J2_FN && cv.u.ptr) {
        struct j2_fn *cfn = (struct j2_fn *)cv.u.ptr;
        if (in->aux) { if (!cfn->static_obj) cfn->static_obj = j2_obj_new(vm, NULL); j2_obj_set(vm, cfn->static_obj, bc->str_buf + ms->off, ms->len, mv); }
        else j2_obj_set(vm, cfn->prototype, bc->str_buf + ms->off, ms->len, mv);
      }
      break;
    }
    case OP_CHARGE: (void)j2_charge(vm); break;
    case OP_RET: res = fr.stack[--fr.sp]; goto do_ret;
    case OP_RET_UNDEF: res = j2_v_undef(); goto do_ret;
    }
    continue;
  do_ret:
    while (fr.try_sp > 0u) {
      struct j2_bc_try_rt *h = &fr.try_stk[fr.try_sp - 1u];
      if (h->in_finally) { fr.try_sp--; continue; }
      if (h->has_finally) {
        fr.sp = h->sp; fr.env_sp = h->env_sp; env = fr.env_stk[fr.env_sp];
        h->has_catch = 0u; h->in_finally = 1u; h->pend_flow = 1u; h->pend_val = res;
        pc = h->finally_pc; goto next_ins;
      }
      fr.try_sp--;
    }
    goto done;
  next_ins:
    continue;
  }
done:
  vm->gc_lock--;
  vm->bc_top = fr.prev;
  if (heap_frame) j2_raw_free(vm, slab, (size_t)(need ? need : 1u) * sizeof(*slab));
  else vm->bc_sp = saved_bc_sp;
  if (out) *out = res;
  return 0;
}

int j2_bc_call_fn(struct j2_vm *vm, struct j2_fn *f, struct j2_val this_v,
                  const struct j2_val *args, size_t argc, struct j2_val *out) {
  struct j2_env *saved_env; struct j2_val saved_this, eff_this, comb_args[32], res = j2_v_undef();
  struct j2_obj *saved_sp; struct j2_fn *saved_sc;
  const struct j2_val *eff_args = args; size_t eff_argc = argc, i; int saved_flow;
  if (!vm || !f || f->bc_tried == 2u || f->is_bound_nat) return 0;
  if (f->bc_tried == 0u) {
    f->bc = j2_bc_compile_fn(vm, f); f->bc_tried = f->bc ? 1u : 2u;
    if (!f->bc) return 0;
  }
  if (f->bound_argc > 0u) {
    eff_argc = 0u;
    for (i = 0u; i < f->bound_argc && eff_argc < 32u; ++i) comb_args[eff_argc++] = f->bound_args[i];
    for (i = 0u; i < argc && eff_argc < 32u; ++i) comb_args[eff_argc++] = args[i];
    eff_args = comb_args;
  }
  saved_env = vm->cur_env; saved_this = vm->cur_this; saved_sp = vm->cur_super_proto; saved_sc = vm->cur_super_ctor; saved_flow = vm->flow;
  eff_this = f->is_arrow ? saved_this : (f->has_bound_this ? f->bound_this : this_v);
  vm->depth++; vm->cur_env = f->closure ? f->closure : vm->global_env; vm->cur_this = eff_this; vm->flow = 0;
  if (j2_charge(vm)) (void)j2_bc_run(vm, f->bc, f->closure ? f->closure : vm->global_env, eff_this, eff_args, eff_argc, &res);
  if (vm->flow == 4) {
    struct j2_val err = vm->thrown_val;
    vm->cur_env = saved_env; vm->cur_this = saved_this; vm->cur_super_proto = saved_sp; vm->cur_super_ctor = saved_sc; vm->depth--;
    if (f->is_async) {
      struct j2_promise *p = j2_promise_new(vm); struct j2_val pv;
      vm->flow = saved_flow;
      if (p) { j2_promise_reject(vm, p, err); pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr; *out = pv; }
      else *out = j2_v_undef();
    } else *out = j2_v_undef();
    return 1;
  }
  vm->flow = saved_flow; vm->cur_env = saved_env; vm->cur_this = saved_this; vm->cur_super_proto = saved_sp; vm->cur_super_ctor = saved_sc; vm->depth--;
  if (f->is_async) {
    struct j2_promise *p = j2_promise_new(vm); struct j2_val pv;
    if (p) { j2_promise_resolve(vm, p, res); pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr; *out = pv; }
    else *out = j2_v_undef();
  } else *out = res;
  return 1;
}

int j2_bc_eval_script(struct j2_vm *vm, struct j2_script_chunk *sc, struct j2_val *out) {
  struct j2_lx lx; struct j2_bc *bc;
  if (!vm || !sc || !sc->tb) return 0;
  memset(&lx, 0, sizeof(lx));
  lx.s = sc->buf; lx.len = sc->len; lx.allow_re = 1;
  lx.tb = sc->tb; lx.tpos = 0u; lx.tend = sc->tb->count;
  j2_lx_next(&lx);
  bc = j2_bc_compile_script(vm, &lx);
  if (!bc) return 0;
  vm->flow = 0; vm->flow_val = j2_v_undef(); vm->has_error = 0; vm->steps = 0u;
  (void)j2_bc_run(vm, bc, vm->global_env, j2_v_obj(vm->window_obj), NULL, 0u, out);
  j2_drain_microtasks(vm);
  return 1;
}
