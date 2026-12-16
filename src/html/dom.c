#include "dom_internal.h"

#include <string.h>

#include "html_entities.h"

void capy_dom_warn(struct capy_dom_doc *doc, enum capy_dom_warning code) {
  size_t i;
  for (i = 0; i < doc->warnings.count; i++) {
    if (doc->warnings.codes[i] == code) {
      return; /* record each warning once */
    }
  }
  if (doc->warnings.count < CAPY_DOM_WARN_MAX) {
    doc->warnings.codes[doc->warnings.count++] = code;
  }
}

int capy_dom_arena_put(struct capy_dom_doc *doc, char c) {
  if (doc->string_len >= CAPY_DOM_STRING_ARENA) {
    capy_dom_warn(doc, CAPY_DOM_WARN_STRING_BUDGET);
    doc->truncated = 1;
    return 0;
  }
  doc->strings[doc->string_len++] = c;
  return 1;
}

static char dom_to_lower(int c) {
  if (c >= 'A' && c <= 'Z') {
    return (char)(c - 'A' + 'a');
  }
  return (char)c;
}

/* A byte that must be dropped from interned strings (non-whitespace control). */
static int dom_drop_byte(uint32_t c) {
  if (c == 0x09u || c == 0x0Au || c == 0x0Cu || c == 0x0Du) {
    return 0; /* HTML whitespace is preserved in the DOM */
  }
  return c < 0x20u || c == 0x7Fu;
}

int capy_dom_intern(struct capy_dom_doc *doc, const char *src, size_t len,
                    int lower, int decode, size_t *off, size_t *out_len) {
  size_t start = doc->string_len;
  size_t i = 0;
  int ok = 1;

  while (i < len) {
    unsigned char c = (unsigned char)src[i];

    if (decode && c == '&') {
      uint32_t cp;
      size_t consumed = capy_html_charref_at(src + i, len - i, &cp);
      if (consumed > 0) {
        if (cp != CAPY_CP_INVALID && !dom_drop_byte(cp)) {
          char u[4];
          size_t k = capy_utf8_encode(cp, u);
          size_t j;
          for (j = 0; j < k; j++) {
            if (!capy_dom_arena_put(doc, u[j])) {
              ok = 0;
              break;
            }
          }
        }
        i += consumed;
        if (!ok) {
          break;
        }
        continue;
      }
    }

    if (!dom_drop_byte((uint32_t)c)) {
      char ch = lower ? dom_to_lower((int)c) : (char)c;
      if (!capy_dom_arena_put(doc, ch)) {
        ok = 0;
        break;
      }
    }
    i++;
  }

  *off = start;
  *out_len = doc->string_len - start;
  return ok;
}

size_t capy_dom_new_node(struct capy_dom_doc *doc,
                         enum capy_dom_node_type type) {
  struct capy_dom_node *n;
  if (doc->node_count >= CAPY_DOM_MAX_NODES) {
    capy_dom_warn(doc, CAPY_DOM_WARN_NODE_BUDGET);
    doc->truncated = 1;
    return CAPY_DOM_NONE;
  }
  n = &doc->nodes[doc->node_count];
  n->type = type;
  n->name[0] = '\0';
  n->attr_start = 0;
  n->attr_count = 0;
  n->text_off = 0;
  n->text_len = 0;
  n->parent = CAPY_DOM_NONE;
  n->first_child = CAPY_DOM_NONE;
  n->last_child = CAPY_DOM_NONE;
  n->next_sibling = CAPY_DOM_NONE;
  return doc->node_count++;
}

void capy_dom_append_child(struct capy_dom_doc *doc, size_t parent,
                           size_t child) {
  struct capy_dom_node *p;
  if (parent >= doc->node_count || child >= doc->node_count) {
    return;
  }
  p = &doc->nodes[parent];
  doc->nodes[child].parent = parent;
  if (p->first_child == CAPY_DOM_NONE) {
    p->first_child = child;
    p->last_child = child;
  } else {
    doc->nodes[p->last_child].next_sibling = child;
    p->last_child = child;
  }
}

const struct capy_dom_node *capy_dom_node_at(const struct capy_dom_doc *doc,
                                             size_t index) {
  if (!doc || index >= doc->node_count) {
    return NULL;
  }
  return &doc->nodes[index];
}

const char *capy_dom_string(const struct capy_dom_doc *doc, size_t off) {
  if (!doc || off > doc->string_len) {
    return NULL;
  }
  return doc->strings + off;
}

int capy_dom_find_attr(const struct capy_dom_doc *doc,
                       const struct capy_dom_node *node, const char *name,
                       size_t *value_off, size_t *value_len) {
  size_t i;
  size_t nlen;
  if (!doc || !node || !name) {
    return 0;
  }
  nlen = strlen(name);
  for (i = 0; i < node->attr_count; i++) {
    const struct capy_dom_attr *a = &doc->attrs[node->attr_start + i];
    if (a->name_len == nlen &&
        memcmp(doc->strings + a->name_off, name, nlen) == 0) {
      if (value_off) {
        *value_off = a->value_off;
      }
      if (value_len) {
        *value_len = a->value_len;
      }
      return 1;
    }
  }
  return 0;
}

static void dom_collect_text(const struct capy_dom_doc *doc, size_t node_idx,
                             size_t depth, char *out, size_t out_cap,
                             size_t *written) {
  const struct capy_dom_node *n;
  size_t child;
  if (!doc || node_idx >= doc->node_count || depth > CAPY_DOM_MAX_DEPTH) {
    return;
  }
  n = &doc->nodes[node_idx];
  if (n->type == CAPY_DOM_TEXT) {
    if (out && out_cap > 0 && *written + 1u < out_cap && n->text_len > 0) {
      size_t avail = (out_cap - 1u) - *written;
      size_t take = n->text_len < avail ? n->text_len : avail;
      if (n->text_off <= doc->string_len &&
          take <= doc->string_len - n->text_off) {
        memcpy(out + *written, doc->strings + n->text_off, take);
        *written += take;
      }
    }
    return;
  }
  child = n->first_child;
  while (child != CAPY_DOM_NONE && child < doc->node_count) {
    dom_collect_text(doc, child, depth + 1u, out, out_cap, written);
    child = doc->nodes[child].next_sibling;
  }
}

size_t capy_dom_find_by_id(const struct capy_dom_doc *doc, const char *id,
                           size_t id_len) {
  size_t i;
  if (!doc || !id) {
    return CAPY_DOM_NONE;
  }
  for (i = 0; i < doc->node_count; i++) {
    const struct capy_dom_node *n = &doc->nodes[i];
    size_t off = 0;
    size_t len = 0;
    if (n->type != CAPY_DOM_ELEMENT) {
      continue;
    }
    if (capy_dom_find_attr(doc, n, "id", &off, &len) && len == id_len &&
        off <= doc->string_len && len <= doc->string_len - off &&
        (len == 0 || memcmp(doc->strings + off, id, len) == 0)) {
      return i;
    }
  }
  return CAPY_DOM_NONE;
}

size_t capy_dom_get_text(const struct capy_dom_doc *doc, size_t node_idx,
                         char *out, size_t out_cap) {
  size_t written = 0;
  if (out && out_cap > 0) {
    out[0] = '\0';
  }
  if (!doc || node_idx >= doc->node_count) {
    return 0;
  }
  dom_collect_text(doc, node_idx, 0u, out, out_cap, &written);
  if (out && out_cap > 0) {
    out[written < out_cap ? written : out_cap - 1u] = '\0';
  }
  return written;
}

int capy_dom_set_text(struct capy_dom_doc *doc, size_t node_idx,
                      const char *text, size_t text_len) {
  size_t off = 0;
  size_t out_len = 0;
  size_t tidx;
  struct capy_dom_node *n;
  if (!doc || (!text && text_len != 0) || node_idx >= doc->node_count) {
    return 0;
  }
  if (doc->nodes[node_idx].type != CAPY_DOM_ELEMENT) {
    return 0;
  }
  if (text_len > 0 &&
      !capy_dom_intern(doc, text, text_len, 0, 0, &off, &out_len)) {
    return 0;
  }
  n = &doc->nodes[node_idx];
  if (n->first_child != CAPY_DOM_NONE && n->first_child < doc->node_count &&
      doc->nodes[n->first_child].type == CAPY_DOM_TEXT) {
    tidx = n->first_child;
    doc->nodes[tidx].text_off = off;
    doc->nodes[tidx].text_len = out_len;
    doc->nodes[tidx].next_sibling = CAPY_DOM_NONE;
    doc->nodes[tidx].parent = node_idx;
    n->last_child = tidx;
    return 1;
  }
  tidx = capy_dom_new_node(doc, CAPY_DOM_TEXT);
  if (tidx == CAPY_DOM_NONE) {
    return 0;
  }
  n = &doc->nodes[node_idx];
  doc->nodes[tidx].text_off = off;
  doc->nodes[tidx].text_len = out_len;
  doc->nodes[tidx].parent = node_idx;
  doc->nodes[tidx].next_sibling = CAPY_DOM_NONE;
  n->first_child = tidx;
  n->last_child = tidx;
  return 1;
}

static size_t dom_find_first_tag(const struct capy_dom_doc *doc,
                                 const char *tag) {
  size_t i;
  if (!doc || !tag) {
    return CAPY_DOM_NONE;
  }
  for (i = 0; i < doc->node_count; i++) {
    if (doc->nodes[i].type == CAPY_DOM_ELEMENT &&
        strcmp(doc->nodes[i].name, tag) == 0) {
      return i;
    }
  }
  return CAPY_DOM_NONE;
}

size_t capy_dom_get_title(const struct capy_dom_doc *doc, char *out,
                          size_t out_cap) {
  size_t idx = dom_find_first_tag(doc, "title");
  if (idx == CAPY_DOM_NONE) {
    if (out && out_cap > 0) {
      out[0] = '\0';
    }
    return 0;
  }
  return capy_dom_get_text(doc, idx, out, out_cap);
}

int capy_dom_set_title(struct capy_dom_doc *doc, const char *title,
                       size_t title_len) {
  size_t idx;
  size_t parent;
  if (!doc || (!title && title_len != 0)) {
    return 0;
  }
  idx = dom_find_first_tag(doc, "title");
  if (idx == CAPY_DOM_NONE) {
    parent = dom_find_first_tag(doc, "head");
    if (parent == CAPY_DOM_NONE) {
      parent = doc->root;
    }
    idx = capy_dom_new_node(doc, CAPY_DOM_ELEMENT);
    if (idx == CAPY_DOM_NONE) {
      return 0;
    }
    memcpy(doc->nodes[idx].name, "title", 6u);
    capy_dom_append_child(doc, parent, idx);
  }
  return capy_dom_set_text(doc, idx, title, title_len);
}

int capy_dom_set_attr(struct capy_dom_doc *doc, size_t node_idx,
                      const char *name, size_t name_len,
                      const char *value, size_t value_len) {
  struct capy_dom_node *n;
  size_t noff = 0;
  size_t nlen = 0;
  size_t voff = 0;
  size_t vlen = 0;
  size_t i;
  size_t need;
  if (!doc || !name || name_len == 0 || (!value && value_len != 0) ||
      node_idx >= doc->node_count) {
    return 0;
  }
  n = &doc->nodes[node_idx];
  if (n->type != CAPY_DOM_ELEMENT) {
    return 0;
  }
  for (i = 0; i < n->attr_count; i++) {
    struct capy_dom_attr *a = &doc->attrs[n->attr_start + i];
    size_t k;
    if (a->name_len != name_len || a->name_off + a->name_len > doc->string_len) {
      continue;
    }
    for (k = 0; k < name_len; k++) {
      if (dom_to_lower((unsigned char)name[k]) != doc->strings[a->name_off + k]) {
        break;
      }
    }
    if (k == name_len) {
      if (value_len > 0 &&
          !capy_dom_intern(doc, value, value_len, 0, 0, &voff, &vlen)) {
        return 0;
      }
      a->value_off = voff;
      a->value_len = vlen;
      a->has_value = 1;
      return 1;
    }
  }
  need = (n->attr_count == 0 || n->attr_start + n->attr_count == doc->attr_count)
             ? 1u
             : (n->attr_count + 1u);
  if (doc->attr_count + need > CAPY_DOM_MAX_ATTRS) {
    capy_dom_warn(doc, CAPY_DOM_WARN_ATTR_BUDGET);
    doc->truncated = 1;
    return 0;
  }
  if (!capy_dom_intern(doc, name, name_len, 1, 0, &noff, &nlen)) {
    return 0;
  }
  if (value_len > 0 &&
      !capy_dom_intern(doc, value, value_len, 0, 0, &voff, &vlen)) {
    return 0;
  }
  if (n->attr_count == 0) {
    n->attr_start = doc->attr_count;
  } else if (n->attr_start + n->attr_count != doc->attr_count) {
    size_t old_start = n->attr_start;
    n->attr_start = doc->attr_count;
    for (i = 0; i < n->attr_count; i++) {
      doc->attrs[doc->attr_count++] = doc->attrs[old_start + i];
    }
  }
  doc->attrs[doc->attr_count].name_off = noff;
  doc->attrs[doc->attr_count].name_len = nlen;
  doc->attrs[doc->attr_count].value_off = voff;
  doc->attrs[doc->attr_count].value_len = vlen;
  doc->attrs[doc->attr_count].has_value = 1;
  doc->attr_count++;
  n->attr_count++;
  return 1;
}

size_t capy_dom_query_selector(const struct capy_dom_doc *doc, const char *sel,
                               size_t sel_len) {
  size_t i;
  if (!doc || !sel) {
    return CAPY_DOM_NONE;
  }
  while (sel_len > 0 && (unsigned char)sel[0] <= 0x20u) {
    sel++;
    sel_len--;
  }
  while (sel_len > 0 && (unsigned char)sel[sel_len - 1u] <= 0x20u) {
    sel_len--;
  }
  if (sel_len == 0) {
    return CAPY_DOM_NONE;
  }
  if (sel[0] == '#') {
    if (sel_len < 2u) {
      return CAPY_DOM_NONE;
    }
    return capy_dom_find_by_id(doc, sel + 1, sel_len - 1u);
  }
  if (sel[0] == '.') {
    const char *cls = sel + 1;
    size_t clen = sel_len - 1u;
    if (clen == 0) {
      return CAPY_DOM_NONE;
    }
    for (i = 0; i < doc->node_count; i++) {
      const struct capy_dom_node *n = &doc->nodes[i];
      size_t voff = 0;
      size_t vlen = 0;
      size_t p = 0;
      if (n->type != CAPY_DOM_ELEMENT ||
          !capy_dom_find_attr(doc, n, "class", &voff, &vlen)) {
        continue;
      }
      while (p < vlen) {
        size_t s;
        while (p < vlen && (unsigned char)doc->strings[voff + p] <= 0x20u) {
          p++;
        }
        s = p;
        while (p < vlen && (unsigned char)doc->strings[voff + p] > 0x20u) {
          p++;
        }
        if (p - s == clen &&
            memcmp(doc->strings + voff + s, cls, clen) == 0) {
          return i;
        }
      }
    }
    return CAPY_DOM_NONE;
  }
  if (sel_len > CAPY_DOM_TAG_MAX) {
    return CAPY_DOM_NONE;
  }
  for (i = 0; i < doc->node_count; i++) {
    const struct capy_dom_node *n = &doc->nodes[i];
    size_t k;
    if (n->type != CAPY_DOM_ELEMENT || strlen(n->name) != sel_len) {
      continue;
    }
    for (k = 0; k < sel_len; k++) {
      if (dom_to_lower((unsigned char)sel[k]) != n->name[k]) {
        break;
      }
    }
    if (k == sel_len) {
      return i;
    }
  }
  return CAPY_DOM_NONE;
}

size_t capy_dom_create_element(struct capy_dom_doc *doc, const char *tag,
                               size_t tag_len) {
  size_t idx;
  size_t i;
  if (!doc || !tag || tag_len == 0 || tag_len > CAPY_DOM_TAG_MAX) {
    return CAPY_DOM_NONE;
  }
  idx = capy_dom_new_node(doc, CAPY_DOM_ELEMENT);
  if (idx == CAPY_DOM_NONE) {
    return CAPY_DOM_NONE;
  }
  for (i = 0; i < tag_len; i++) {
    doc->nodes[idx].name[i] = dom_to_lower((unsigned char)tag[i]);
  }
  doc->nodes[idx].name[tag_len] = '\0';
  return idx;
}

int capy_dom_attach_child(struct capy_dom_doc *doc, size_t parent_idx,
                          size_t child_idx) {
  size_t cur;
  size_t guard = 0;
  if (!doc || parent_idx >= doc->node_count || child_idx >= doc->node_count ||
      parent_idx == child_idx) {
    return 0;
  }
  if (doc->nodes[parent_idx].type != CAPY_DOM_ELEMENT &&
      doc->nodes[parent_idx].type != CAPY_DOM_DOCUMENT) {
    return 0;
  }
  if (doc->nodes[child_idx].parent != CAPY_DOM_NONE ||
      child_idx == doc->root) {
    return 0;
  }
  cur = parent_idx;
  while (cur != CAPY_DOM_NONE && cur < doc->node_count &&
         guard++ <= CAPY_DOM_MAX_NODES) {
    if (cur == child_idx) {
      return 0;
    }
    cur = doc->nodes[cur].parent;
  }
  capy_dom_append_child(doc, parent_idx, child_idx);
  return 1;
}

static int dom_is_space(unsigned char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static int dom_eq_ci(const char *s, size_t len, const char *lit) {
  size_t i;
  size_t llen = strlen(lit);
  if (len != llen) return 0;
  for (i = 0; i < llen; i++) {
    if (dom_to_lower((unsigned char)s[i]) != dom_to_lower((unsigned char)lit[i])) {
      return 0;
    }
  }
  return 1;
}

static void dom_copy_bounded(char *dst, size_t cap, const char *src,
                             size_t len) {
  size_t take;
  if (!dst || cap == 0) return;
  take = len < cap - 1u ? len : cap - 1u;
  if (take > 0 && src) memcpy(dst, src, take);
  dst[take] = '\0';
}

size_t capy_dom_find_enclosing_form(const struct capy_dom_doc *doc,
                                    size_t node_idx) {
  size_t cur = node_idx;
  size_t guard = 0;
  if (!doc || node_idx >= doc->node_count) return CAPY_DOM_NONE;
  while (cur != CAPY_DOM_NONE && cur < doc->node_count &&
         guard++ <= CAPY_DOM_MAX_NODES) {
    if (doc->nodes[cur].type == CAPY_DOM_ELEMENT &&
        strcmp(doc->nodes[cur].name, "form") == 0) {
      return cur;
    }
    cur = doc->nodes[cur].parent;
  }
  return CAPY_DOM_NONE;
}

static void dom_select_value(const struct capy_dom_doc *doc, size_t select_idx,
                             char *out, size_t out_cap) {
  size_t child, first_opt = CAPY_DOM_NONE, sel_opt = CAPY_DOM_NONE, pick;
  size_t voff = 0, vlen = 0;
  out[0] = '\0';
  if (capy_dom_find_attr(doc, &doc->nodes[select_idx], "value", &voff, &vlen)) {
    dom_copy_bounded(out, out_cap, doc->strings + voff, vlen);
    return;
  }
  child = doc->nodes[select_idx].first_child;
  while (child != CAPY_DOM_NONE && child < doc->node_count) {
    const struct capy_dom_node *cn = &doc->nodes[child];
    if (cn->type == CAPY_DOM_ELEMENT && strcmp(cn->name, "option") == 0) {
      if (first_opt == CAPY_DOM_NONE) first_opt = child;
      if (capy_dom_find_attr(doc, cn, "selected", NULL, NULL)) {
        sel_opt = child;
        break;
      }
    }
    child = cn->next_sibling;
  }
  pick = (sel_opt != CAPY_DOM_NONE) ? sel_opt : first_opt;
  if (pick == CAPY_DOM_NONE) return;
  if (capy_dom_find_attr(doc, &doc->nodes[pick], "value", &voff, &vlen)) {
    dom_copy_bounded(out, out_cap, doc->strings + voff, vlen);
  } else {
    (void)capy_dom_get_text(doc, pick, out, out_cap);
  }
}

static void dom_collect_form_node(const struct capy_dom_doc *doc,
                                  size_t node_idx, size_t submit_node,
                                  struct capy_dom_form_info *out) {
  const struct capy_dom_node *n = &doc->nodes[node_idx];
  size_t noff = 0, nlen = 0, voff = 0, vlen = 0, toff = 0, tlen = 0, k;
  struct capy_dom_form_field *f;
  char ltype[24];

  if (n->type != CAPY_DOM_ELEMENT ||
      out->field_count >= CAPY_DOM_FORM_MAX_FIELDS ||
      capy_dom_find_attr(doc, n, "disabled", NULL, NULL) ||
      !capy_dom_find_attr(doc, n, "name", &noff, &nlen) || nlen == 0) {
    return;
  }

  if (strcmp(n->name, "input") == 0) {
    if (capy_dom_find_attr(doc, n, "type", &toff, &tlen) && tlen > 0) {
      size_t take = tlen < sizeof(ltype) - 1u ? tlen : sizeof(ltype) - 1u;
      for (k = 0; k < take; k++) {
        ltype[k] = dom_to_lower((unsigned char)doc->strings[toff + k]);
      }
      ltype[take] = '\0';
    } else {
      dom_copy_bounded(ltype, sizeof(ltype), "text", 4u);
    }
    if (strcmp(ltype, "button") == 0 || strcmp(ltype, "reset") == 0 ||
        strcmp(ltype, "file") == 0) {
      return;
    }
    if ((strcmp(ltype, "submit") == 0 || strcmp(ltype, "image") == 0) &&
        node_idx != submit_node) {
      return;
    }
    if ((strcmp(ltype, "checkbox") == 0 || strcmp(ltype, "radio") == 0) &&
        !capy_dom_find_attr(doc, n, "checked", NULL, NULL)) {
      return;
    }
    f = &out->fields[out->field_count++];
    f->dom_node = node_idx;
    dom_copy_bounded(f->name, sizeof(f->name), doc->strings + noff, nlen);
    dom_copy_bounded(f->type, sizeof(f->type), ltype, strlen(ltype));
    f->is_submit = (strcmp(ltype, "submit") == 0 || strcmp(ltype, "image") == 0);
    if (capy_dom_find_attr(doc, n, "value", &voff, &vlen)) {
      dom_copy_bounded(f->value, sizeof(f->value), doc->strings + voff, vlen);
    } else if (strcmp(ltype, "checkbox") == 0 || strcmp(ltype, "radio") == 0) {
      dom_copy_bounded(f->value, sizeof(f->value), "on", 2u);
    } else {
      f->value[0] = '\0';
    }
    return;
  }

  if (strcmp(n->name, "textarea") == 0) {
    f = &out->fields[out->field_count++];
    f->dom_node = node_idx;
    dom_copy_bounded(f->name, sizeof(f->name), doc->strings + noff, nlen);
    dom_copy_bounded(f->type, sizeof(f->type), "textarea", 8u);
    f->is_submit = 0;
    if (capy_dom_find_attr(doc, n, "value", &voff, &vlen)) {
      dom_copy_bounded(f->value, sizeof(f->value), doc->strings + voff, vlen);
    } else {
      (void)capy_dom_get_text(doc, node_idx, f->value, sizeof(f->value));
    }
    return;
  }

  if (strcmp(n->name, "select") == 0) {
    f = &out->fields[out->field_count++];
    f->dom_node = node_idx;
    dom_copy_bounded(f->name, sizeof(f->name), doc->strings + noff, nlen);
    dom_copy_bounded(f->type, sizeof(f->type), "select", 6u);
    f->is_submit = 0;
    dom_select_value(doc, node_idx, f->value, sizeof(f->value));
    return;
  }

  if (strcmp(n->name, "button") == 0 && node_idx == submit_node) {
    if (capy_dom_find_attr(doc, n, "type", &toff, &tlen) && tlen > 0 &&
        !dom_eq_ci(doc->strings + toff, tlen, "submit")) {
      return;
    }
    f = &out->fields[out->field_count++];
    f->dom_node = node_idx;
    dom_copy_bounded(f->name, sizeof(f->name), doc->strings + noff, nlen);
    dom_copy_bounded(f->type, sizeof(f->type), "submit", 6u);
    f->is_submit = 1;
    if (capy_dom_find_attr(doc, n, "value", &voff, &vlen)) {
      dom_copy_bounded(f->value, sizeof(f->value), doc->strings + voff, vlen);
    } else {
      f->value[0] = '\0';
    }
  }
}

static void dom_collect_form_walk(const struct capy_dom_doc *doc,
                                  size_t node_idx, size_t submit_node,
                                  size_t depth,
                                  struct capy_dom_form_info *out) {
  size_t child;
  if (depth > CAPY_DOM_MAX_DEPTH || node_idx >= doc->node_count ||
      out->field_count >= CAPY_DOM_FORM_MAX_FIELDS) {
    return;
  }
  dom_collect_form_node(doc, node_idx, submit_node, out);
  child = doc->nodes[node_idx].first_child;
  while (child != CAPY_DOM_NONE && child < doc->node_count) {
    dom_collect_form_walk(doc, child, submit_node, depth + 1u, out);
    child = doc->nodes[child].next_sibling;
  }
}

int capy_dom_collect_form_fields(const struct capy_dom_doc *doc,
                                 size_t form_or_control_node,
                                 size_t submit_node,
                                 struct capy_dom_form_info *out) {
  size_t form_idx;
  if (!out) return 0;
  memset(out, 0, sizeof(*out));
  out->form_node = CAPY_DOM_NONE;
  if (!doc || form_or_control_node >= doc->node_count) return 0;
  form_idx = capy_dom_find_enclosing_form(doc, form_or_control_node);
  if (form_idx != CAPY_DOM_NONE) {
    const struct capy_dom_node *fn = &doc->nodes[form_idx];
    size_t aoff = 0, alen = 0, moff = 0, mlen = 0;
    out->form_node = form_idx;
    if (capy_dom_find_attr(doc, fn, "action", &aoff, &alen)) {
      dom_copy_bounded(out->action, sizeof(out->action), doc->strings + aoff,
                       alen);
    }
    if (capy_dom_find_attr(doc, fn, "method", &moff, &mlen)) {
      const char *m = doc->strings + moff;
      while (mlen > 0 && dom_is_space((unsigned char)m[0])) { m++; mlen--; }
      while (mlen > 0 && dom_is_space((unsigned char)m[mlen - 1u])) mlen--;
      if (dom_eq_ci(m, mlen, "post")) out->is_post = 1;
    }
    dom_collect_form_walk(doc, form_idx, submit_node, 0u, out);
    return 1;
  }
  dom_collect_form_node(doc, form_or_control_node, submit_node, out);
  return out->field_count > 0;
}

const char *capy_dom_warning_name(enum capy_dom_warning w) {
  switch (w) {
    case CAPY_DOM_WARN_INPUT_TRUNCATED:
      return "INPUT_TRUNCATED";
    case CAPY_DOM_WARN_NODE_BUDGET:
      return "NODE_BUDGET";
    case CAPY_DOM_WARN_ATTR_BUDGET:
      return "ATTR_BUDGET";
    case CAPY_DOM_WARN_STRING_BUDGET:
      return "STRING_BUDGET";
    case CAPY_DOM_WARN_DEPTH_LIMIT:
      return "DEPTH_LIMIT";
    case CAPY_DOM_WARN_STRAY_END_TAG:
      return "STRAY_END_TAG";
    case CAPY_DOM_WARN_UNCLOSED_TAG:
      return "UNCLOSED_TAG";
    case CAPY_DOM_WARN_UNCLOSED_COMMENT:
      return "UNCLOSED_COMMENT";
    case CAPY_DOM_WARN_SCRIPT_BLOCKED:
      return "SCRIPT_BLOCKED";
  }
  return "UNKNOWN";
}
