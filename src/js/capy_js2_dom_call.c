/*
 * CapyJS 2.0: DOM method/native call dispatch (split <= 900 LOC).
 */
#include "capy_js2_dom_int.h"
#include "capy_js2_ce_shadow.h"

#include <string.h>

struct j2_val j2_dom_call_method(struct j2_vm *vm, struct j2_obj *o,
                                 const char *m, size_t mlen,
                                 const struct j2_val *args, size_t argc) {
  if (o == vm->console_obj) {
    size_t i;
    for (i = 0u; i < argc; ++i) {
      struct j2_str *s = j2_to_str(vm, args[i]);
      if (i > 0u) j2_console_append(vm, " ", 1u);
      j2_console_append(vm, s->data, s->len);
    }
    j2_console_append(vm, "\n", 1u);
    return j2_v_undef();
  }
  if (o->is_iframe_win) {
    if (j2_mem_eq_ci(m, mlen, "postmessage"))
      capy_j2d_post_message(vm, o->dom_node, args, argc);
    return j2_v_undef();
  }
  if (o->is_custom_elements) {
    int handled = 0;
    struct j2_val res = j2_ce_shadow_call(vm, o, m, mlen, args, argc, &handled);
    if (handled) return res;
  }
  if (o->is_storage) {
    if (j2_mem_eq_ci(m, mlen, "setitem") && argc >= 2u) {
      struct j2_str *k = j2_to_str(vm, args[0]);
      struct j2_str *v = j2_to_str(vm, args[1]);
      j2_obj_set(vm, o, k->data, k->len, j2_v_str(v));
      if (vm->hooks.storage_set)
        vm->hooks.storage_set(vm->hooks.user_ctx, o->storage_is_session, k->data, v->data);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "getitem") && argc >= 1u) {
      struct j2_str *k = j2_to_str(vm, args[0]);
      struct j2_val out = j2_v_undef();
      if (j2_obj_get_raw(o, k->data, k->len, &out, NULL)) return out;
      if (vm->hooks.storage_get) {
        char buf[512];
        if (vm->hooks.storage_get(vm->hooks.user_ctx, o->storage_is_session,
                                  k->data, buf, sizeof(buf))) {
          struct j2_val sv = j2_v_str(j2_str_c(vm, buf));
          j2_obj_set(vm, o, k->data, k->len, sv);
          return sv;
        }
      }
      return j2_v_null();
    }
    if (j2_mem_eq_ci(m, mlen, "removeitem") && argc >= 1u) {
      struct j2_str *k = j2_to_str(vm, args[0]);
      j2_obj_del(o, k->data, k->len);
      if (vm->hooks.storage_del)
        vm->hooks.storage_del(vm->hooks.user_ctx, o->storage_is_session, k->data);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "clear")) {
      if (vm->hooks.storage_clr)
        vm->hooks.storage_clr(vm->hooks.user_ctx, o->storage_is_session);
      return j2_v_undef();
    }
  }
  if (o->is_canvas_ctx) {
    struct capy_js_canvas *cv = &vm->canvases[o->canvas_idx];
    double nums[6] = {0}; size_t nn = 0u, i;
    const char *txt = NULL; size_t tlen = 0u;
    if (j2_mem_eq_ci(m, mlen, "measuretext")) {
      struct j2_obj *mt = j2_obj_new(vm, NULL);
      struct j2_str *s = argc ? j2_to_str(vm, args[0]) : j2_str_c(vm, "");
      j2_obj_set_c(vm, mt, "width", j2_v_num(capy_js_canvas2d_measure_text(cv, s->data, s->len)));
      return j2_v_obj(mt);
    }
    if ((j2_mem_eq_ci(m, mlen, "filltext") || j2_mem_eq_ci(m, mlen, "stroketext")) && argc >= 3u) {
      struct j2_str *s = j2_to_str(vm, args[0]);
      txt = s->data; tlen = s->len;
      nums[0] = j2_to_num(args[1]); nums[1] = j2_to_num(args[2]); nn = 2u;
    } else {
      for (i = 0u; i < argc && i < 6u; ++i) nums[nn++] = j2_to_num(args[i]);
    }
    capy_js_canvas2d_op(cv, m, mlen, nums, nn, txt, tlen);
    if (cv->dirty) vm->canvas_dirty = 1;
    return j2_v_undef();
  }
  if (o->is_worker) {
    return j2_worker_call_method(vm, o, m, mlen, args, argc);
  }
  if (o->is_classlist && o->dom_node != CAPY_DOM_NONE && vm->doc && argc) {
    struct j2_str *cls = j2_to_str(vm, args[0]);
    size_t off = 0u, len = 0u;
    char cur[512];
    size_t clen = 0u;
    if (capy_dom_find_attr(vm->doc, &vm->doc->nodes[o->dom_node], "class", &off, &len)) {
      clen = len < sizeof(cur) - 64u ? len : sizeof(cur) - 64u;
      memcpy(cur, vm->doc->strings + off, clen);
    }
    cur[clen] = '\0';
    {
      /* Token-exact search so "card" never falsely matches "card-big". */
      size_t p = 0u, ws = 0u;
      const char *tok_hit = NULL;
      for (;;) {
        int sp = (p >= clen) || cur[p] == ' ' || cur[p] == '\t' || cur[p] == '\n';
        if (sp) {
          if (p > ws && (p - ws) == cls->len &&
              memcmp(cur + ws, cls->data, cls->len) == 0) {
            tok_hit = cur + ws;
            break;
          }
          ws = p + 1u;
        }
        if (p >= clen) break;
        p++;
      }
      if (j2_mem_eq_ci(m, mlen, "contains"))
        return j2_v_bool(tok_hit != NULL);
      if (j2_mem_eq_ci(m, mlen, "add") && !tok_hit &&
          clen + cls->len + 2u < sizeof(cur)) {
        if (clen > 0u) cur[clen++] = ' ';
        memcpy(cur + clen, cls->data, cls->len);
        clen += cls->len; cur[clen] = '\0';
        (void)capy_dom_set_attr(vm->doc, o->dom_node, "class", 5u, cur, clen);
        vm->dom_dirty = 1; vm->style_dirty = 1;
      } else if (j2_mem_eq_ci(m, mlen, "remove") || j2_mem_eq_ci(m, mlen, "toggle")) {
        if (tok_hit) {
          size_t pos = (size_t)(tok_hit - cur), end = pos + cls->len;
          if (end < clen && cur[end] == ' ') end++;
          else if (pos > 0u && cur[pos - 1u] == ' ') pos--;
          memmove(cur + pos, cur + end, clen - end + 1u);
          (void)capy_dom_set_attr(vm->doc, o->dom_node, "class", 5u, cur, j2_cstr_len(cur));
          vm->dom_dirty = 1; vm->style_dirty = 1;
          if (j2_mem_eq_ci(m, mlen, "toggle")) return j2_v_bool(0);
        } else if (j2_mem_eq_ci(m, mlen, "toggle") &&
                   clen + cls->len + 2u < sizeof(cur)) {
          if (clen > 0u) cur[clen++] = ' ';
          memcpy(cur + clen, cls->data, cls->len);
          clen += cls->len; cur[clen] = '\0';
          (void)capy_dom_set_attr(vm->doc, o->dom_node, "class", 5u, cur, clen);
          vm->dom_dirty = 1; vm->style_dirty = 1;
          return j2_v_bool(1);
        }
      }
    }
    return j2_v_undef();
  }
  if ((o == vm->doc_obj || o == vm->window_obj) && vm->doc) {
    if (j2_mem_eq_ci(m, mlen, "getelementbyid") && argc) {
      struct j2_str *id = j2_to_str(vm, args[0]);
      return j2_dom_wrap_elem(vm, capy_dom_find_by_id(vm->doc, id->data, id->len));
    }
    if (j2_mem_eq_ci(m, mlen, "queryselector") && argc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hit = CAPY_DOM_NONE;
      if (capy_j2d_query_nodes(vm, vm->doc->root, sel->data, sel->len, &hit, 1u) > 0u)
        return j2_dom_wrap_elem(vm, hit);
      return j2_v_null();
    }
    if (j2_mem_eq_ci(m, mlen, "queryselectorall") && argc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hits[64], n, i;
      struct j2_arr *a = j2_arr_new(vm, 8u);
      n = capy_j2d_query_nodes(vm, vm->doc->root, sel->data, sel->len, hits, 64u);
      for (i = 0u; i < n; ++i) j2_arr_push(vm, a, j2_dom_wrap_elem(vm, hits[i]));
      return j2_v_arr(a);
    }
    if (j2_mem_eq_ci(m, mlen, "createelement") && argc) {
      struct j2_str *tag = j2_to_str(vm, args[0]);
      return j2_dom_wrap_elem(vm, capy_dom_create_element(vm->doc, tag->data, tag->len));
    }
    if (j2_mem_eq_ci(m, mlen, "createelementns") && argc >= 2u) {
      struct j2_str *tag = j2_to_str(vm, args[1]);
      return j2_dom_wrap_elem(vm, capy_dom_create_element(vm->doc, tag->data, tag->len));
    }
    if (j2_mem_eq_ci(m, mlen, "createtextnode") && argc) {
      struct j2_str *tx = j2_to_str(vm, args[0]);
      size_t idx = capy_dom_create_element(vm->doc, "span", 4u);
      if (idx != CAPY_DOM_NONE) (void)capy_dom_set_text(vm->doc, idx, tx->data, tx->len);
      return j2_dom_wrap_elem(vm, idx);
    }
    if (j2_mem_eq_ci(m, mlen, "createdocumentfragment")) {
      return j2_dom_wrap_elem(vm, capy_dom_create_element(vm->doc, "div", 3u));
    }
    if (j2_mem_eq_ci(m, mlen, "createrange")) {
      struct j2_obj *rg = j2_obj_new(vm, NULL);
      j2_range_init_obj(vm, rg);
      return j2_v_obj(rg);
    }
    if (j2_mem_eq_ci(m, mlen, "execcommand") && argc) {
      struct j2_str *cmd = j2_to_str(vm, args[0]);
      if (j2_mem_eq_ci(cmd->data, cmd->len, "inserttext") && argc >= 3u) {
        struct j2_str *ins = j2_to_str(vm, args[2]);
        return j2_v_bool(j2_edit_text_ex(vm, ins->data, ins->len, 0, "insertText", 1));
      } else if (j2_mem_eq_ci(cmd->data, cmd->len, "delete")) {
        return j2_v_bool(j2_edit_text_ex(vm, NULL, 0u, 1, "deleteContentBackward", 1));
      } else if (j2_mem_eq_ci(cmd->data, cmd->len, "undo")) {
        return j2_v_bool(j2_edit_undo(vm));
      } else if (j2_mem_eq_ci(cmd->data, cmd->len, "redo")) {
        return j2_v_bool(j2_edit_redo(vm));
      } else if (j2_mem_eq_ci(cmd->data, cmd->len, "copy")) {
        capy_j2d_copy(vm->clipboard, sizeof(vm->clipboard), vm->selection_text, j2_cstr_len(vm->selection_text));
      } else if (j2_mem_eq_ci(cmd->data, cmd->len, "bold") ||
                 j2_mem_eq_ci(cmd->data, cmd->len, "italic") ||
                 j2_mem_eq_ci(cmd->data, cmd->len, "underline")) {
        if (vm->active_edit_node != CAPY_DOM_NONE)
          (void)j2_dispatch_simple(vm, "input", vm->active_edit_node);
      }
      return j2_v_bool(1);
    }
    if (j2_mem_eq_ci(m, mlen, "getelementsbytagname") && argc) {
      struct j2_str *tag = j2_to_str(vm, args[0]);
      size_t hits[64], n, i; struct j2_arr *a = j2_arr_new(vm, 8u);
      n = capy_j2d_query_nodes(vm, vm->doc->root, tag->data, tag->len, hits, 64u);
      for (i = 0u; i < n; ++i) j2_arr_push(vm, a, j2_dom_wrap_elem(vm, hits[i]));
      return j2_v_arr(a);
    }
    if (j2_mem_eq_ci(m, mlen, "addeventlistener") && argc >= 2u) {
      struct j2_str *tp = j2_to_str(vm, args[0]);
      int cap = (argc >= 3u) ? j2_to_bool(args[2]) : 0;
      capy_j2d_add_listener_ex(vm, tp->data, tp->len, CAPY_DOM_NONE, args[1], cap);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "postmessage") && o == vm->window_obj) {
      capy_j2d_post_message(vm, CAPY_DOM_NONE, args, argc);
      return j2_v_undef();
    }
  }
  if (o->dom_node != CAPY_DOM_NONE && vm->doc) {
    if (j2_mem_eq_ci(m, mlen, "attachshadow")) {
      return j2_shadow_attach(vm, o, args, argc);
    }
    if (j2_mem_eq_ci(m, mlen, "assignednodes")) {
      return j2_slot_assigned(vm, o, 0);
    }
    if (j2_mem_eq_ci(m, mlen, "assignedelements")) {
      return j2_slot_assigned(vm, o, 1);
    }
    if (j2_mem_eq_ci(m, mlen, "getcontext") && argc) {
      struct j2_str *kind = j2_to_str(vm, args[0]);
      if (j2_str_eq_c(kind, "2d")) {
        struct j2_obj *ctx = j2_obj_new(vm, NULL);
        ctx->is_canvas_ctx = 1u;
        ctx->canvas_idx = capy_j2d_canvas_get(vm, o->dom_node);
        return j2_v_obj(ctx);
      }
      return j2_v_null();
    }
    if (j2_mem_eq_ci(m, mlen, "getattribute") && argc) {
      struct j2_str *name = j2_to_str(vm, args[0]);
      size_t off = 0u, len = 0u;
      if (capy_dom_find_attr(vm->doc, &vm->doc->nodes[o->dom_node], name->data, &off, &len))
        return j2_v_str(j2_str_new(vm, vm->doc->strings + off, len));
      return j2_v_null();
    }
    if (j2_mem_eq_ci(m, mlen, "setattribute") && argc >= 2u) {
      struct j2_str *n = j2_to_str(vm, args[0]);
      struct j2_str *v = j2_to_str(vm, args[1]);
      (void)capy_dom_set_attr(vm->doc, o->dom_node, n->data, n->len, v->data, v->len);
      vm->dom_dirty = 1; vm->style_dirty = 1;
      if (j2_mem_eq_ci(n->data, n->len, "src") || j2_mem_eq_ci(n->data, n->len, "poster"))
        capy_j2d_check_media_script(vm, o->dom_node);
      j2_notify_mutation(vm, o->dom_node);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "hasattribute") && argc) {
      struct j2_str *n = j2_to_str(vm, args[0]);
      size_t off = 0u, len = 0u;
      return j2_v_bool(capy_dom_find_attr(vm->doc, &vm->doc->nodes[o->dom_node], n->data, &off, &len));
    }
    if (j2_mem_eq_ci(m, mlen, "removeattribute") && argc) {
      struct j2_str *n = j2_to_str(vm, args[0]);
      struct capy_dom_node *nd = &vm->doc->nodes[o->dom_node];
      size_t ai;
      for (ai = 0u; ai < nd->attr_count; ++ai) {
        struct capy_dom_attr *a = &vm->doc->attrs[nd->attr_start + ai];
        if (a->name_len == n->len &&
            j2_mem_eq_ci(vm->doc->strings + a->name_off, a->name_len, n->data)) {
          a->name_len = 0u; a->value_len = 0u; a->has_value = 0;
          vm->dom_dirty = 1; vm->style_dirty = 1; j2_notify_mutation(vm, o->dom_node);
          break;
        }
      }
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "removechild") && argc && args[0].kind == J2_OBJ) {
      size_t ch = ((struct j2_obj *)args[0].u.ptr)->dom_node;
      if (ch != CAPY_DOM_NONE && ch < vm->doc->node_count) {
        struct capy_dom_node *par = &vm->doc->nodes[o->dom_node];
        size_t c = par->first_child, prev = CAPY_DOM_NONE;
        while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
          if (c == ch) {
            size_t nx = vm->doc->nodes[c].next_sibling;
            if (prev == CAPY_DOM_NONE) par->first_child = nx;
            else vm->doc->nodes[prev].next_sibling = nx;
            if (par->last_child == c) par->last_child = prev;
            vm->doc->nodes[c].parent = CAPY_DOM_NONE;
            vm->doc->nodes[c].next_sibling = CAPY_DOM_NONE;
            vm->dom_dirty = 1; j2_notify_mutation(vm, o->dom_node);
            break;
          }
          prev = c; c = vm->doc->nodes[c].next_sibling;
        }
      }
      return args[0];
    }
    if (j2_mem_eq_ci(m, mlen, "remove")) {
      size_t par_idx = vm->doc->nodes[o->dom_node].parent;
      if (par_idx != CAPY_DOM_NONE && par_idx < vm->doc->node_count) {
        struct capy_dom_node *par = &vm->doc->nodes[par_idx];
        size_t c = par->first_child, prev = CAPY_DOM_NONE;
        while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
          if (c == o->dom_node) {
            size_t nx = vm->doc->nodes[c].next_sibling;
            if (prev == CAPY_DOM_NONE) par->first_child = nx;
            else vm->doc->nodes[prev].next_sibling = nx;
            if (par->last_child == c) par->last_child = prev;
            vm->doc->nodes[c].parent = CAPY_DOM_NONE;
            vm->doc->nodes[c].next_sibling = CAPY_DOM_NONE;
            vm->dom_dirty = 1; j2_notify_mutation(vm, par_idx);
            break;
          }
          prev = c; c = vm->doc->nodes[c].next_sibling;
        }
      }
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "insertbefore") && argc >= 1u && args[0].kind == J2_OBJ) {
      size_t ch = ((struct j2_obj *)args[0].u.ptr)->dom_node;
      size_t ref = (argc >= 2u && args[1].kind == J2_OBJ) ? ((struct j2_obj *)args[1].u.ptr)->dom_node : CAPY_DOM_NONE;
      if (ch != CAPY_DOM_NONE && ch < vm->doc->node_count) {
        if (ref == CAPY_DOM_NONE) {
          (void)capy_dom_attach_child(vm->doc, o->dom_node, ch);
        } else {
          struct capy_dom_node *par = &vm->doc->nodes[o->dom_node];
          size_t c = par->first_child, prev = CAPY_DOM_NONE;
          while (c != CAPY_DOM_NONE && c < vm->doc->node_count) {
            if (c == ref) {
              vm->doc->nodes[ch].parent = o->dom_node;
              vm->doc->nodes[ch].next_sibling = ref;
              if (prev == CAPY_DOM_NONE) par->first_child = ch;
              else vm->doc->nodes[prev].next_sibling = ch;
              break;
            }
            prev = c; c = vm->doc->nodes[c].next_sibling;
          }
        }
        capy_j2d_check_media_script(vm, ch);
        vm->dom_dirty = 1; j2_notify_mutation(vm, o->dom_node);
      }
      return args[0];
    }
    if (j2_mem_eq_ci(m, mlen, "contains") && argc && args[0].kind == J2_OBJ) {
      size_t cur = ((struct j2_obj *)args[0].u.ptr)->dom_node;
      while (cur != CAPY_DOM_NONE && cur < vm->doc->node_count) {
        if (cur == o->dom_node) return j2_v_bool(1);
        cur = vm->doc->nodes[cur].parent;
      }
      return j2_v_bool(0);
    }
    if (j2_mem_eq_ci(m, mlen, "dispatchevent") && argc && args[0].kind == J2_OBJ) {
      struct j2_obj *ev = (struct j2_obj *)args[0].u.ptr;
      struct j2_val tv;
      if (j2_obj_get_raw(ev, "type", 4u, &tv, NULL) && tv.kind == J2_STR) {
        (void)j2_dispatch_event_obj(vm, ((struct j2_str *)tv.u.ptr)->data, o->dom_node, ev);
        return j2_v_bool(!ev->ev_prevented);
      }
      return j2_v_bool(1);
    }
    if (j2_mem_eq_ci(m, mlen, "appendchild") && argc && args[0].kind == J2_OBJ) {
      struct j2_obj *ch = (struct j2_obj *)args[0].u.ptr;
      if (ch->dom_node != CAPY_DOM_NONE) {
        (void)capy_dom_attach_child(vm->doc, o->dom_node, ch->dom_node);
        capy_j2d_check_media_script(vm, ch->dom_node);
        vm->dom_dirty = 1; vm->style_dirty = 1;
        j2_notify_mutation(vm, o->dom_node);
      }
      return args[0];
    }
    if (j2_mem_eq_ci(m, mlen, "insertadjacenthtml") ||
        j2_mem_eq_ci(m, mlen, "append") || j2_mem_eq_ci(m, mlen, "prepend") ||
        j2_mem_eq_ci(m, mlen, "before") || j2_mem_eq_ci(m, mlen, "after") ||
        j2_mem_eq_ci(m, mlen, "replacewith")) {
      int h = 0;
      struct j2_val rv = j2_dom_call_child_es(vm, o, m, mlen, args, argc, &h);
      if (h) return rv;
    }
    if (j2_mem_eq_ci(m, mlen, "replacechildren")) {
      vm->doc->nodes[o->dom_node].first_child = CAPY_DOM_NONE;
      vm->doc->nodes[o->dom_node].last_child = CAPY_DOM_NONE;
      if (argc && args[0].kind == J2_OBJ && ((struct j2_obj *)args[0].u.ptr)->dom_node != CAPY_DOM_NONE)
        (void)capy_dom_attach_child(vm->doc, o->dom_node, ((struct j2_obj *)args[0].u.ptr)->dom_node);
      vm->dom_dirty = 1; j2_notify_mutation(vm, o->dom_node);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "matches") && argc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hits[64], n, i;
      n = capy_j2d_query_nodes(vm, vm->doc->root, sel->data, sel->len, hits, 64u);
      for (i = 0u; i < n; ++i) if (hits[i] == o->dom_node) return j2_v_bool(1);
      return j2_v_bool(0);
    }
    if (j2_mem_eq_ci(m, mlen, "closest") && argc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hits[64], n, i, cur = o->dom_node;
      n = capy_j2d_query_nodes(vm, vm->doc->root, sel->data, sel->len, hits, 64u);
      while (cur != CAPY_DOM_NONE && cur < vm->doc->node_count) {
        for (i = 0u; i < n; ++i) if (hits[i] == cur) return j2_dom_wrap_elem(vm, cur);
        cur = vm->doc->nodes[cur].parent;
      }
      return j2_v_null();
    }
    if (j2_mem_eq_ci(m, mlen, "play")) {
      struct j2_promise *p = j2_promise_new(vm); struct j2_val pv;
      j2_obj_set_c(vm, o, "_paused", j2_v_bool(0));
      j2_promise_resolve(vm, p, j2_v_undef());
      memset(&pv, 0, sizeof(pv)); pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr; return pv;
    }
    if (j2_mem_eq_ci(m, mlen, "pause")) {
      j2_obj_set_c(vm, o, "_paused", j2_v_bool(1)); return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "canplaytype") && argc) {
      struct j2_str *mt = j2_to_str(vm, args[0]);
      if (vm->hooks.media_can_play) {
        const char *res = vm->hooks.media_can_play(vm->hooks.user_ctx, mt->data);
        return j2_v_str(j2_str_c(vm, res ? res : ""));
      }
      {
        int ok = (j2_find_sub(mt->data, mt->len, "mp4", 3u) != NULL ||
                  j2_find_sub(mt->data, mt->len, "webm", 4u) != NULL ||
                  j2_find_sub(mt->data, mt->len, "wav", 3u) != NULL ||
                  j2_find_sub(mt->data, mt->len, "aac", 3u) != NULL);
        return j2_v_str(j2_str_c(vm, ok ? "probably" : ""));
      }
    }
    if (j2_mem_eq_ci(m, mlen, "focus")) { j2_edit_focus(vm, o->dom_node); return j2_v_undef(); }
    if (j2_mem_eq_ci(m, mlen, "blur")) {
      if (vm->active_edit_node == o->dom_node ||
          j2_edit_host(vm, o->dom_node) == vm->active_edit_node)
        j2_edit_focus(vm, CAPY_DOM_NONE);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "queryselector") && argc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hit = CAPY_DOM_NONE;
      if (capy_j2d_query_nodes(vm, o->dom_node, sel->data, sel->len, &hit, 1u) > 0u)
        return j2_dom_wrap_elem(vm, hit);
      return j2_v_null();
    }
    if (j2_mem_eq_ci(m, mlen, "queryselectorall") && argc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hits[64], n, i;
      struct j2_arr *a = j2_arr_new(vm, 8u);
      n = capy_j2d_query_nodes(vm, o->dom_node, sel->data, sel->len, hits, 64u);
      for (i = 0u; i < n; ++i) j2_arr_push(vm, a, j2_dom_wrap_elem(vm, hits[i]));
      return j2_v_arr(a);
    }
    if (j2_mem_eq_ci(m, mlen, "addeventlistener") && argc >= 2u) {
      struct j2_str *tp = j2_to_str(vm, args[0]);
      int cap = (argc >= 3u) ? j2_to_bool(args[2]) : 0;
      capy_j2d_add_listener_ex(vm, tp->data, tp->len, o->dom_node, args[1], cap);
      return j2_v_undef();
    }
    if (j2_mem_eq_ci(m, mlen, "getboundingclientrect")) {
      struct j2_obj *r = j2_obj_new(vm, NULL);
      int32_t rx = 0, ry = 0, rw = 100, rh = 32;
      if (vm->hooks.get_rect)
        (void)vm->hooks.get_rect(vm->hooks.user_ctx, o->dom_node, &rx, &ry, &rw, &rh);
      j2_obj_set_c(vm, r, "left", j2_v_num((double)rx));
      j2_obj_set_c(vm, r, "x", j2_v_num((double)rx));
      j2_obj_set_c(vm, r, "top", j2_v_num((double)ry));
      j2_obj_set_c(vm, r, "y", j2_v_num((double)ry));
      j2_obj_set_c(vm, r, "width", j2_v_num((double)rw));
      j2_obj_set_c(vm, r, "height", j2_v_num((double)rh));
      j2_obj_set_c(vm, r, "right", j2_v_num((double)(rx + rw)));
      j2_obj_set_c(vm, r, "bottom", j2_v_num((double)(ry + rh)));
      return j2_v_obj(r);
    }
  }
  return j2_v_undef();
}

struct j2_val j2_dom_call_nat(struct j2_vm *vm, uint16_t id, uint16_t aux,
                              size_t node, const struct j2_val *args,
                              size_t argc) {
  (void)aux;
  switch (id) {
  case J2N_CONSOLE_LOG:
    return j2_dom_call_method(vm, vm->console_obj, "log", 3u, args, argc);
  case J2N_DOM_GET_CONTEXT:
    if (argc && j2_str_eq_c(j2_to_str(vm, args[0]), "2d")) {
      struct j2_obj *ctx = j2_obj_new(vm, NULL);
      ctx->is_canvas_ctx = 1u;
      ctx->canvas_idx = capy_j2d_canvas_get(vm, node);
      return j2_v_obj(ctx);
    }
    return j2_v_null();
  case J2N_DOM_ADD_LISTENER:
    if (argc >= 2u) {
      struct j2_str *tp = j2_to_str(vm, args[0]);
      capy_j2d_add_listener(vm, tp->data, tp->len, node, args[1]);
    }
    return j2_v_undef();
  case J2N_DOM_GET_BY_ID:
    if (argc && vm->doc) {
      struct j2_str *id_s = j2_to_str(vm, args[0]);
      return j2_dom_wrap_elem(vm, capy_dom_find_by_id(vm->doc, id_s->data, id_s->len));
    }
    return j2_v_null();
  case J2N_DOM_QS:
    if (argc && vm->doc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hit = CAPY_DOM_NONE;
      if (capy_j2d_query_nodes(vm, node, sel->data, sel->len, &hit, 1u) > 0u)
        return j2_dom_wrap_elem(vm, hit);
    }
    return j2_v_null();
  case J2N_DOM_QSA: {
    struct j2_arr *a = j2_arr_new(vm, 8u);
    if (argc && vm->doc) {
      struct j2_str *sel = j2_to_str(vm, args[0]);
      size_t hits[64], n, i;
      n = capy_j2d_query_nodes(vm, node, sel->data, sel->len, hits, 64u);
      for (i = 0u; i < n; ++i) j2_arr_push(vm, a, j2_dom_wrap_elem(vm, hits[i]));
    }
    return j2_v_arr(a);
  }
  case J2N_FETCH: {
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_val pv;
    pv.kind = J2_PROMISE;
    pv.u.ptr = &p->hdr;
    if (!argc || (!vm->hooks.fetch && !vm->hooks.fetch_ex)) {
      j2_promise_reject(vm, p, j2_v_str(j2_str_c(vm, "fetch unavailable")));
      return pv;
    }
    if (vm->in_fetch_poll) {
      j2_promise_reject(vm, p, j2_make_dom_exception(vm, "Aborted", "AbortError"));
      return pv;
    }
    {
      struct j2_str *url = j2_to_str(vm, args[0]);
      const char *method = "GET", *ct = NULL, *rbody = NULL;
      size_t rblen = 0u, blen = 0u;
      char *body = NULL;
      char req_hdrs[1024];
      int status = 0, aborted = 0, ok = 0;
      const char *resp_hdrs = NULL;
      struct j2_val sig_v = j2_v_undef();
      req_hdrs[0] = '\0';
      if (argc >= 2u && args[1].kind == J2_OBJ) {
        struct j2_obj *init = (struct j2_obj *)args[1].u.ptr;
        struct j2_val mv = j2_obj_get(vm, init, "method", 6u);
        struct j2_val bv = j2_obj_get(vm, init, "body", 4u);
        struct j2_val hv = j2_obj_get(vm, init, "headers", 7u);
        sig_v = j2_obj_get(vm, init, "signal", 6u);
        if (j2_signal_is_aborted(sig_v)) {
          j2_promise_reject(vm, p, j2_make_dom_exception(vm, "Aborted", "AbortError"));
          return pv;
        }
        if (mv.kind == J2_STR) method = ((struct j2_str *)mv.u.ptr)->data;
        if (bv.kind == J2_STR) {
          rbody = ((struct j2_str *)bv.u.ptr)->data;
          rblen = ((struct j2_str *)bv.u.ptr)->len;
        }
        if (hv.kind == J2_OBJ) {
          j2_headers_serialize(vm, (struct j2_obj *)hv.u.ptr, req_hdrs,
                               sizeof(req_hdrs), &ct);
        }
      }
      if (vm->hooks.fetch_ex) {
        struct j2_fetch_req req;
        struct j2_fetch_resp resp;
        memset(&req, 0, sizeof(req));
        memset(&resp, 0, sizeof(resp));
        req.method = method;
        req.url = url->data;
        req.content_type = ct;
        req.headers_raw = req_hdrs[0] ? req_hdrs : NULL;
        req.body = rbody;
        req.body_len = rblen;
        if (sig_v.kind == J2_OBJ) {
          req.is_aborted = j2_signal_aborted_cb;
          req.sig_ctx = sig_v.u.ptr;
        }
        ok = (vm->hooks.fetch_ex(vm->hooks.user_ctx, &req, &resp) == 0);
        status = resp.status;
        body = resp.body;
        blen = resp.body_len;
        resp_hdrs = resp.headers_raw;
        aborted = resp.aborted || j2_signal_is_aborted(sig_v);
      } else {
        ok = (vm->hooks.fetch(vm->hooks.user_ctx, method, url->data, ct, rbody, rblen,
                              &body, &blen, &status) == 0);
        aborted = j2_signal_is_aborted(sig_v);
      }
      if (aborted) {
        j2_promise_reject(vm, p, j2_make_dom_exception(vm, "Aborted", "AbortError"));
        return pv;
      }
      if (ok && status > 0) {
        struct j2_obj *resp = j2_obj_new(vm, NULL);
        struct j2_obj *rhdr = j2_obj_new(vm, NULL);
        struct j2_str *bs = j2_str_new(vm, body ? body : "", blen);
        rhdr->is_headers = 1u;
        if (resp_hdrs) j2_headers_parse_raw(vm, rhdr, resp_hdrs);
        j2_obj_set_c(vm, resp, "ok", j2_v_bool(status >= 200 && status < 300));
        j2_obj_set_c(vm, resp, "status", j2_v_num((double)status));
        j2_obj_set_c(vm, resp, "url", j2_v_str(url));
        j2_obj_set_c(vm, resp, "headers", j2_v_obj(rhdr));
        if (sig_v.kind == J2_OBJ) j2_obj_set_c(vm, resp, "_signal", sig_v);
        j2_obj_set_c(vm, resp, "_body", j2_v_str(bs));
        j2_obj_set_c(vm, resp, "text", j2_v_nat(J2N_RESP_TEXT, 0u, (size_t)resp));
        j2_obj_set_c(vm, resp, "json", j2_v_nat(J2N_RESP_JSON, 0u, (size_t)resp));
        j2_obj_set_c(vm, resp, "arrayBuffer", j2_v_nat(J2N_RESP_ARRAYBUF, 0u, (size_t)resp));
        j2_promise_resolve(vm, p, j2_v_obj(resp));
      } else {
        j2_promise_reject(vm, p, j2_v_str(j2_str_c(vm, "network error")));
      }
    }
    return pv;
  }
  case J2N_RESP_ARRAYBUF: {
    struct j2_obj *resp = (struct j2_obj *)node;
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_val sv = j2_obj_get(vm, resp, "_signal", 7u);
    struct j2_val bv, pv;
    memset(&pv, 0, sizeof(pv)); pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr;
    if (j2_signal_is_aborted(sv)) {
      j2_promise_reject(vm, p, j2_make_dom_exception(vm, "Aborted", "AbortError"));
      return pv;
    }
    bv = j2_obj_get(vm, resp, "_body", 5u);
    {
      struct j2_str *bs = j2_to_str(vm, bv);
      struct j2_obj *ab = j2_obj_new(vm, NULL);
      ab->is_arraybuf = 1u;
      ab->backing = j2_typed_new(vm, 1, bs->len);
      if (ab->backing && ab->backing->bytes && bs->len > 0u)
        memcpy(ab->backing->bytes, bs->data, bs->len);
      j2_obj_set_c(vm, ab, "byteLength", j2_v_num((double)bs->len));
      j2_promise_resolve(vm, p, j2_v_obj(ab));
    }
    return pv;
  }
  case J2N_RESP_TEXT: {
    struct j2_obj *resp = (struct j2_obj *)node;
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_val sv = j2_obj_get(vm, resp, "_signal", 7u);
    struct j2_val pv;
    memset(&pv, 0, sizeof(pv)); pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr;
    if (j2_signal_is_aborted(sv)) {
      j2_promise_reject(vm, p, j2_make_dom_exception(vm, "Aborted", "AbortError"));
      return pv;
    }
    j2_promise_resolve(vm, p, j2_obj_get(vm, resp, "_body", 5u));
    return pv;
  }
  case J2N_RESP_JSON: {
    struct j2_obj *resp = (struct j2_obj *)node;
    struct j2_promise *p = j2_promise_new(vm);
    struct j2_val sv = j2_obj_get(vm, resp, "_signal", 7u);
    struct j2_val bv, pv;
    memset(&pv, 0, sizeof(pv)); pv.kind = J2_PROMISE; pv.u.ptr = &p->hdr;
    if (j2_signal_is_aborted(sv)) {
      j2_promise_reject(vm, p, j2_make_dom_exception(vm, "Aborted", "AbortError"));
      return pv;
    }
    bv = j2_obj_get(vm, resp, "_body", 5u);
    {
      struct j2_str *bs = j2_to_str(vm, bv);
      j2_promise_resolve(vm, p, j2_json_parse(vm, bs->data, bs->len));
    }
    return pv;
  }
  case J2N_SET_TIMEOUT:
  case J2N_SET_INTERVAL: {
    uint64_t ms = argc >= 2u ? (uint64_t)j2_to_num(args[1]) : 0u;
    size_t i;
    if (argc < 1u) return j2_v_num(0.0);
    for (i = 0u; i < 32u; ++i) {
      if (!vm->timers[i].active) {
        uint32_t tid = ++vm->next_timer_id;
        vm->timers[i].id = tid;
        vm->timers[i].active = 1;
        vm->timers[i].repeat = (id == J2N_SET_INTERVAL);
        vm->timers[i].interval_ms = ms ? ms : 1u;
        vm->timers[i].next_fire_ms = vm->now_ms + ms;
        vm->timers[i].fn = args[0];
        return j2_v_num((double)tid);
      }
    }
    return j2_v_num(0.0);
  }
  case J2N_CLEAR_TIMEOUT:
  case J2N_CLEAR_INTERVAL: {
    uint32_t tid = argc ? (uint32_t)j2_to_num(args[0]) : 0u;
    size_t i;
    for (i = 0u; i < 32u; ++i) if (vm->timers[i].id == tid) vm->timers[i].active = 0;
    return j2_v_undef();
  }
  case J2N_RAF: {
    size_t i;
    if (argc < 1u) return j2_v_num(0.0);
    for (i = 0u; i < 16u; ++i) {
      if (!vm->rafs[i].active) {
        uint32_t tid = ++vm->next_timer_id;
        vm->rafs[i].id = tid;
        vm->rafs[i].active = 1;
        vm->rafs[i].fn = args[0];
        return j2_v_num((double)tid);
      }
    }
    return j2_v_num(0.0);
  }
  case J2N_CANCEL_RAF: {
    uint32_t tid = argc ? (uint32_t)j2_to_num(args[0]) : 0u;
    size_t i;
    for (i = 0u; i < 16u; ++i) if (vm->rafs[i].id == tid) vm->rafs[i].active = 0;
    return j2_v_undef();
  }
  case J2N_HIST_PUSH:
  case J2N_HIST_REPLACE:
    if (argc >= 3u) {
      struct j2_str *u = j2_to_str(vm, args[2]);
      j2_obj_set_c(vm, vm->location_obj, "href", j2_v_str(u));
    }
    return j2_v_undef();
  case J2N_EV_PREVENT: {
    struct j2_obj *ev = (struct j2_obj *)node;
    if (ev) ev->ev_prevented = 1u;
    return j2_v_undef();
  }
  case J2N_EV_STOP: {
    struct j2_obj *ev = (struct j2_obj *)node;
    if (ev) ev->ev_stopped = 1u;
    return j2_v_undef();
  }
  case J2N_PROMISE_RESOLVE_CB:
    j2_promise_resolve(vm, (struct j2_promise *)node, argc ? args[0] : j2_v_undef());
    return j2_v_undef();
  case J2N_PROMISE_REJECT_CB:
    j2_promise_reject(vm, (struct j2_promise *)node, argc ? args[0] : j2_v_undef());
    return j2_v_undef();
  case J2N_POST_MESSAGE:
    capy_j2d_post_message(vm, node, args, argc);
    return j2_v_undef();
  default: return j2_webapi_call_nat(vm, id, aux, node, args, argc);
  }
}

struct j2_val j2_crypto_digest(struct j2_vm *vm, const struct j2_val *args,
                               size_t argc) {
  struct j2_promise *p = j2_promise_new(vm);
  struct j2_val pv;
  const char *alg = NULL;
  size_t alen = 0u, slen = 0u;
  const uint8_t *src = NULL;
  uint8_t dig[32];
  struct j2_obj *ab;
  memset(&pv, 0, sizeof(pv));
  pv.kind = J2_PROMISE;
  pv.u.ptr = &p->hdr;
  if (argc >= 1u && args[0].kind == J2_STR) {
    struct j2_str *s = (struct j2_str *)args[0].u.ptr;
    alg = s->data; alen = s->len;
  } else if (argc >= 1u && args[0].kind == J2_OBJ) {
    struct j2_val nv = j2_obj_get(vm, (struct j2_obj *)args[0].u.ptr, "name", 4u);
    if (nv.kind == J2_STR) {
      struct j2_str *s = (struct j2_str *)nv.u.ptr;
      alg = s->data; alen = s->len;
    }
  }
  if (!alg || !j2_mem_eq_ci(alg, alen, "sha-256")) {
    j2_promise_reject(vm, p, j2_make_dom_exception(vm, "Unsupported algorithm", "NotSupportedError"));
    return pv;
  }
  if (!vm->hooks.sha256) {
    j2_promise_reject(vm, p, j2_make_dom_exception(vm, "SHA-256 unavailable", "NotSupportedError"));
    return pv;
  }
  if (argc >= 2u && args[1].kind == J2_TYPED) {
    struct j2_typed *t = (struct j2_typed *)args[1].u.ptr;
    src = t->bytes;
    slen = t->len * (t->elem_kind == 5 ? 4u : (size_t)t->elem_kind);
  } else if (argc >= 2u && args[1].kind == J2_OBJ &&
             ((struct j2_obj *)args[1].u.ptr)->backing) {
    struct j2_typed *b = ((struct j2_obj *)args[1].u.ptr)->backing;
    src = b->bytes; slen = b->len;
  } else {
    j2_promise_reject(vm, p, j2_make_dom_exception(vm, "Invalid buffer", "TypeError"));
    return pv;
  }
  if (vm->hooks.sha256(vm->hooks.user_ctx, src, slen, dig) != 0) {
    j2_promise_reject(vm, p, j2_make_dom_exception(vm, "Digest failed", "OperationError"));
    return pv;
  }
  ab = j2_obj_new(vm, NULL);
  ab->is_arraybuf = 1u;
  ab->backing = j2_typed_new(vm, 1, 32u);
  if (ab->backing && ab->backing->bytes) memcpy(ab->backing->bytes, dig, 32u);
  j2_obj_set_c(vm, ab, "byteLength", j2_v_num(32.0));
  j2_promise_resolve(vm, p, j2_v_obj(ab));
  return pv;
}

static void j2d_copy_lo(char *dst, size_t cap, const char *src, size_t len) {
  size_t i;
  for (i = 0u; i < len && i + 1u < cap; ++i)
    dst[i] = (src[i] >= 'A' && src[i] <= 'Z') ? (char)(src[i] + 32) : src[i];
  if (cap > 0u) dst[i] = '\0';
}

void capy_j2d_populate_location(struct j2_vm *vm) {
  const char *u;
  char orig[256], proto[32], host[256], hname[256], port[16];
  char path[512], search[512], hash[256];
  size_t ulen, colon = 0u, i, p = 0u;
  int has_c = 0, is_hier = 0, is_http = 0, is_https = 0;
  if (!vm || !vm->location_obj) return;
  u = vm->page_url; ulen = j2_cstr_len(u);
  orig[0] = proto[0] = host[0] = hname[0] = port[0] = path[0] = search[0] = hash[0] = '\0';
  (void)capy_j2d_origin(u, orig, sizeof(orig));
  for (i = 0u; i < ulen && u[i] != '/' && u[i] != '?' && u[i] != '#'; ++i)
    if (u[i] == ':') { colon = i; has_c = 1; break; }
  if (has_c && colon > 0u) {
    j2d_copy_lo(proto, sizeof(proto), u, colon + 1u);
    is_http = (strcmp(proto, "http:") == 0);
    is_https = (strcmp(proto, "https:") == 0);
    if (colon + 2u < ulen && u[colon + 1u] == '/' && u[colon + 2u] == '/') {
      is_hier = 1; p = colon + 3u;
    } else p = colon + 1u;
  }
  if (is_hier) {
    size_t as = p, ae, hs, he, ps = 0u, pe = 0u, at = as;
    int has_at = 0, in_br = 0, has_pt = 0;
    while (p < ulen && u[p] != '/' && u[p] != '?' && u[p] != '#')
      { if (u[p] == '@') { at = p; has_at = 1; } p++; }
    ae = p; hs = has_at ? (at + 1u) : as; he = ae;
    for (i = hs; i < ae; ++i) {
      if (u[i] == '[') in_br = 1;
      else if (u[i] == ']') in_br = 0;
      else if (u[i] == ':' && !in_br) { he = i; ps = i + 1u; pe = ae; has_pt = 1; break; }
    }
    j2d_copy_lo(hname, sizeof(hname), u + hs, he - hs);
    if (has_pt && pe > ps) {
      capy_j2d_copy(port, sizeof(port), u + ps, pe - ps);
      if ((is_http && strcmp(port, "80") == 0) || (is_https && strcmp(port, "443") == 0))
        port[0] = '\0';
    }
    capy_j2d_copy(host, sizeof(host), hname, j2_cstr_len(hname));
    if (port[0] != '\0') {
      size_t hl = j2_cstr_len(host);
      if (hl + 1u < sizeof(host)) {
        host[hl] = ':';
        capy_j2d_copy(host + hl + 1u, sizeof(host) - hl - 1u, port, j2_cstr_len(port));
      }
    }
    if (p < ulen && u[p] == '/') {
      size_t rs = p; while (p < ulen && u[p] != '?' && u[p] != '#') p++;
      capy_j2d_copy(path, sizeof(path), u + rs, p - rs);
    } else { path[0] = '/'; path[1] = '\0'; }
  } else {
    size_t rs = p; while (p < ulen && u[p] != '?' && u[p] != '#') p++;
    if (p > rs) capy_j2d_copy(path, sizeof(path), u + rs, p - rs);
  }
  if (p < ulen && u[p] == '?') {
    size_t qs = p; while (p < ulen && u[p] != '#') p++;
    if (p - qs > 1u) capy_j2d_copy(search, sizeof(search), u + qs, p - qs);
  }
  if (p < ulen && u[p] == '#' && ulen - p > 1u)
    capy_j2d_copy(hash, sizeof(hash), u + p, ulen - p);
  j2_obj_set_c(vm, vm->location_obj, "href", j2_v_str(j2_str_c(vm, u)));
  j2_obj_set_c(vm, vm->location_obj, "origin", j2_v_str(j2_str_c(vm, orig)));
  j2_obj_set_c(vm, vm->location_obj, "protocol", j2_v_str(j2_str_c(vm, proto)));
  j2_obj_set_c(vm, vm->location_obj, "host", j2_v_str(j2_str_c(vm, host)));
  j2_obj_set_c(vm, vm->location_obj, "hostname", j2_v_str(j2_str_c(vm, hname)));
  j2_obj_set_c(vm, vm->location_obj, "port", j2_v_str(j2_str_c(vm, port)));
  j2_obj_set_c(vm, vm->location_obj, "pathname", j2_v_str(j2_str_c(vm, path)));
  j2_obj_set_c(vm, vm->location_obj, "search", j2_v_str(j2_str_c(vm, search)));
  j2_obj_set_c(vm, vm->location_obj, "hash", j2_v_str(j2_str_c(vm, hash)));
}
