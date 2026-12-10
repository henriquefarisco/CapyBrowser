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
