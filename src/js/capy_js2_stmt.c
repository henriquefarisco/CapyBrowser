/*
 * CapyJS 2.0: statements (switch, do..while, for..in, for..of, labels,
 * try/catch/finally), VM lifecycle, event capture+bubble, dynamic script
 * queue and MSE buffer registry.
 */
#include "capy_js2_eval_internal.h"
#include "capy_js2_mod_run.h"
#include "capy_js2_tokbuf.h"
#include "capy_js2_bc.h"

#include <string.h>

extern struct j2_fn *j2_parse_fn_pub(struct j2_vm *vm, struct j2_lx *lx, int is_async);
extern struct j2_fn *j2_parse_class_pub(struct j2_vm *vm, struct j2_lx *lx, int bind_env);

static void j2_copy_label(char dst[32], const char *src, size_t len) {
  size_t i; for (i = 0u; i < len && i + 1u < 32u; ++i) dst[i] = src[i]; dst[i] = '\0';
}
static int j2_label_match(const struct j2_vm *vm, const char *lbl) { return vm->flow_label[0] == '\0' || (lbl && strcmp(vm->flow_label, lbl) == 0); }

void j2_ev_block(struct j2_vm *vm, struct j2_lx *lx, int new_scope) {
  struct j2_env *saved = vm->cur_env;
  if (lx->cur.k != TK_LB) { j2_ev_stmt(vm, lx); return; }
  if (new_scope) vm->cur_env = j2_env_new(vm, saved);
  j2_lx_next(lx);
  while (lx->cur.k != TK_RB && lx->cur.k != TK_EOF && vm->flow == 0) {
    size_t sp = lx->pos, stp = lx->tpos;
    j2_ev_stmt(vm, lx);
    if (lx->pos == sp && lx->tpos == stp && lx->cur.k != TK_EOF) j2_lx_next(lx);
  }
  if (lx->cur.k == TK_RB) j2_lx_next(lx);
  else {
    int depth = 1;
    while (lx->cur.k != TK_EOF && depth > 0) {
      if (lx->cur.k == TK_LB) depth++;
      else if (lx->cur.k == TK_RB) depth--;
      j2_lx_next(lx);
    }
  }
  vm->cur_env = saved;
}

static void ev_var_decl(struct j2_vm *vm, struct j2_lx *lx, int is_const) {
  for (;;) {
    if (lx->cur.k == TK_LK) {
      struct j2_str *names[16]; int is_rest[16];
      size_t nc = 0u, i; struct j2_val rhs = j2_v_undef();
      j2_lx_next(lx);
      while (lx->cur.k != TK_RK && lx->cur.k != TK_EOF && nc < 16u) {
        is_rest[nc] = 0;
        if (lx->cur.k == TK_ELLIP) { is_rest[nc] = 1; j2_lx_next(lx); }
        names[nc++] = (lx->cur.k == TK_ID) ? j2_str_new(vm, lx->cur.p, lx->cur.len) : NULL;
        if (lx->cur.k == TK_ID) j2_lx_next(lx);
        if (lx->cur.k == TK_COMMA) j2_lx_next(lx);
      }
      if (lx->cur.k == TK_RK) j2_lx_next(lx);
      if (lx->cur.k == TK_EQ) { j2_lx_next(lx); rhs = j2_ev_expr(vm, lx, 2); }
      for (i = 0u; i < nc; ++i) {
        if (!names[i]) continue;
        if (is_rest[i] && rhs.kind == J2_ARR) {
          struct j2_arr *src = (struct j2_arr *)rhs.u.ptr;
          struct j2_arr *ra = j2_arr_new(vm, src->len > i ? src->len - i : 4u);
          size_t k;
          for (k = i; k < src->len; ++k) j2_arr_push(vm, ra, src->items[k]);
          j2_env_def(vm, vm->cur_env, names[i]->data, names[i]->len, j2_v_arr(ra), is_const);
        } else if (rhs.kind == J2_ARR) {
          j2_env_def(vm, vm->cur_env, names[i]->data, names[i]->len,
                     j2_arr_get((struct j2_arr *)rhs.u.ptr, i), is_const);
        }
      }
    } else if (lx->cur.k == TK_LB) {
      struct j2_str *keys[16], *binds[16];
      size_t nc = 0u, i; struct j2_val rhs = j2_v_undef();
      j2_lx_next(lx);
      while (lx->cur.k != TK_RB && lx->cur.k != TK_EOF && nc < 16u) {
        if (lx->cur.k != TK_ID) break;
        keys[nc] = j2_str_new(vm, lx->cur.p, lx->cur.len);
        binds[nc] = keys[nc];
        j2_lx_next(lx);
        if (lx->cur.k == TK_COLON) {
          j2_lx_next(lx);
          if (lx->cur.k == TK_ID) { binds[nc] = j2_str_new(vm, lx->cur.p, lx->cur.len); j2_lx_next(lx); }
        }
        nc++;
        if (lx->cur.k == TK_COMMA) j2_lx_next(lx);
      }
      if (lx->cur.k == TK_RB) j2_lx_next(lx);
      if (lx->cur.k == TK_EQ) { j2_lx_next(lx); rhs = j2_ev_expr(vm, lx, 2); }
      for (i = 0u; i < nc; ++i)
        j2_env_def(vm, vm->cur_env, binds[i]->data, binds[i]->len,
                   j2_get_prop(vm, rhs, keys[i]->data, keys[i]->len), is_const);
    } else if (lx->cur.k == TK_ID) {
      const char *np = lx->cur.p; size_t nl = lx->cur.len;
      struct j2_val init = j2_v_undef();
      j2_lx_next(lx);
      if (lx->cur.k == TK_EQ) { j2_lx_next(lx); init = j2_ev_expr(vm, lx, 2); }
      j2_env_def(vm, vm->cur_env, np, nl, init, is_const);
    } else break;
    if (lx->cur.k == TK_COMMA) j2_lx_next(lx);
    else break;
  }
  if (lx->cur.k == TK_SEMI) j2_lx_next(lx);
}

static void ev_switch(struct j2_vm *vm, struct j2_lx *lx, const char *label) {
  struct j2_val disc;
  struct j2_lx body_start, def_lx, tmp;
  int found = 0, has_def = 0, falling = 0;
  j2_lx_next(lx);
  if (lx->cur.k == TK_LP) j2_lx_next(lx);
  disc = j2_ev_expr(vm, lx, 0);
  if (lx->cur.k == TK_RP) j2_lx_next(lx);
  if (lx->cur.k != TK_LB) return;
  j2_lx_next(lx);
  body_start = *lx;
  /* Find matching case or default. */
  while (lx->cur.k != TK_RB && lx->cur.k != TK_EOF) {
    if (j2_tk_kw(&lx->cur, "case")) {
      struct j2_val cv;
      j2_lx_next(lx);
      cv = j2_ev_expr(vm, lx, 0);
      if (lx->cur.k == TK_COLON) j2_lx_next(lx);
      if (j2_strict_eq(disc, cv)) { found = 1; tmp = *lx; break; }
    } else if (j2_tk_kw(&lx->cur, "default")) {
      j2_lx_next(lx);
      if (lx->cur.k == TK_COLON) j2_lx_next(lx);
      has_def = 1; def_lx = *lx;
    } else {
      j2_lx_skip_stmt(lx);
    }
  }
  if (!found && has_def) { found = 1; tmp = def_lx; }
  /* Advance outer lexer past closing '}' of switch. */
  *lx = body_start;
  {
    int d = 1;
    while (lx->cur.k != TK_EOF && d > 0) {
      if (lx->cur.k == TK_LB) d++;
      else if (lx->cur.k == TK_RB) d--;
      if (d > 0) j2_lx_next(lx);
    }
    if (lx->cur.k == TK_RB) j2_lx_next(lx);
  }
  if (!found) return;
  falling = 1;
  while (falling && tmp.cur.k != TK_RB && tmp.cur.k != TK_EOF && vm->flow == 0) {
    if (j2_tk_kw(&tmp.cur, "case")) {
      j2_lx_next(&tmp); (void)j2_ev_expr(vm, &tmp, 0);
      if (tmp.cur.k == TK_COLON) j2_lx_next(&tmp);
      continue;
    }
    if (j2_tk_kw(&tmp.cur, "default")) {
      j2_lx_next(&tmp); if (tmp.cur.k == TK_COLON) j2_lx_next(&tmp);
      continue;
    }
    j2_ev_stmt(vm, &tmp);
    if (vm->flow == 2 && j2_label_match(vm, label)) {
      vm->flow = 0; vm->flow_label[0] = '\0'; break;
    }
  }
}

static void ev_for_iter(struct j2_vm *vm, struct j2_lx *lx, const char *vname,
                        size_t vlen, int is_of, const char *label) {
  struct j2_val col = j2_ev_expr(vm, lx, 0);
  struct j2_arr *keys = j2_arr_new(vm, 8u);
  struct j2_lx blx, endlx;
  size_t i;
  if (lx->cur.k == TK_RP) j2_lx_next(lx);
  blx = *lx; endlx = blx;
  j2_lx_skip_stmt(&endlx);
  if (is_of) {
    if (col.kind == J2_ARR) {
      struct j2_arr *a = (struct j2_arr *)col.u.ptr;
      for (i = 0u; i < a->len; ++i) j2_arr_push(vm, keys, a->items[i]);
    } else if (col.kind == J2_STR) {
      struct j2_str *s = (struct j2_str *)col.u.ptr;
      for (i = 0u; i < s->len; ++i) j2_arr_push(vm, keys, j2_v_str(j2_str_new(vm, &s->data[i], 1u)));
    } else if (col.kind == J2_MAP || col.kind == J2_SET) {
      struct j2_map *mp = (struct j2_map *)col.u.ptr;
      for (i = 0u; i < mp->cap; ++i) {
        if (!mp->entries[i].used) continue;
        if (mp->is_set) j2_arr_push(vm, keys, mp->entries[i].key);
        else {
          struct j2_arr *pair = j2_arr_new(vm, 2u);
          j2_arr_push(vm, pair, mp->entries[i].key);
          j2_arr_push(vm, pair, mp->entries[i].val);
          j2_arr_push(vm, keys, j2_v_arr(pair));
        }
      }
    }
  } else {
    if (col.kind == J2_OBJ) {
      struct j2_obj *o = (struct j2_obj *)col.u.ptr;
      for (i = 0u; i < o->cap; ++i)
        if (o->props[i].used && o->props[i].key)
          j2_arr_push(vm, keys, j2_v_str(o->props[i].key));
    } else if (col.kind == J2_ARR) {
      struct j2_arr *a = (struct j2_arr *)col.u.ptr;
      char ibuf[16];
      for (i = 0u; i < a->len; ++i)
        j2_arr_push(vm, keys, j2_v_str(j2_str_new(vm, ibuf, j2_fmt_num((double)i, ibuf, sizeof(ibuf)))));
    }
  }
  for (i = 0u; i < keys->len && j2_charge(vm); ++i) {
    struct j2_lx tmp = blx;
    j2_env_def(vm, vm->cur_env, vname, vlen, keys->items[i], 0);
    j2_ev_stmt(vm, &tmp);
    if (vm->flow == 2 && j2_label_match(vm, label)) { vm->flow = 0; vm->flow_label[0] = '\0'; break; }
    if (vm->flow == 3 && j2_label_match(vm, label)) { vm->flow = 0; vm->flow_label[0] = '\0'; continue; }
    if (vm->flow != 0) break;
  }
  *lx = endlx;
}

static void ev_stmt_labeled(struct j2_vm *vm, struct j2_lx *lx, const char *label) {
  if (!j2_charge(vm) || vm->flow != 0) return;
  if (lx->cur.k == TK_SEMI) { j2_lx_next(lx); return; }
  if (lx->cur.k == TK_LB) {
    j2_ev_block(vm, lx, 1);
    if (vm->flow == 2 && j2_label_match(vm, label)) { vm->flow = 0; vm->flow_label[0] = '\0'; }
    return;
  }
  if (j2_tk_kw(&lx->cur, "let")) { j2_lx_next(lx); ev_var_decl(vm, lx, 0); return; }
  if (j2_tk_kw(&lx->cur, "const")) { j2_lx_next(lx); ev_var_decl(vm, lx, 1); return; }
  if (j2_tk_kw(&lx->cur, "var")) { j2_lx_next(lx); ev_var_decl(vm, lx, 0); return; }
  if (j2_tk_kw(&lx->cur, "async")) {
    struct j2_lx save = *lx;
    j2_lx_next(lx);
    if (j2_tk_kw(&lx->cur, "function")) {
      struct j2_fn *f;
      j2_lx_next(lx); f = j2_parse_fn_pub(vm, lx, 1);
      if (f->name) j2_env_def(vm, vm->cur_env, f->name->data, f->name->len, j2_v_fn(f), 0);
      return;
    }
    *lx = save;
  }
  if (j2_tk_kw(&lx->cur, "function")) {
    struct j2_fn *f;
    j2_lx_next(lx); f = j2_parse_fn_pub(vm, lx, 0);
    if (f->name) j2_env_def(vm, vm->cur_env, f->name->data, f->name->len, j2_v_fn(f), 0);
    return;
  }
  if (j2_tk_kw(&lx->cur, "class")) {
    j2_lx_next(lx); (void)j2_parse_class_pub(vm, lx, 1); return;
  }
  if (j2_tk_kw(&lx->cur, "switch")) { ev_switch(vm, lx, label); return; }
  if (j2_tk_kw(&lx->cur, "return")) {
    j2_lx_next(lx);
    vm->flow_val = (lx->cur.k == TK_SEMI || lx->cur.k == TK_RB || lx->cur.k == TK_EOF)
                       ? j2_v_undef() : j2_ev_expr(vm, lx, 0);
    if (lx->cur.k == TK_SEMI) j2_lx_next(lx);
    vm->flow = 1; return;
  }
  if (j2_tk_kw(&lx->cur, "break") || j2_tk_kw(&lx->cur, "continue")) {
    int is_brk = j2_tk_kw(&lx->cur, "break");
    j2_lx_next(lx);
    vm->flow_label[0] = '\0';
    if (lx->cur.k == TK_ID) {
      j2_copy_label(vm->flow_label, lx->cur.p, lx->cur.len);
      j2_lx_next(lx);
    }
    if (lx->cur.k == TK_SEMI) j2_lx_next(lx);
    vm->flow = is_brk ? 2 : 3; return;
  }
  if (j2_tk_kw(&lx->cur, "throw")) {
    struct j2_val ev;
    j2_lx_next(lx); ev = j2_ev_expr(vm, lx, 0);
    if (lx->cur.k == TK_SEMI) j2_lx_next(lx);
    j2_throw(vm, ev); return;
  }
  if (j2_tk_kw(&lx->cur, "try")) {
    struct j2_val caught = j2_v_undef();
    int had_throw = 0;
    j2_lx_next(lx); j2_ev_block(vm, lx, 1);
    if (vm->flow == 4) { had_throw = 1; caught = vm->thrown_val; vm->flow = 0; }
    if (j2_tk_kw(&lx->cur, "catch")) {
      struct j2_str *en = NULL;
      j2_lx_next(lx);
      if (lx->cur.k == TK_LP) {
        j2_lx_next(lx);
        if (lx->cur.k == TK_ID) { en = j2_str_new(vm, lx->cur.p, lx->cur.len); j2_lx_next(lx); }
        if (lx->cur.k == TK_RP) j2_lx_next(lx);
      }
      if (had_throw) {
        struct j2_env *se = vm->cur_env;
        vm->has_error = 0; vm->last_error[0] = '\0'; vm->cur_env = j2_env_new(vm, se);
        if (en) j2_env_def(vm, vm->cur_env, en->data, en->len, caught, 0);
        j2_ev_block(vm, lx, 0);
        vm->cur_env = se;
      } else j2_lx_skip_balanced(lx, TK_LB, TK_RB);
    }
    if (j2_tk_kw(&lx->cur, "finally")) {
      int sf = vm->flow; struct j2_val sfv = vm->flow_val;
      vm->flow = 0; j2_lx_next(lx); j2_ev_block(vm, lx, 1);
      if (vm->flow == 0) { vm->flow = sf; vm->flow_val = sfv; }
    }
    return;
  }
  if (j2_tk_kw(&lx->cur, "if")) {
    int cond;
    j2_lx_next(lx);
    if (lx->cur.k == TK_LP) j2_lx_next(lx);
    cond = j2_to_bool(j2_ev_expr(vm, lx, 0));
    if (lx->cur.k == TK_RP) j2_lx_next(lx);
    if (cond) {
      j2_ev_stmt(vm, lx);
      if (j2_tk_kw(&lx->cur, "else")) { j2_lx_next(lx); j2_lx_skip_stmt(lx); }
    } else {
      j2_lx_skip_stmt(lx);
      if (j2_tk_kw(&lx->cur, "else")) { j2_lx_next(lx); j2_ev_stmt(vm, lx); }
    }
    return;
  }
  if (j2_tk_kw(&lx->cur, "do")) {
    struct j2_lx blx, clx, end_lx;
    int have_end = 0;
    j2_lx_next(lx);
    blx = *lx;
    clx = blx;
    j2_lx_skip_stmt(&clx);
    if (j2_tk_kw(&clx.cur, "while")) j2_lx_next(&clx);
    if (clx.cur.k == TK_LP) j2_lx_next(&clx);
    end_lx = clx;
    {
      int pd = 1;
      while (end_lx.cur.k != TK_EOF && pd > 0) {
        if (end_lx.cur.k == TK_LP) pd++;
        else if (end_lx.cur.k == TK_RP) pd--;
        if (pd > 0) j2_lx_next(&end_lx);
      }
      if (end_lx.cur.k == TK_RP) j2_lx_next(&end_lx);
      if (end_lx.cur.k == TK_SEMI) j2_lx_next(&end_lx);
      have_end = 1;
    }
    while (j2_charge(vm)) {
      int cond;
      *lx = blx;
      j2_ev_stmt(vm, lx);
      if (vm->flow == 2 && j2_label_match(vm, label)) { vm->flow = 0; vm->flow_label[0] = '\0'; break; }
      if (vm->flow == 3 && j2_label_match(vm, label)) { vm->flow = 0; vm->flow_label[0] = '\0'; }
      else if (vm->flow != 0) break;
      {
        struct j2_lx t = clx;
        cond = j2_to_bool(j2_ev_expr(vm, &t, 0));
        if (t.cur.k == TK_RP) j2_lx_next(&t);
        if (t.cur.k == TK_SEMI) j2_lx_next(&t);
        end_lx = t;
      }
      if (!cond) break;
    }
    if (have_end) *lx = end_lx;
    return;
  }
  if (j2_tk_kw(&lx->cur, "while")) {
    struct j2_lx clx, blx;
    j2_lx_next(lx);
    if (lx->cur.k == TK_LP) j2_lx_next(lx);
    clx = *lx;
    while (j2_charge(vm)) {
      int cond;
      *lx = clx;
      cond = j2_to_bool(j2_ev_expr(vm, lx, 0));
      if (lx->cur.k == TK_RP) j2_lx_next(lx);
      blx = *lx;
      if (!cond) { j2_lx_skip_stmt(lx); break; }
      j2_ev_stmt(vm, lx);
      if (vm->flow == 2 && j2_label_match(vm, label)) {
        vm->flow = 0; vm->flow_label[0] = '\0'; *lx = blx; j2_lx_skip_stmt(lx); break;
      }
      if (vm->flow == 3 && j2_label_match(vm, label)) { vm->flow = 0; vm->flow_label[0] = '\0'; continue; }
      if (vm->flow != 0) break;
    }
    return;
  }
  if (j2_tk_kw(&lx->cur, "for")) {
    struct j2_env *se = vm->cur_env;
    struct j2_lx clx, ulx, blx, endlx, probe;
    j2_lx_next(lx);
    if (lx->cur.k == TK_LP) j2_lx_next(lx);
    if (!j2_tk_kw(&lx->cur, "var")) vm->cur_env = j2_env_new(vm, se);
    probe = *lx;
    if (j2_tk_kw(&probe.cur, "let") || j2_tk_kw(&probe.cur, "var") || j2_tk_kw(&probe.cur, "const"))
      j2_lx_next(&probe);
    if (probe.cur.k == TK_ID) {
      const char *vp = probe.cur.p; size_t vl = probe.cur.len;
      j2_lx_next(&probe);
      if (j2_tk_kw(&probe.cur, "in") || j2_tk_kw(&probe.cur, "of")) {
        int is_of = j2_tk_kw(&probe.cur, "of");
        j2_lx_next(&probe);
        *lx = probe;
        ev_for_iter(vm, lx, vp, vl, is_of, label);
        vm->cur_env = se;
        return;
      }
    }
    if (j2_tk_kw(&lx->cur, "let") || j2_tk_kw(&lx->cur, "var") || j2_tk_kw(&lx->cur, "const")) {
      j2_lx_next(lx); ev_var_decl(vm, lx, 0);
    } else if (lx->cur.k != TK_SEMI) {
      (void)j2_ev_expr(vm, lx, 0);
      if (lx->cur.k == TK_SEMI) j2_lx_next(lx);
    } else j2_lx_next(lx);
    clx = *lx;
    while (lx->cur.k != TK_SEMI && lx->cur.k != TK_EOF) j2_lx_next(lx);
    if (lx->cur.k == TK_SEMI) j2_lx_next(lx);
    ulx = *lx;
    {
      int pd = 0;
      while (lx->cur.k != TK_EOF) {
        if (lx->cur.k == TK_LP) pd++;
        else if (lx->cur.k == TK_RP) { if (pd == 0) break; pd--; }
        j2_lx_next(lx);
      }
      if (lx->cur.k == TK_RP) j2_lx_next(lx);
    }
    blx = *lx; endlx = blx; j2_lx_skip_stmt(&endlx);
    while (j2_charge(vm)) {
      int cond = 1;
      if (clx.cur.k != TK_SEMI) { struct j2_lx t = clx; cond = j2_to_bool(j2_ev_expr(vm, &t, 0)); }
      if (!cond) break;
      { struct j2_lx t = blx; j2_ev_stmt(vm, &t); }
      if (vm->flow == 2 && j2_label_match(vm, label)) { vm->flow = 0; vm->flow_label[0] = '\0'; break; }
      if (vm->flow == 3 && j2_label_match(vm, label)) { vm->flow = 0; vm->flow_label[0] = '\0'; }
      else if (vm->flow != 0) break;
      if (ulx.cur.k != TK_RP) { struct j2_lx t = ulx; (void)j2_ev_expr(vm, &t, 0); }
    }
    *lx = endlx; vm->cur_env = se; return;
  }
  if (!label && lx->cur.k == TK_ID) {
    struct j2_lx sv = *lx;
    char lbuf[32];
    j2_copy_label(lbuf, lx->cur.p, lx->cur.len);
    j2_lx_next(lx);
    if (lx->cur.k == TK_COLON) {
      j2_lx_next(lx);
      ev_stmt_labeled(vm, lx, lbuf);
      return;
    }
    *lx = sv;
  }
  vm->flow_val = j2_ev_expr(vm, lx, 0);
  if (lx->cur.k == TK_SEMI) j2_lx_next(lx);
}

void j2_ev_stmt(struct j2_vm *vm, struct j2_lx *lx) {
  ev_stmt_labeled(vm, lx, NULL);
}

/* ---- Runtime lifecycle -------------------------------------------------- */

int j2_init(struct j2_vm *vm, struct capy_dom_doc *doc, const char *page_url,
            const struct j2_hooks *hooks) {
  if (!vm || !hooks || !hooks->alloc || !hooks->free) return -1;
  memset(vm, 0, sizeof(*vm));
  vm->hooks = *hooks;
  vm->doc = doc;
  vm->max_steps = J2_MAX_STEPS_DEFAULT;
  vm->prng = 0x5A3C91E7u;
  vm->vp_w = 1024u; vm->vp_h = 640u;
  vm->selection_node = vm->sel_start_node = vm->sel_end_node = CAPY_DOM_NONE;
  vm->active_edit_node = vm->edit_text_node = CAPY_DOM_NONE;
  if (page_url) {
    size_t n = j2_cstr_len(page_url);
    if (n >= sizeof(vm->page_url)) n = sizeof(vm->page_url) - 1u;
    memcpy(vm->page_url, page_url, n);
    vm->page_url[n] = '\0';
  }
  vm->obj_proto = j2_obj_new(vm, NULL);
  vm->global_env = j2_env_new(vm, NULL);
  vm->cur_env = vm->global_env;
  j2_stdlib_register_globals(vm); j2_dom_init_globals(vm);
  j2_webapi_init_globals(vm); j2_stdlib_mirror_window(vm);
  vm->cur_this = j2_v_obj(vm->window_obj); return 0;
}

void j2_destroy(struct j2_vm *vm) {
  struct j2_script_chunk *sc;
  struct j2_gc_hdr *h;
  size_t i;
  if (!vm) return;
  sc = vm->scripts;
  while (sc) {
    struct j2_script_chunk *nx = sc->next;
    if (sc->tb) j2_tokbuf_free(vm, sc->tb);
    j2_raw_free(vm, sc->buf, sc->len + 1u);
    j2_raw_free(vm, sc, sizeof(*sc));
    sc = nx;
  }
  vm->scripts = NULL;
  j2_bc_free_all(vm);
  j2_worker_destroy_all(vm);
  j2_edit_history_destroy(vm);
  j2_mod_graph_destroy(vm);
  for (i = 0u; i < J2_MSE_MAX_SLOTS; ++i) {
    if (vm->mse_slots[i].bytes)
      j2_raw_free(vm, vm->mse_slots[i].bytes, vm->mse_slots[i].cap);
    vm->mse_slots[i].bytes = NULL;
    vm->mse_slots[i].active = 0;
  }
  h = vm->gc_head;
  while (h) { h->marked = 0u; h = h->next; }
  vm->global_env = NULL; vm->cur_env = NULL;
  /* The final sweep must also drop execution roots. In particular, "this"
   * normally points to the window and retains the entire document graph. */
  vm->cur_this = vm->flow_val = vm->thrown_val = j2_v_undef();
  vm->cur_super_proto = NULL; vm->cur_super_ctor = NULL;
  vm->window_obj = NULL; vm->doc_obj = NULL; vm->location_obj = NULL;
  vm->history_obj = NULL; vm->navigator_obj = NULL; vm->console_obj = NULL;
  vm->math_obj = NULL; vm->promise_ns = NULL; vm->date_ns = NULL;
  vm->str_ns = NULL; vm->in_fetch_poll = 0;
  vm->local_storage = NULL; vm->session_storage = NULL;
  vm->obj_proto = NULL; vm->arr_proto = NULL; vm->str_proto = NULL; vm->fn_proto = NULL;
  vm->num_proto = NULL; vm->bool_proto = NULL; vm->regex_proto = NULL;
  vm->obj_ns = NULL; vm->arr_ns = NULL;
  memset(vm->timers, 0, sizeof(vm->timers));
  memset(vm->rafs, 0, sizeof(vm->rafs));
  memset(vm->listeners, 0, sizeof(vm->listeners));
  memset(vm->observers, 0, sizeof(vm->observers));
  vm->shadow_host_count = 0u;
  memset(vm->shadow_sr_objs, 0, sizeof(vm->shadow_sr_objs));
  memset(vm->shadow_sr_open, 0, sizeof(vm->shadow_sr_open));
  vm->mtask_head = vm->mtask_tail = 0u; vm->gc_lock = 0u; j2_gc(vm);
}

int j2_eval_slice(struct j2_vm *vm, const char *src, size_t len, struct j2_val *out) {
  struct j2_lx lx;
  if (!vm || !src) return -1;
  memset(&lx, 0, sizeof(lx)); lx.s = src; lx.len = len; lx.allow_re = 1; j2_lx_next(&lx);
  vm->flow = 0; vm->flow_val = j2_v_undef(); vm->has_error = 0; vm->steps = 0u;
  while (lx.cur.k != TK_EOF && vm->flow == 0) {
    size_t sp = lx.pos, stp = lx.tpos;
    if (lx.cur.k == TK_SEMI) { j2_lx_next(&lx); continue; }
    vm->gc_lock++; j2_ev_stmt(vm, &lx); vm->gc_lock--; j2_gc_safepoint(vm);
    if (lx.pos == sp && lx.tpos == stp && lx.cur.k != TK_EOF) j2_lx_next(&lx);
  }
  j2_drain_microtasks(vm);
  if (out) *out = vm->flow_val;
  return vm->has_error ? -1 : 0;
}

int j2_eval(struct j2_vm *vm, const char *src, size_t len, struct j2_val *out) {
  struct j2_script_chunk *sc;
  if (!vm || !src || len == 0u) return 0;
  j2_gc_safepoint(vm);
  sc = (struct j2_script_chunk *)j2_raw_alloc(vm, sizeof(*sc));
  if (!sc && vm->gc_lock == 0u) { j2_gc(vm); sc = (struct j2_script_chunk *)j2_raw_alloc(vm, sizeof(*sc)); }
  if (!sc) return -1;
  sc->buf = (char *)j2_raw_alloc(vm, len + 1u);
  if (!sc->buf && vm->gc_lock == 0u) { j2_gc(vm); sc->buf = (char *)j2_raw_alloc(vm, len + 1u); }
  if (!sc->buf) { j2_raw_free(vm, sc, sizeof(*sc)); return -1; }
  memcpy(sc->buf, src, len); sc->buf[len] = '\0'; sc->len = len;
  sc->tb = j2_tokbuf_build(vm, sc->buf, sc->len); sc->next = vm->scripts; vm->scripts = sc;
  if (sc->tb) {
    struct j2_lx lx; struct j2_val bc_out = j2_v_undef();
    if (j2_bc_eval_script(vm, sc, &bc_out)) {
      vm->flow_val = bc_out; j2_gc_safepoint(vm);
      if (out) *out = bc_out;
      return vm->has_error ? -1 : 0;
    }
    memset(&lx, 0, sizeof(lx)); lx.s = sc->buf; lx.len = sc->len; lx.allow_re = 1;
    lx.tb = sc->tb; lx.tpos = 0u; lx.tend = sc->tb->count; j2_lx_next(&lx);
    vm->flow = 0; vm->flow_val = j2_v_undef(); vm->has_error = 0; vm->steps = 0u;
    while (lx.cur.k != TK_EOF && vm->flow == 0) {
      size_t sp = lx.pos, stp = lx.tpos;
      if (lx.cur.k == TK_SEMI) { j2_lx_next(&lx); continue; }
      vm->gc_lock++; j2_ev_stmt(vm, &lx); vm->gc_lock--; j2_gc_safepoint(vm);
      if (lx.pos == sp && lx.tpos == stp && lx.cur.k != TK_EOF) j2_lx_next(&lx);
    }
    j2_drain_microtasks(vm);
    if (out) *out = vm->flow_val;
    return vm->has_error ? -1 : 0;
  }
  return j2_eval_slice(vm, sc->buf, sc->len, out);
}

static int j2_script_type_is_js(const struct capy_dom_doc *doc,
                                const struct capy_dom_node *nd) {
  size_t off = 0u, len = 0u;
  const char *t;
  if (!capy_dom_find_attr(doc, nd, "type", &off, &len) || len == 0u) return 1;
  t = doc->strings + off;
  return j2_mem_eq_ci(t, len, "text/javascript") ||
         j2_mem_eq_ci(t, len, "application/javascript") ||
         j2_mem_eq_ci(t, len, "text/ecmascript") ||
         j2_mem_eq_ci(t, len, "application/x-javascript");
  /* P15: NEVER evaluate <script type="module"> as a classic script. */
}

static void j2_walk_scripts(struct j2_vm *vm, size_t idx) {
  const struct capy_dom_node *nd;
  size_t c;
  if (!vm->doc || idx >= vm->doc->node_count) return;
  nd = &vm->doc->nodes[idx];
  if (nd->type == CAPY_DOM_ELEMENT &&
      (strcmp(nd->name, "template") == 0 || strcmp(nd->name, "noscript") == 0))
    return;
  if (nd->type == CAPY_DOM_ELEMENT && j2_mem_eq_ci(nd->name, j2_cstr_len(nd->name), "script")) {
    size_t off = 0u, len = 0u;
    if (!capy_dom_find_attr(vm->doc, nd, "src", &off, &len) &&
        j2_script_type_is_js(vm->doc, nd)) {
      c = nd->first_child;
      while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
        if (vm->doc->nodes[c].type == CAPY_DOM_TEXT &&
            vm->doc->nodes[c].text_len > 0u &&
            vm->doc->nodes[c].text_off <= vm->doc->string_len &&
            vm->doc->nodes[c].text_len <=
                vm->doc->string_len - vm->doc->nodes[c].text_off)
          (void)j2_eval(vm, vm->doc->strings + vm->doc->nodes[c].text_off,
                        vm->doc->nodes[c].text_len, NULL);
        c = vm->doc->nodes[c].next_sibling;
      }
    }
    return;
  }
  c = nd->first_child;
  while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
    j2_walk_scripts(vm, c);
    c = vm->doc->nodes[c].next_sibling;
  }
}

int j2_run_inline_scripts(struct j2_vm *vm) {
  if (!vm || !vm->doc || vm->doc->node_count == 0u) return 0;
  j2_walk_scripts(vm, vm->doc->root);
  j2_drain_microtasks(vm);
  return 0;
}

int j2_run_page_scripts(struct j2_vm *vm) {
  if (j2_run_inline_scripts(vm) != 0) return -1;
  if (vm->hooks.mod_fetch) {
    if (!vm->mod_graph) {
      vm->mod_graph = (struct capy_mod_graph *)vm->hooks.alloc(
          vm->hooks.user_ctx, sizeof(*vm->mod_graph));
      if (vm->mod_graph) capy_mod_graph_init(vm->mod_graph);
    }
    if (vm->mod_graph) {
      void *mctx = vm->hooks.mod_ctx ? vm->hooks.mod_ctx : vm->hooks.user_ctx;
      (void)j2_run_page_modules(vm, vm->page_url, vm->hooks.mod_fetch,
                                vm->hooks.mod_allow_inline, mctx,
                                vm->mod_graph);
    }
  }
  vm->flow = 0;
  (void)j2_dispatch_simple(vm, "DOMContentLoaded", CAPY_DOM_NONE);
  vm->flow = 0;
  (void)j2_dispatch_simple(vm, "load", CAPY_DOM_NONE);
  j2_drain_microtasks(vm);
  return 0;
}

int j2_tick(struct j2_vm *vm, uint64_t now_ms) {
  size_t i;
  uint32_t saved_max, tick_start = vm ? vm->steps : 0u;
  if (!vm) return 0;
  vm->now_ms = now_ms;
  vm->steps = 0u;
  vm->flow = 0;
  vm->yielded_abort = 0;
  saved_max = vm->max_steps;
  if (vm->max_tick_steps > 0u) vm->max_steps = vm->max_tick_steps;
  (void)tick_start;
  vm->gc_lock++; j2_worker_pump(vm);
  for (i = 0u; i < 32u && vm->flow == 0; ++i) {
    if (vm->timers[i].active && now_ms >= vm->timers[i].next_fire_ms) {
      struct j2_val fn = vm->timers[i].fn;
      if (vm->timers[i].repeat) vm->timers[i].next_fire_ms = now_ms + vm->timers[i].interval_ms;
      else vm->timers[i].active = 0;
      (void)j2_call(vm, fn, j2_v_obj(vm->window_obj), NULL, 0u);
    }
  }
  for (i = 0u; i < 16u && vm->flow == 0; ++i) {
    if (vm->rafs[i].active) {
      struct j2_val fn = vm->rafs[i].fn, ts = j2_v_num((double)now_ms);
      vm->rafs[i].active = 0;
      (void)j2_call(vm, fn, j2_v_obj(vm->window_obj), &ts, 1u);
    }
  }
  j2_drain_microtasks(vm); vm->gc_lock--; vm->max_steps = saved_max;
  return vm->dom_dirty || vm->canvas_dirty;
}

int j2_pump_timers_abort(struct j2_vm *vm, uint64_t now_ms) {
  size_t i;
  int fired = 0, saved_flow, saved_has_err;
  uint32_t saved_max, saved_steps;
  uint64_t saved_now;
  struct j2_val saved_fv, saved_tv;
  char saved_err[192];
  if (!vm || vm->in_fetch_poll) return 0;
  saved_flow = vm->flow; saved_has_err = vm->has_error;
  saved_max = vm->max_steps; saved_steps = vm->steps;
  saved_now = vm->now_ms; saved_fv = vm->flow_val; saved_tv = vm->thrown_val;
  memcpy(saved_err, vm->last_error, sizeof(saved_err));
  vm->in_fetch_poll = 1;
  vm->now_ms = now_ms;
  vm->max_steps = 8192u;
  vm->steps = 0u;
  for (i = 0u; i < 32u; ++i) {
    if (vm->timers[i].active && !vm->timers[i].repeat &&
        now_ms >= vm->timers[i].next_fire_ms) {
      struct j2_val fn = vm->timers[i].fn;
      vm->timers[i].active = 0;
      vm->flow = 0;
      (void)j2_call(vm, fn, j2_v_obj(vm->window_obj), NULL, 0u);
      fired = 1;
    }
  }
  vm->flow = saved_flow; vm->has_error = saved_has_err;
  vm->max_steps = saved_max; vm->steps = saved_steps;
  vm->now_ms = saved_now; vm->flow_val = saved_fv; vm->thrown_val = saved_tv;
  memcpy(vm->last_error, saved_err, sizeof(saved_err));
  vm->in_fetch_poll = 0;
  return fired;
}

static int j2_fire_event(struct j2_vm *vm, const char *type, size_t target_node,
                         struct j2_obj *ev) {
  size_t path[32], plen = 0u, cur = target_node, i;
  int fired = 0;
  if (!ev) return 0;
  ev->is_event = 1u;
  j2_obj_set_c(vm, ev, "type", j2_v_str(j2_str_c(vm, type)));
  j2_obj_set_c(vm, ev, "target", j2_dom_wrap_elem(vm, target_node));
  j2_obj_set_c(vm, ev, "preventDefault", j2_v_nat(J2N_EV_PREVENT, 0u, (size_t)ev));
  j2_obj_set_c(vm, ev, "stopPropagation", j2_v_nat(J2N_EV_STOP, 0u, (size_t)ev));
  while (plen < 32u) {
    path[plen++] = cur;
    if (cur == CAPY_DOM_NONE || !vm->doc || cur >= vm->doc->node_count) break;
    cur = vm->doc->nodes[cur].parent;
  }
  /* Capture phase (root -> target) */
  for (i = plen; i > 0u && !ev->ev_stopped; --i) {
    size_t node = path[i - 1u], li;
    j2_obj_set_c(vm, ev, "currentTarget", j2_dom_wrap_elem(vm, node));
    for (li = 0u; li < 64u && !ev->ev_stopped; ++li) {
      if (vm->listeners[li].active && vm->listeners[li].capture &&
          j2_mem_eq_ci(vm->listeners[li].event_type, j2_cstr_len(vm->listeners[li].event_type), type) &&
          vm->listeners[li].target_node == node) {
        struct j2_val evv = j2_v_obj(ev);
        (void)j2_call(vm, vm->listeners[li].fn, j2_dom_wrap_elem(vm, node), &evv, 1u);
        fired = 1;
      }
    }
  }
  /* Bubble phase (target -> root) */
  for (i = 0u; i < plen && !ev->ev_stopped; ++i) {
    size_t node = path[i], li;
    j2_obj_set_c(vm, ev, "currentTarget", j2_dom_wrap_elem(vm, node));
    for (li = 0u; li < 64u && !ev->ev_stopped; ++li) {
      if (vm->listeners[li].active && !vm->listeners[li].capture &&
          j2_mem_eq_ci(vm->listeners[li].event_type, j2_cstr_len(vm->listeners[li].event_type), type) &&
          vm->listeners[li].target_node == node) {
        struct j2_val evv = j2_v_obj(ev);
        (void)j2_call(vm, vm->listeners[li].fn, j2_dom_wrap_elem(vm, node), &evv, 1u);
        fired = 1;
      }
    }
  }
  j2_drain_microtasks(vm);
  return fired;
}

int j2_dispatch_event_obj(struct j2_vm *vm, const char *type, size_t target_node, struct j2_obj *ev) {
  int r; vm->gc_lock++; r = j2_fire_event(vm, type, target_node, ev); vm->gc_lock--; return r;
}

int j2_dispatch_simple(struct j2_vm *vm, const char *type, size_t target_node) {
  return j2_fire_event(vm, type, target_node, j2_obj_new(vm, NULL));
}

int j2_dispatch_key(struct j2_vm *vm, const char *type, const char *key, int key_code) {
  struct j2_obj *ev = j2_obj_new(vm, NULL);
  size_t target = vm->active_edit_node;
  int fired;
  if (!ev) return 0;
  j2_obj_set_c(vm, ev, "key", j2_v_str(j2_str_c(vm, key ? key : "")));
  j2_obj_set_c(vm, ev, "keyCode", j2_v_num((double)key_code));
  fired = j2_fire_event(vm, type, target, ev);
  if (!ev->ev_prevented && target != CAPY_DOM_NONE && target == vm->active_edit_node &&
      key && strcmp(type, "keydown") == 0 && j2_edit_key(vm, key)) return 1;
  return fired;
}

int j2_dispatch_mouse(struct j2_vm *vm, const char *type, int x, int y,
                      int button, size_t target_node) {
  struct j2_obj *ev = j2_obj_new(vm, NULL);
  size_t previous = vm->active_edit_node;
  int fired;
  if (!ev) return 0;
  j2_obj_set_c(vm, ev, "clientX", j2_v_num((double)x));
  j2_obj_set_c(vm, ev, "clientY", j2_v_num((double)y));
  j2_obj_set_c(vm, ev, "button", j2_v_num((double)button));
  fired = j2_fire_event(vm, type, target_node, ev);
  if (!ev->ev_prevented && button == 0 && strcmp(type, "click") == 0 &&
      previous == vm->active_edit_node) {
    size_t host = j2_edit_host(vm, target_node);
    j2_edit_focus(vm, host == CAPY_DOM_NONE ? CAPY_DOM_NONE : target_node);
    if (host != previous || host != CAPY_DOM_NONE) {
      vm->dom_dirty = 1;
      return 1;
    }
  }
  return fired;
}

const struct capy_js_canvas *j2_get_canvas(const struct j2_vm *vm, size_t dom_node) {
  size_t i;
  if (!vm) return NULL;
  for (i = 0u; i < CAPY_JS_MAX_CANVASES; ++i)
    if (vm->canvases[i].in_use && vm->canvases[i].dom_node == dom_node)
      return &vm->canvases[i];
  return NULL;
}

int j2_take_redirect(struct j2_vm *vm, char *out_url, size_t out_cap) {
  size_t n;
  if (!vm || !vm->has_pending_redirect || !out_url || out_cap == 0u) return 0;
  vm->has_pending_redirect = 0;
  n = j2_cstr_len(vm->pending_redirect);
  if (n >= out_cap) n = out_cap - 1u;
  memcpy(out_url, vm->pending_redirect, n);
  out_url[n] = '\0';
  return 1;
}

void j2_queue_pending_script(struct j2_vm *vm, const char *url, size_t ulen,
                             size_t dom_node) {
  size_t next;
  if (!vm || !url || ulen == 0u || ulen > CAPY_URL_MAX_LEN) return;
  next = (vm->pending_script_tail + 1u) % J2_PENDING_SCRIPTS_MAX;
  if (next == vm->pending_script_head) return;
  memcpy(vm->pending_scripts[vm->pending_script_tail], url, ulen);
  vm->pending_scripts[vm->pending_script_tail][ulen] = '\0';
  vm->pending_script_nodes[vm->pending_script_tail] = dom_node;
  vm->pending_script_tail = next;
}

int j2_take_pending_script(struct j2_vm *vm, char *out_url, size_t out_cap,
                           size_t *out_node) {
  size_t n;
  if (!vm || vm->pending_script_head == vm->pending_script_tail || !out_url || out_cap == 0u)
    return 0;
  n = j2_cstr_len(vm->pending_scripts[vm->pending_script_head]);
  if (n >= out_cap) n = out_cap - 1u;
  memcpy(out_url, vm->pending_scripts[vm->pending_script_head], n);
  out_url[n] = '\0';
  if (out_node) *out_node = vm->pending_script_nodes[vm->pending_script_head];
  vm->pending_script_head = (vm->pending_script_head + 1u) % J2_PENDING_SCRIPTS_MAX;
  return 1;
}

int j2_take_media_dirty(struct j2_vm *vm) {
  int d;
  if (!vm) return 0;
  d = vm->media_dirty;
  vm->media_dirty = 0;
  return d;
}

void j2_notify_mutation(struct j2_vm *vm, size_t target_node) {
  size_t i;
  if (!vm) return;
  for (i = 0u; i < 16u; ++i) {
    if (vm->observers[i].active && vm->observers[i].kind == 1 &&
        (vm->observers[i].target_node == CAPY_DOM_NONE ||
         vm->observers[i].target_node == target_node)) {
      struct j2_arr *recs = j2_arr_new(vm, 1u);
      struct j2_obj *r = j2_obj_new(vm, NULL);
      struct j2_val rv;
      j2_obj_set_c(vm, r, "type", j2_v_str(j2_str_c(vm, "childList")));
      j2_obj_set_c(vm, r, "target", j2_dom_wrap_elem(vm, target_node));
      j2_arr_push(vm, recs, j2_v_obj(r));
      rv = j2_v_arr(recs);
      j2_mtask_push(vm, vm->observers[i].cb, rv);
    }
  }
}

const struct j2_mse_slot *j2_get_mse_slot(const struct j2_vm *vm,
                                          const char *blob_url) {
  size_t id = 0u;
  if (!vm || !blob_url) return NULL;
  if (!j2_mem_eq_ci(blob_url, 14u, "blob:capy-mse/")) return NULL;
  blob_url += 14u;
  if (*blob_url < '0' || *blob_url > '9') return NULL;
  while (*blob_url >= '0' && *blob_url <= '9') {
    id = id * 10u + (size_t)(*blob_url - '0');
    blob_url++;
  }
  if (id >= J2_MSE_MAX_SLOTS || !vm->mse_slots[id].active) return NULL;
  return &vm->mse_slots[id];
}
