/*
 * CapyJS 2.0: Lexical environments, error throwing, and console append.
 * Split from capy_js2_heap.c to keep every translation unit <= 900 LOC.
 */
#include "capy_js2.h"

#include <string.h>

static uint32_t j2_hash(const char *s, size_t len) {
  uint32_t h = 2166136261u;
  size_t i;
  for (i = 0u; i < len; ++i) { h ^= (uint8_t)s[i]; h *= 16777619u; }
  return h;
}

static void j2_env_grow(struct j2_vm *vm, struct j2_env *e) {
  size_t ncap = e->cap * 2u, i;
  struct j2_env_slot *ns = (struct j2_env_slot *)j2_raw_alloc(vm, ncap * sizeof(*ns));
  if (!ns) return;
  for (i = 0u; i < e->cap; ++i) {
    if (e->slots[i].used && e->slots[i].name) {
      size_t slot = j2_hash(e->slots[i].name->data, e->slots[i].name->len) & (ncap - 1u);
      while (ns[slot].used) slot = (slot + 1u) & (ncap - 1u);
      ns[slot] = e->slots[i];
    }
  }
  j2_raw_free(vm, e->slots, e->cap * sizeof(*e->slots));
  vm->gc_bytes += (ncap - e->cap) * sizeof(*ns);
  e->slots = ns;
  e->cap = ncap;
}

void j2_env_def(struct j2_vm *vm, struct j2_env *env, const char *name,
                size_t nlen, struct j2_val v, int is_const) {
  size_t slot, i;
  if (!env || !env->slots || env->cap == 0u) return;
  if ((env->count + 1u) * 4u >= env->cap * 3u) j2_env_grow(vm, env);
  slot = j2_hash(name, nlen) & (env->cap - 1u);
  for (i = 0u; i < env->cap; ++i) {
    size_t idx = (slot + i) & (env->cap - 1u);
    if (!env->slots[idx].used) {
      struct j2_str *ns = j2_str_new(vm, name, nlen);
      if (!ns) return;
      env->slots[idx].used = 1u;
      env->slots[idx].name = ns;
      env->slots[idx].val = v;
      env->slots[idx].is_const = (uint8_t)(is_const ? 1 : 0);
      env->count++;
      return;
    }
    if (env->slots[idx].name && env->slots[idx].name->len == nlen &&
        memcmp(env->slots[idx].name->data, name, nlen) == 0) {
      env->slots[idx].val = v;
      env->slots[idx].is_const = (uint8_t)(is_const ? 1 : 0);
      return;
    }
  }
}

int j2_env_assign(struct j2_vm *vm, struct j2_env *env, const char *name,
                  size_t nlen, struct j2_val v) {
  struct j2_env *e = env;
  while (e) {
    size_t slot, i;
    if (!e->slots || e->cap == 0u) { e = e->parent; continue; }
    slot = j2_hash(name, nlen) & (e->cap - 1u);
    for (i = 0u; i < e->cap; ++i) {
      size_t idx = (slot + i) & (e->cap - 1u);
      if (!e->slots[idx].used) break;
      if (e->slots[idx].name && e->slots[idx].name->len == nlen &&
          memcmp(e->slots[idx].name->data, name, nlen) == 0) {
        if (e->slots[idx].is_const) {
          j2_throw_err(vm, "TypeError", "Assignment to constant variable");
          return 1;
        }
        e->slots[idx].val = v;
        return 1;
      }
    }
    e = e->parent;
  }
  return 0;
}

int j2_env_get(struct j2_env *env, const char *name, size_t nlen,
               struct j2_val *out) {
  struct j2_env *e = env;
  while (e) {
    size_t slot, i;
    if (!e->slots || e->cap == 0u) { e = e->parent; continue; }
    slot = j2_hash(name, nlen) & (e->cap - 1u);
    for (i = 0u; i < e->cap; ++i) {
      size_t idx = (slot + i) & (e->cap - 1u);
      if (!e->slots[idx].used) break;
      if (e->slots[idx].name && e->slots[idx].name->len == nlen &&
          memcmp(e->slots[idx].name->data, name, nlen) == 0) {
        if (out) *out = e->slots[idx].val;
        return 1;
      }
    }
    e = e->parent;
  }
  return 0;
}

void j2_throw(struct j2_vm *vm, struct j2_val v) {
  vm->flow = 4;
  vm->thrown_val = v;
  vm->has_error = 1;
}

void j2_throw_err(struct j2_vm *vm, const char *type, const char *msg) {
  struct j2_obj *e = j2_obj_new(vm, NULL);
  if (e) {
    e->is_error = 1u;
    j2_obj_set_c(vm, e, "name", j2_v_str(j2_str_c(vm, type)));
    j2_obj_set_c(vm, e, "message", j2_v_str(j2_str_c(vm, msg)));
    j2_throw(vm, j2_v_obj(e));
  } else {
    j2_throw(vm, j2_v_str(j2_str_c(vm, msg)));
  }
  {
    size_t ml = j2_cstr_len(msg);
    if (ml >= sizeof(vm->last_error)) ml = sizeof(vm->last_error) - 1u;
    memcpy(vm->last_error, msg, ml);
    vm->last_error[ml] = '\0';
  }
}

void j2_console_append(struct j2_vm *vm, const char *s, size_t len) {
  size_t i;
  for (i = 0u; i < len && vm->console_len + 1u < J2_CONSOLE_MAX; ++i)
    vm->console_log[vm->console_len++] = s[i];
  vm->console_log[vm->console_len] = '\0';
}
