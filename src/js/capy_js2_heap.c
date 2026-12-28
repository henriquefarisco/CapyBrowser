/*
 * CapyJS 2.0: GC-managed dynamic heap, hash objects, arrays, closures, math,
 * and value conversions (pure freestanding C11, zero malloc/libm).
 */
#include "capy_js2.h"
#include "capy_js2_bc.h"

#include <string.h>

size_t j2_cstr_len(const char *s) {
  size_t n = 0u;
  if (!s) return 0u;
  while (s[n]) n++;
  return n;
}

int j2_str_eq_c(const struct j2_str *s, const char *lit) {
  size_t l;
  if (!s || !lit) return 0;
  l = j2_cstr_len(lit);
  return s->len == l && (l == 0u || memcmp(s->data, lit, l) == 0);
}

int j2_mem_eq_ci(const char *a, size_t alen, const char *b) {
  size_t i;
  for (i = 0u; i < alen; ++i) {
    char ca = a[i], cb = b[i];
    if (cb == '\0') return 0;
    if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
    if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
    if (ca != cb) return 0;
  }
  return b[alen] == '\0';
}

const char *j2_find_sub(const char *hay, size_t hlen, const char *needle,
                        size_t nlen) {
  size_t i, j;
  if (!hay || !needle || nlen == 0u || nlen > hlen) return NULL;
  for (i = 0u; i + nlen <= hlen; ++i) {
    if (hay[i] != needle[0]) continue;
    for (j = 1u; j < nlen && hay[i + j] == needle[j]; ++j) {}
    if (j == nlen) return hay + i;
  }
  return NULL;
}

void *j2_raw_alloc(struct j2_vm *vm, size_t size) {
  void *p;
  if (!vm || !vm->hooks.alloc || size == 0u) return NULL;
  p = vm->hooks.alloc(vm->hooks.user_ctx, size);
  if (p) memset(p, 0, size);
  return p;
}

void j2_raw_free(struct j2_vm *vm, void *p, size_t size) {
  if (!vm || !vm->hooks.free || !p) return;
  vm->hooks.free(vm->hooks.user_ctx, p, size);
}

static void *j2_gc_alloc(struct j2_vm *vm, enum j2_val_kind kind, size_t size) {
  struct j2_gc_hdr *h;
  h = (struct j2_gc_hdr *)j2_raw_alloc(vm, size);
  if (!h && vm->gc_lock == 0u) {
    j2_gc(vm);
    h = (struct j2_gc_hdr *)j2_raw_alloc(vm, size);
  }
  if (!h) {
    if (!vm->has_error) {
      vm->has_error = 1;
      memcpy(vm->last_error, "Out of memory", 14u);
    }
    return NULL;
  }
  h->kind = kind;
  h->marked = 0u;
  h->alloc_size = size;
  h->next = vm->gc_head;
  vm->gc_head = h;
  vm->gc_bytes += size;
  vm->gc_allocs++;
  return h;
}

static void j2_gc_mark_obj(struct j2_gc_hdr *h);

static int j2_val_is_gc(struct j2_val v) {
  return (v.kind == J2_STR || v.kind == J2_OBJ || v.kind == J2_ARR ||
          v.kind == J2_FN || v.kind == J2_ENV || v.kind == J2_PROMISE ||
          v.kind == J2_REGEX || v.kind == J2_MAP || v.kind == J2_SET ||
          v.kind == J2_TYPED);
}

static void j2_gc_mark_val(struct j2_val v) {
  if (j2_val_is_gc(v) && v.u.ptr) j2_gc_mark_obj(v.u.ptr);
}

static size_t j2_typed_stride(int elem_kind) {
  return elem_kind == 5 ? 4u : (size_t)(elem_kind > 0 ? elem_kind : 1);
}

static void j2_gc_mark_obj(struct j2_gc_hdr *h) {
  size_t i;
  if (!h || h->marked) return;
  h->marked = 1u;
  switch (h->kind) {
  case J2_OBJ: {
    struct j2_obj *o = (struct j2_obj *)h;
    if (o->proto) j2_gc_mark_obj(&o->proto->hdr);
    if (o->backing) j2_gc_mark_obj(&o->backing->hdr);
    if (o->props) for (i = 0u; i < o->cap; ++i) {
      if (o->props[i].used) {
        if (o->props[i].key) j2_gc_mark_obj(&o->props[i].key->hdr);
        j2_gc_mark_val(o->props[i].val);
        if (o->props[i].has_get) j2_gc_mark_val(o->props[i].getter);
        if (o->props[i].has_set) j2_gc_mark_val(o->props[i].setter);
      }
    }
    break;
  }
  case J2_ARR: {
    struct j2_arr *a = (struct j2_arr *)h;
    if (a->items) for (i = 0u; i < a->len; ++i) j2_gc_mark_val(a->items[i]);
    break;
  }
  case J2_ENV: {
    struct j2_env *e = (struct j2_env *)h;
    if (e->parent) j2_gc_mark_obj(&e->parent->hdr);
    if (e->slots) for (i = 0u; i < e->cap; ++i) {
      if (e->slots[i].used) {
        if (e->slots[i].name) j2_gc_mark_obj(&e->slots[i].name->hdr);
        j2_gc_mark_val(e->slots[i].val);
      }
    }
    break;
  }
  case J2_FN: {
    struct j2_fn *f = (struct j2_fn *)h;
    if (f->name) j2_gc_mark_obj(&f->name->hdr);
    if (f->closure) j2_gc_mark_obj(&f->closure->hdr);
    if (f->prototype) j2_gc_mark_obj(&f->prototype->hdr);
    if (f->super_ctor) j2_gc_mark_obj(&f->super_ctor->hdr);
    if (f->static_obj) j2_gc_mark_obj(&f->static_obj->hdr);
    if (f->params) for (i = 0u; i < f->param_count; ++i) {
      if (f->params[i]) j2_gc_mark_obj(&f->params[i]->hdr);
    }
    if (f->has_bound_this) j2_gc_mark_val(f->bound_this);
    if (f->bound_args) for (i = 0u; i < f->bound_argc; ++i) j2_gc_mark_val(f->bound_args[i]);
    break;
  }
  case J2_PROMISE: {
    struct j2_promise *p = (struct j2_promise *)h;
    j2_gc_mark_val(p->value);
    if (p->waiters) for (i = 0u; i < p->waiter_count; ++i) {
      j2_gc_mark_val(p->waiters[i].on_fulfill);
      j2_gc_mark_val(p->waiters[i].on_reject);
      if (p->waiters[i].next_promise)
        j2_gc_mark_obj(&p->waiters[i].next_promise->hdr);
    }
    break;
  }
  case J2_REGEX: {
    struct j2_regex *r = (struct j2_regex *)h;
    if (r->pattern) j2_gc_mark_obj(&r->pattern->hdr);
    break;
  }
  case J2_MAP:
  case J2_SET: {
    struct j2_map *m = (struct j2_map *)h;
    if (!m->is_weak && m->entries) for (i = 0u; i < m->cap; ++i) {
      if (m->entries[i].used) {
        j2_gc_mark_val(m->entries[i].key);
        j2_gc_mark_val(m->entries[i].val);
      }
    }
    break;
  }
  default:
    break;
  }
}

static void j2_gc_free_one(struct j2_vm *vm, struct j2_gc_hdr *h) {
  switch (h->kind) {
  case J2_OBJ: {
    struct j2_obj *o = (struct j2_obj *)h;
    if (o->props) { size_t b = o->cap * sizeof(*o->props); if (vm->gc_bytes >= b) vm->gc_bytes -= b; j2_raw_free(vm, o->props, b); }
    break;
  }
  case J2_ARR: {
    struct j2_arr *a = (struct j2_arr *)h;
    if (a->items) { size_t b = a->cap * sizeof(*a->items); if (vm->gc_bytes >= b) vm->gc_bytes -= b; j2_raw_free(vm, a->items, b); }
    break;
  }
  case J2_ENV: {
    struct j2_env *e = (struct j2_env *)h;
    if (e->slots) { size_t b = e->cap * sizeof(*e->slots); if (vm->gc_bytes >= b) vm->gc_bytes -= b; j2_raw_free(vm, e->slots, b); }
    break;
  }
  case J2_FN: {
    struct j2_fn *f = (struct j2_fn *)h;
    if (f->params) j2_raw_free(vm, f->params, f->param_count * sizeof(*f->params));
    if (f->def_src) j2_raw_free(vm, f->def_src, f->param_count * sizeof(*f->def_src));
    if (f->def_len) j2_raw_free(vm, f->def_len, f->param_count * sizeof(*f->def_len));
    if (f->bound_args) j2_raw_free(vm, f->bound_args, f->bound_argc * sizeof(*f->bound_args));
    break;
  }
  case J2_PROMISE: {
    struct j2_promise *p = (struct j2_promise *)h;
    if (p->waiters) j2_raw_free(vm, p->waiters, p->waiter_cap * sizeof(*p->waiters));
    break;
  }
  case J2_MAP:
  case J2_SET: {
    struct j2_map *m = (struct j2_map *)h;
    if (m->entries) { size_t b = m->cap * sizeof(*m->entries); if (vm->gc_bytes >= b) vm->gc_bytes -= b; j2_raw_free(vm, m->entries, b); }
    break;
  }
  case J2_TYPED: {
    struct j2_typed *t = (struct j2_typed *)h;
    if (t->bytes) { size_t b = t->len * j2_typed_stride(t->elem_kind); if (vm->gc_bytes >= b) vm->gc_bytes -= b; j2_raw_free(vm, t->bytes, b); }
    break;
  }
  default:
    break;
  }
  if (vm->gc_bytes >= h->alloc_size) vm->gc_bytes -= h->alloc_size;
  j2_raw_free(vm, h, h->alloc_size);
}

void j2_gc(struct j2_vm *vm) {
  struct j2_gc_hdr **pp, *h;
  size_t i;
  if (!vm || vm->gc_lock > 0u) return;
  if (vm->global_env) j2_gc_mark_obj(&vm->global_env->hdr);
  if (vm->cur_env) j2_gc_mark_obj(&vm->cur_env->hdr);
  j2_gc_mark_val(vm->cur_this);
  j2_gc_mark_val(vm->flow_val);
  j2_gc_mark_val(vm->thrown_val);
  if (vm->obj_proto) j2_gc_mark_obj(&vm->obj_proto->hdr);
  if (vm->arr_proto) j2_gc_mark_obj(&vm->arr_proto->hdr);
  if (vm->str_proto) j2_gc_mark_obj(&vm->str_proto->hdr);
  if (vm->fn_proto) j2_gc_mark_obj(&vm->fn_proto->hdr);
  if (vm->num_proto) j2_gc_mark_obj(&vm->num_proto->hdr);
  if (vm->bool_proto) j2_gc_mark_obj(&vm->bool_proto->hdr);
  if (vm->regex_proto) j2_gc_mark_obj(&vm->regex_proto->hdr);
  if (vm->obj_ns) j2_gc_mark_obj(&vm->obj_ns->hdr);
  if (vm->arr_ns) j2_gc_mark_obj(&vm->arr_ns->hdr);
  if (vm->cur_super_proto) j2_gc_mark_obj(&vm->cur_super_proto->hdr);
  if (vm->cur_super_ctor) j2_gc_mark_obj(&vm->cur_super_ctor->hdr);
  if (vm->window_obj) j2_gc_mark_obj(&vm->window_obj->hdr);
  if (vm->doc_obj) j2_gc_mark_obj(&vm->doc_obj->hdr);
  if (vm->location_obj) j2_gc_mark_obj(&vm->location_obj->hdr);
  if (vm->history_obj) j2_gc_mark_obj(&vm->history_obj->hdr);
  if (vm->navigator_obj) j2_gc_mark_obj(&vm->navigator_obj->hdr);
  if (vm->console_obj) j2_gc_mark_obj(&vm->console_obj->hdr);
  if (vm->math_obj) j2_gc_mark_obj(&vm->math_obj->hdr);
  if (vm->promise_ns) j2_gc_mark_obj(&vm->promise_ns->hdr);
  if (vm->date_ns) j2_gc_mark_obj(&vm->date_ns->hdr);
  if (vm->str_ns) j2_gc_mark_obj(&vm->str_ns->hdr);
  if (vm->local_storage) j2_gc_mark_obj(&vm->local_storage->hdr);
  if (vm->session_storage) j2_gc_mark_obj(&vm->session_storage->hdr);
  for (i = 0u; i < 32u; ++i)
    if (vm->timers[i].active) j2_gc_mark_val(vm->timers[i].fn);
  for (i = 0u; i < 16u; ++i)
    if (vm->rafs[i].active) j2_gc_mark_val(vm->rafs[i].fn);
  for (i = 0u; i < 64u; ++i)
    if (vm->listeners[i].active) j2_gc_mark_val(vm->listeners[i].fn);
  for (i = 0u; i < 16u; ++i)
    if (vm->observers[i].active) j2_gc_mark_val(vm->observers[i].cb);
  for (i = 0u; i < vm->shadow_host_count && i < J2_SHADOW_HOSTS_MAX; ++i)
    if (vm->shadow_sr_objs[i]) j2_gc_mark_obj(&vm->shadow_sr_objs[i]->hdr);
  j2_worker_gc_mark(vm, j2_gc_mark_val);
  j2_bc_gc_mark(vm, j2_gc_mark_val);
  for (i = vm->mtask_head; i != vm->mtask_tail; i = (i + 1u) & 127u) {
    j2_gc_mark_val(vm->mtasks[i].fn);
    j2_gc_mark_val(vm->mtasks[i].arg);
  }
  /* Ephemeron pass: keep WeakMap values alive while their key is live. */
  {
    int changed = 1;
    while (changed) {
      changed = 0;
      for (h = vm->gc_head; h; h = h->next) {
        if (h->marked && h->kind == J2_MAP) {
          struct j2_map *m = (struct j2_map *)h;
          if (m->is_weak && m->entries) for (i = 0u; i < m->cap; ++i) {
            if (m->entries[i].used && j2_val_is_gc(m->entries[i].key) &&
                m->entries[i].key.u.ptr && m->entries[i].key.u.ptr->marked &&
                j2_val_is_gc(m->entries[i].val) && m->entries[i].val.u.ptr &&
                !m->entries[i].val.u.ptr->marked) {
              j2_gc_mark_val(m->entries[i].val);
              changed = 1;
            }
          }
        }
      }
    }
    for (h = vm->gc_head; h; h = h->next) {
      if (h->marked && (h->kind == J2_MAP || h->kind == J2_SET)) {
        struct j2_map *m = (struct j2_map *)h;
        if (m->is_weak && m->entries) for (i = 0u; i < m->cap; ++i) {
          if (m->entries[i].used &&
              (!j2_val_is_gc(m->entries[i].key) || !m->entries[i].key.u.ptr ||
               !m->entries[i].key.u.ptr->marked)) {
            m->entries[i].used = 0u;
            if (m->count > 0u) m->count--;
          }
        }
      }
    }
  }
  pp = &vm->gc_head;
  while (*pp) {
    h = *pp;
    if (!h->marked) {
      *pp = h->next;
      j2_gc_free_one(vm, h);
    } else {
      h->marked = 0u;
      pp = &h->next;
    }
  }
}

void j2_gc_safepoint(struct j2_vm *vm) {
  size_t thr;
  if (!vm || vm->gc_lock > 0u) return;
  thr = vm->gc_threshold ? vm->gc_threshold : (8u * 1024u * 1024u);
  if (vm->gc_bytes >= thr) j2_gc(vm);
}

struct j2_str *j2_str_new(struct j2_vm *vm, const char *s, size_t len) {
  struct j2_str *st = (struct j2_str *)j2_gc_alloc(vm, J2_STR, sizeof(*st) + len);
  if (!st) return NULL;
  st->len = len;
  if (s && len > 0u) memcpy(st->data, s, len);
  st->data[len] = '\0';
  return st;
}

struct j2_str *j2_str_c(struct j2_vm *vm, const char *s) {
  return j2_str_new(vm, s ? s : "", j2_cstr_len(s));
}

struct j2_str *j2_str_cat(struct j2_vm *vm, const struct j2_str *a,
                          const struct j2_str *b) {
  size_t la = a ? a->len : 0u, lb = b ? b->len : 0u;
  struct j2_str *st = (struct j2_str *)j2_gc_alloc(vm, J2_STR, sizeof(*st) + la + lb);
  if (!st) return NULL;
  st->len = la + lb;
  if (la > 0u) memcpy(st->data, a->data, la);
  if (lb > 0u) memcpy(st->data + la, b->data, lb);
  st->data[la + lb] = '\0';
  return st;
}

struct j2_obj *j2_obj_new(struct j2_vm *vm, struct j2_obj *proto) {
  struct j2_obj *o = (struct j2_obj *)j2_gc_alloc(vm, J2_OBJ, sizeof(*o));
  if (!o) return NULL;
  o->proto = proto ? proto : vm->obj_proto;
  o->cap = 8u;
  o->props = (struct j2_prop *)j2_raw_alloc(vm, o->cap * sizeof(*o->props));
  if (!o->props) { o->cap = 0u; return NULL; }
  vm->gc_bytes += o->cap * sizeof(*o->props);
  o->dom_node = CAPY_DOM_NONE;
  return o;
}

struct j2_arr *j2_arr_new(struct j2_vm *vm, size_t cap) {
  struct j2_arr *a = (struct j2_arr *)j2_gc_alloc(vm, J2_ARR, sizeof(*a));
  if (!a) return NULL;
  if (cap < 8u) cap = 8u;
  a->cap = cap;
  a->items = (struct j2_val *)j2_raw_alloc(vm, cap * sizeof(*a->items));
  if (!a->items) { a->cap = 0u; return NULL; }
  vm->gc_bytes += a->cap * sizeof(*a->items);
  return a;
}

struct j2_env *j2_env_new(struct j2_vm *vm, struct j2_env *parent) {
  struct j2_env *e = (struct j2_env *)j2_gc_alloc(vm, J2_ENV, sizeof(*e));
  if (!e) return NULL;
  e->parent = parent;
  e->cap = 8u;
  e->slots = (struct j2_env_slot *)j2_raw_alloc(vm, e->cap * sizeof(*e->slots));
  if (!e->slots) { e->cap = 0u; return NULL; }
  vm->gc_bytes += e->cap * sizeof(*e->slots);
  return e;
}

struct j2_fn *j2_fn_new(struct j2_vm *vm) {
  struct j2_fn *f = (struct j2_fn *)j2_gc_alloc(vm, J2_FN, sizeof(*f));
  if (!f) return NULL;
  f->rest_idx = -1;
  return f;
}

struct j2_promise *j2_promise_new(struct j2_vm *vm) {
  struct j2_promise *p = (struct j2_promise *)j2_gc_alloc(vm, J2_PROMISE, sizeof(*p));
  return p;
}

struct j2_regex *j2_regex_new(struct j2_vm *vm, const char *pat, size_t plen,
                              const char *flags, size_t flen) {
  struct j2_regex *r = (struct j2_regex *)j2_gc_alloc(vm, J2_REGEX, sizeof(*r));
  size_t i;
  if (!r) return NULL;
  r->pattern = j2_str_new(vm, pat, plen);
  for (i = 0u; i < flen; ++i) {
    if (flags[i] == 'i') r->flag_i = 1;
    else if (flags[i] == 'g') r->flag_g = 1;
    else if (flags[i] == 'm') r->flag_m = 1;
  }
  return r;
}

struct j2_map *j2_map_new(struct j2_vm *vm, int is_set) {
  struct j2_map *m = (struct j2_map *)j2_gc_alloc(vm, is_set ? J2_SET : J2_MAP, sizeof(*m));
  if (!m) return NULL;
  m->is_set = is_set;
  m->cap = 16u;
  m->entries = (struct j2_map_entry *)j2_raw_alloc(vm, m->cap * sizeof(*m->entries));
  if (!m->entries) { m->cap = 0u; return NULL; }
  vm->gc_bytes += m->cap * sizeof(*m->entries);
  return m;
}

struct j2_typed *j2_typed_new(struct j2_vm *vm, int elem_kind, size_t len) {
  struct j2_typed *t = (struct j2_typed *)j2_gc_alloc(vm, J2_TYPED, sizeof(*t));
  if (!t) return NULL;
  t->elem_kind = elem_kind;
  t->len = len;
  if (len > 0u) {
    size_t b = len * j2_typed_stride(elem_kind);
    t->bytes = (uint8_t *)j2_raw_alloc(vm, b);
    if (!t->bytes) { t->len = 0u; return NULL; }
    vm->gc_bytes += b;
  }
  return t;
}

struct j2_val j2_v_undef(void) { struct j2_val v; memset(&v, 0, sizeof(v)); v.kind = J2_UNDEF; return v; }
struct j2_val j2_v_null(void) { struct j2_val v; memset(&v, 0, sizeof(v)); v.kind = J2_NULL; return v; }
struct j2_val j2_v_bool(int b) { struct j2_val v; memset(&v, 0, sizeof(v)); v.kind = J2_BOOL; v.u.b = b ? 1 : 0; return v; }
struct j2_val j2_v_num(double n) { struct j2_val v; memset(&v, 0, sizeof(v)); v.kind = J2_NUM; v.u.n = n; return v; }
struct j2_val j2_v_str(struct j2_str *s) { struct j2_val v; memset(&v, 0, sizeof(v)); if (!s) return j2_v_undef(); v.kind = J2_STR; v.u.ptr = &s->hdr; return v; }
struct j2_val j2_v_obj(struct j2_obj *o) { struct j2_val v; memset(&v, 0, sizeof(v)); if (!o) return j2_v_null(); v.kind = J2_OBJ; v.u.ptr = &o->hdr; return v; }
struct j2_val j2_v_arr(struct j2_arr *a) { struct j2_val v; memset(&v, 0, sizeof(v)); if (!a) return j2_v_null(); v.kind = J2_ARR; v.u.ptr = &a->hdr; return v; }
struct j2_val j2_v_fn(struct j2_fn *f) { struct j2_val v; memset(&v, 0, sizeof(v)); if (!f) return j2_v_undef(); v.kind = J2_FN; v.u.ptr = &f->hdr; return v; }
struct j2_val j2_v_nat(uint16_t id, uint16_t aux, size_t node) {
  struct j2_val v; memset(&v, 0, sizeof(v)); v.kind = J2_NATFN;
  v.u.nat.id = id; v.u.nat.aux = aux; v.u.nat.node = node; return v;
}

int j2_isnan(double x) { return x != x; }
int j2_isinf(double x) { return !j2_isnan(x) && (x - x != 0.0); }
double j2_abs(double x) { return x < 0.0 ? -x : x; }

double j2_floor(double x) {
  int64_t i;
  if (j2_isnan(x) || j2_isinf(x) || x > 9e15 || x < -9e15) return x;
  i = (int64_t)x;
  return (double)((x < 0.0 && (double)i != x) ? (i - 1) : i);
}

double j2_ceil(double x) {
  double f = j2_floor(x);
  return (f == x) ? f : f + 1.0;
}

double j2_round(double x) { return j2_floor(x + 0.5); }

double j2_fmod(double x, double y) {
  if (y == 0.0 || j2_isnan(x) || j2_isnan(y)) return 0.0 / 0.0;
  return x - j2_floor(x / y) * y;
}

double j2_sqrt(double x) {
  double r;
  int i;
  if (x < 0.0) return 0.0 / 0.0;
  if (x == 0.0 || j2_isinf(x)) return x;
  r = (x >= 1.0) ? x : 1.0;
  for (i = 0; i < 40; ++i) r = 0.5 * (r + x / r);
  return r;
}

double j2_sin(double x) {
  double pi = 3.14159265358979323846, term, sum;
  int k;
  x = j2_fmod(x + pi, 2.0 * pi) - pi;
  term = x; sum = x;
  for (k = 1; k <= 9; ++k) {
    term *= -x * x / (double)((2 * k) * (2 * k + 1));
    sum += term;
  }
  return sum;
}

double j2_cos(double x) { return j2_sin(x + 1.57079632679489661923); }

double j2_exp(double x) {
  double sum = 1.0, term = 1.0;
  int k;
  if (x > 700.0) return 1.0 / 0.0;
  if (x < -700.0) return 0.0;
  for (k = 1; k <= 30; ++k) {
    term *= x / (double)k;
    sum += term;
  }
  return sum;
}

double j2_log(double x) {
  double y, term, sum;
  int k = 0, i;
  if (x <= 0.0) return x == 0.0 ? (-1.0 / 0.0) : (0.0 / 0.0);
  while (x > 2.0) { x *= 0.5; k++; }
  while (x < 0.5) { x *= 2.0; k--; }
  y = (x - 1.0) / (x + 1.0);
  term = y; sum = 0.0;
  for (i = 0; i < 16; ++i) {
    sum += term / (double)(2 * i + 1);
    term *= y * y;
  }
  return 2.0 * sum + (double)k * 0.69314718055994530942;
}

double j2_pow(double b, double e) {
  if (e == 0.0) return 1.0;
  if (j2_floor(e) == e && e >= -1000.0 && e <= 1000.0) {
    int neg = e < 0.0;
    int64_t n = (int64_t)(neg ? -e : e);
    double r = 1.0, base = b;
    while (n > 0) {
      if (n & 1) r *= base;
      base *= base;
      n >>= 1;
    }
    return neg ? (1.0 / r) : r;
  }
  if (b <= 0.0) return b == 0.0 ? 0.0 : (0.0 / 0.0);
  return j2_exp(e * j2_log(b));
}

double j2_rand(struct j2_vm *vm) {
  uint32_t x = vm->prng ? vm->prng : 0x6D2B79F5u;
  x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  vm->prng = x;
  return (double)(x & 0x00FFFFFFu) / 16777216.0;
}

int j2_parse_num(const char *s, size_t len, double *out) {
  size_t i = 0u;
  double sign = 1.0, val = 0.0, frac = 0.1;
  int any = 0;
  while (i < len && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++;
  if (i == len) { *out = 0.0; return 1; }
  if (s[i] == '-') { sign = -1.0; i++; }
  else if (s[i] == '+') { i++; }
  if (i + 1u < len && s[i] == '0' && (s[i + 1u] == 'x' || s[i + 1u] == 'X')) {
    i += 2u;
    while (i < len) {
      char c = s[i];
      int d = (c >= '0' && c <= '9') ? (c - '0')
            : (c >= 'a' && c <= 'f') ? (c - 'a' + 10)
            : (c >= 'A' && c <= 'F') ? (c - 'A' + 10) : -1;
      if (d < 0) break;
      val = val * 16.0 + (double)d;
      i++; any = 1;
    }
    if (!any) return 0;
    *out = sign * val;
    return 1;
  }
  while (i < len && s[i] >= '0' && s[i] <= '9') {
    val = val * 10.0 + (double)(s[i] - '0');
    i++; any = 1;
  }
  if (i < len && s[i] == '.') {
    i++;
    while (i < len && s[i] >= '0' && s[i] <= '9') {
      val += (double)(s[i] - '0') * frac;
      frac *= 0.1;
      i++; any = 1;
    }
  }
  if (!any) return 0;
  if (i < len && (s[i] == 'e' || s[i] == 'E')) {
    double es = 1.0, ev = 0.0;
    i++;
    if (i < len && s[i] == '-') { es = -1.0; i++; }
    else if (i < len && s[i] == '+') { i++; }
    while (i < len && s[i] >= '0' && s[i] <= '9') {
      ev = ev * 10.0 + (double)(s[i] - '0');
      i++;
    }
    val *= j2_pow(10.0, es * ev);
  }
  *out = sign * val;
  return 1;
}

size_t j2_fmt_num(double v, char *out, size_t cap) {
  size_t pos = 0u;
  if (cap < 2u) return 0u;
  if (j2_isnan(v)) { memcpy(out, "NaN", 4u); return 3u; }
  if (j2_isinf(v)) {
    const char *t = v < 0 ? "-Infinity" : "Infinity";
    size_t tl = j2_cstr_len(t);
    if (tl < cap) { memcpy(out, t, tl + 1u); return tl; }
    return 0u;
  }
  if (v == 0.0) { out[0] = '0'; out[1] = '\0'; return 1u; }
  if (v < 0.0) { out[pos++] = '-'; v = -v; }
  {
    int64_t ip = (int64_t)v;
    double fp = v - (double)ip;
    char tmp[32];
    int n = 0, i;
    if (ip == 0) tmp[n++] = '0';
    else {
      while (ip > 0 && n < 30) { tmp[n++] = (char)('0' + (ip % 10)); ip /= 10; }
    }
    while (n > 0 && pos + 1u < cap) out[pos++] = tmp[--n];
    if (fp > 1e-9 && pos + 2u < cap) {
      size_t last_nz;
      out[pos++] = '.';
      last_nz = pos;
      for (i = 0; i < 6 && pos + 1u < cap; ++i) {
        int d;
        fp *= 10.0;
        d = (int)fp;
        if (d > 9) d = 9;
        fp -= (double)d;
        out[pos++] = (char)('0' + d);
        if (d != 0) last_nz = pos;
      }
      pos = last_nz;
    }
  }
  out[pos] = '\0';
  return pos;
}

int j2_to_bool(struct j2_val v) {
  switch (v.kind) {
  case J2_UNDEF:
  case J2_NULL: return 0;
  case J2_BOOL: return v.u.b != 0;
  case J2_NUM: return v.u.n != 0.0 && !j2_isnan(v.u.n);
  case J2_STR: return v.u.ptr && ((struct j2_str *)v.u.ptr)->len > 0u;
  default: return 1;
  }
}

double j2_to_num(struct j2_val v) {
  double d = 0.0;
  switch (v.kind) {
  case J2_NUM: return v.u.n;
  case J2_BOOL: return v.u.b ? 1.0 : 0.0;
  case J2_NULL: return 0.0;
  case J2_STR: {
    struct j2_str *s = (struct j2_str *)v.u.ptr;
    if (!s) return 0.0;
    if (j2_parse_num(s->data, s->len, &d)) return d;
    return 0.0 / 0.0;
  }
  default: return 0.0 / 0.0;
  }
}

struct j2_str *j2_to_str(struct j2_vm *vm, struct j2_val v) {
  char buf[64];
  switch (v.kind) {
  case J2_STR: return v.u.ptr ? (struct j2_str *)v.u.ptr : j2_str_c(vm, "");
  case J2_UNDEF: return j2_str_c(vm, "undefined");
  case J2_NULL: return j2_str_c(vm, "null");
  case J2_BOOL: return j2_str_c(vm, v.u.b ? "true" : "false");
  case J2_NUM: return j2_str_new(vm, buf, j2_fmt_num(v.u.n, buf, sizeof(buf)));
  case J2_ARR: {
    struct j2_arr *a = (struct j2_arr *)v.u.ptr;
    struct j2_str *acc = j2_str_c(vm, "");
    size_t i;
    if (!a || !a->items || !acc) return acc;
    for (i = 0u; i < a->len; ++i) {
      if (i > 0u) { acc = j2_str_cat(vm, acc, j2_str_c(vm, ",")); if (!acc) break; }
      acc = j2_str_cat(vm, acc, j2_to_str(vm, a->items[i]));
      if (!acc) break;
    }
    return acc;
  }
  case J2_OBJ: {
    struct j2_obj *o = (struct j2_obj *)v.u.ptr;
    if (o && o->is_error) {
      struct j2_val msg = j2_obj_get(vm, o, "message", 7u);
      return j2_to_str(vm, msg);
    }
    return j2_str_c(vm, "[object Object]");
  }
  case J2_FN:
  case J2_NATFN: return j2_str_c(vm, "[Function]");
  default: return j2_str_c(vm, "[object]");
  }
}

int j2_strict_eq(struct j2_val a, struct j2_val b) {
  if (a.kind != b.kind) return 0;
  switch (a.kind) {
  case J2_UNDEF:
  case J2_NULL: return 1;
  case J2_BOOL: return a.u.b == b.u.b;
  case J2_NUM: return a.u.n == b.u.n;
  case J2_STR: {
    struct j2_str *sa = (struct j2_str *)a.u.ptr;
    struct j2_str *sb = (struct j2_str *)b.u.ptr;
    if (sa == sb) return 1;
    if (!sa || !sb || sa->len != sb->len) return 0;
    return memcmp(sa->data, sb->data, sa->len) == 0;
  }
  case J2_NATFN: return a.u.nat.id == b.u.nat.id && a.u.nat.aux == b.u.nat.aux;
  case J2_SYMBOL: return a.u.dom_node == b.u.dom_node;
  case J2_OBJ: {
    const struct j2_obj *oa = (const struct j2_obj *)a.u.ptr;
    const struct j2_obj *ob = (const struct j2_obj *)b.u.ptr;
    if (oa == ob) return 1;
    if (!oa || !ob) return 0;
    if (oa->dom_node != CAPY_DOM_NONE && oa->dom_node == ob->dom_node &&
        !oa->is_style_proxy && !ob->is_style_proxy &&
        !oa->is_classlist && !ob->is_classlist &&
        !oa->is_dataset && !ob->is_dataset &&
        !oa->is_shadow_root && !ob->is_shadow_root &&
        !oa->is_iframe_win && !ob->is_iframe_win)
      return 1;
    return 0;
  }
  default: return a.u.ptr == b.u.ptr;
  }
}

int j2_loose_eq(struct j2_val a, struct j2_val b) {
  if (a.kind == b.kind) return j2_strict_eq(a, b);
  if ((a.kind == J2_NULL && b.kind == J2_UNDEF) ||
      (a.kind == J2_UNDEF && b.kind == J2_NULL)) return 1;
  if (a.kind == J2_NUM || b.kind == J2_NUM ||
      a.kind == J2_BOOL || b.kind == J2_BOOL) {
    return j2_to_num(a) == j2_to_num(b);
  }
  return 0;
}

static uint32_t j2_hash(const char *s, size_t len) {
  uint32_t h = 2166136261u;
  size_t i;
  for (i = 0u; i < len; ++i) { h ^= (uint8_t)s[i]; h *= 16777619u; }
  return h;
}

static void j2_obj_grow(struct j2_vm *vm, struct j2_obj *o) {
  size_t ncap = o->cap * 2u, i;
  struct j2_prop *np = (struct j2_prop *)j2_raw_alloc(vm, ncap * sizeof(*np));
  if (!np) return;
  for (i = 0u; i < o->cap; ++i) {
    if (o->props[i].used && o->props[i].key) {
      size_t slot = j2_hash(o->props[i].key->data, o->props[i].key->len) & (ncap - 1u);
      while (np[slot].used) slot = (slot + 1u) & (ncap - 1u);
      np[slot] = o->props[i];
    }
  }
  j2_raw_free(vm, o->props, o->cap * sizeof(*o->props));
  vm->gc_bytes += (ncap - o->cap) * sizeof(*np);
  o->props = np;
  o->cap = ncap;
}

void j2_obj_set(struct j2_vm *vm, struct j2_obj *o, const char *k, size_t klen,
                struct j2_val v) {
  size_t slot, i;
  if (!o || o->frozen || !o->props || o->cap == 0u) return;
  if ((o->count + 1u) * 4u >= o->cap * 3u) j2_obj_grow(vm, o);
  slot = j2_hash(k, klen) & (o->cap - 1u);
  for (i = 0u; i < o->cap; ++i) {
    size_t idx = (slot + i) & (o->cap - 1u);
    if (!o->props[idx].used) {
      struct j2_str *ks = j2_str_new(vm, k, klen);
      if (!ks) return;
      o->props[idx].used = 1u;
      o->props[idx].key = ks;
      o->props[idx].val = v;
      o->count++;
      return;
    }
    if (o->props[idx].key && o->props[idx].key->len == klen &&
        memcmp(o->props[idx].key->data, k, klen) == 0) {
      o->props[idx].val = v;
      return;
    }
  }
}

void j2_obj_set_c(struct j2_vm *vm, struct j2_obj *o, const char *k,
                  struct j2_val v) {
  j2_obj_set(vm, o, k, j2_cstr_len(k), v);
}

int j2_obj_get_raw(struct j2_obj *o, const char *k, size_t klen,
                   struct j2_val *out, struct j2_prop **prop_out) {
  int depth = 0;
  while (o && depth++ < 16) {
    if (o->props) {
      size_t slot = j2_hash(k, klen) & (o->cap - 1u), i;
      for (i = 0u; i < o->cap; ++i) {
        size_t idx = (slot + i) & (o->cap - 1u);
        if (!o->props[idx].used) break;
        if (o->props[idx].key && o->props[idx].key->len == klen &&
            memcmp(o->props[idx].key->data, k, klen) == 0) {
          if (out) *out = o->props[idx].val;
          if (prop_out) *prop_out = &o->props[idx];
          return 1;
        }
      }
    }
    o = o->proto;
  }
  return 0;
}

struct j2_val j2_obj_get(struct j2_vm *vm, struct j2_obj *o, const char *k,
                         size_t klen) {
  struct j2_val out = j2_v_undef();
  struct j2_prop *pr = NULL;
  if (j2_obj_get_raw(o, k, klen, &out, &pr)) {
    if (pr && pr->has_get) return j2_call(vm, pr->getter, j2_v_obj(o), NULL, 0u);
    return out;
  }
  return j2_v_undef();
}

void j2_obj_del(struct j2_obj *o, const char *k, size_t klen) {
  size_t slot, i;
  if (!o || o->frozen || !o->props) return;
  slot = j2_hash(k, klen) & (o->cap - 1u);
  for (i = 0u; i < o->cap; ++i) {
    size_t idx = (slot + i) & (o->cap - 1u);
    if (!o->props[idx].used) return;
    if (o->props[idx].key && o->props[idx].key->len == klen &&
        memcmp(o->props[idx].key->data, k, klen) == 0) {
      o->props[idx].val = j2_v_undef();
      o->props[idx].key = NULL;
      return;
    }
  }
}

void j2_arr_push(struct j2_vm *vm, struct j2_arr *a, struct j2_val v) {
  if (!a || !a->items || a->cap == 0u) return;
  if (a->len >= a->cap) {
    size_t ncap = a->cap * 2u;
    struct j2_val *ni = (struct j2_val *)j2_raw_alloc(vm, ncap * sizeof(*ni));
    if (!ni) return;
    memcpy(ni, a->items, a->len * sizeof(*ni));
    j2_raw_free(vm, a->items, a->cap * sizeof(*ni));
    vm->gc_bytes += (ncap - a->cap) * sizeof(*ni);
    a->items = ni;
    a->cap = ncap;
  }
  a->items[a->len++] = v;
}

struct j2_val j2_arr_get(const struct j2_arr *a, size_t i) {
  if (!a || !a->items || i >= a->len) return j2_v_undef();
  return a->items[i];
}

void j2_arr_set(struct j2_vm *vm, struct j2_arr *a, size_t i, struct j2_val v) {
  if (!a || !a->items) return;
  while (i >= a->len) {
    size_t prev = a->len;
    j2_arr_push(vm, a, j2_v_undef());
    if (a->len == prev) break;
  }
  if (i < a->len) a->items[i] = v;
}
