#include "dom.h"

#include <string.h>

#include "dom_internal.h"
#include "html_tokenizer.h"

/* Input budget for full modern HTML documents (8 MiB, Etapa 16B / P07). */
#define CAPY_HTML_PARSE_MAX_INPUT (8u * 1024u * 1024u)

static int hp_is_ws_only(const char *s, size_t len) {
  size_t i;
  for (i = 0u; i < len; ++i) {
    unsigned char c = (unsigned char)s[i];
    if (c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != '\f') return 0;
  }
  return 1;
}

static int hp_is_table_struct(const char *name) {
  return strcmp(name, "table") == 0 || strcmp(name, "tbody") == 0 ||
         strcmp(name, "thead") == 0 || strcmp(name, "tfoot") == 0 ||
         strcmp(name, "tr") == 0;
}

static int hp_closes_p(const char *name) {
  static const char *const k_blocks[] = {
      "address", "article", "aside", "blockquote", "details", "div", "dl",
      "fieldset", "figcaption", "figure", "footer", "form", "h1", "h2", "h3",
      "h4", "h5", "h6", "header", "hr", "main", "nav", "ol", "p", "pre",
      "section", "table", "ul"};
  size_t i;
  for (i = 0u; i < sizeof(k_blocks) / sizeof(k_blocks[0]); ++i) {
    if (strcmp(name, k_blocks[i]) == 0) return 1;
  }
  return 0;
}

static int hp_stack_in_svg(const struct capy_dom_doc *doc,
                           const size_t *stack, size_t depth) {
  size_t k = depth;
  while (k > 1u) {
    k--;
    if (strcmp(doc->nodes[stack[k]].name, "svg") == 0) return 1;
  }
  return 0;
}

static void hp_insert_before_node(struct capy_dom_doc *doc, size_t target,
                                  size_t new_idx) {
  size_t par = doc->nodes[target].parent;
  size_t cur;
  if (par == CAPY_DOM_NONE || par >= doc->node_count) {
    capy_dom_append_child(doc, target, new_idx);
    return;
  }
  doc->nodes[new_idx].parent = par;
  cur = doc->nodes[par].first_child;
  if (cur == target) {
    doc->nodes[new_idx].next_sibling = target;
    doc->nodes[par].first_child = new_idx;
    return;
  }
  while (cur != CAPY_DOM_NONE && cur < doc->node_count) {
    if (doc->nodes[cur].next_sibling == target) {
      doc->nodes[new_idx].next_sibling = target;
      doc->nodes[cur].next_sibling = new_idx;
      return;
    }
    cur = doc->nodes[cur].next_sibling;
  }
  capy_dom_append_child(doc, par, new_idx);
}

static size_t hp_find_enclosing_table(const struct capy_dom_doc *doc,
                                      const size_t *stack, size_t depth) {
  size_t k = depth;
  while (k > 1u) {
    k--;
    if (strcmp(doc->nodes[stack[k]].name, "table") == 0) return stack[k];
  }
  return CAPY_DOM_NONE;
}

static int is_void_element(const char *name) {
  static const char *const voids[] = {
      "area", "base",  "br",    "col",  "embed", "hr",  "img",
      "input", "link", "meta",  "param", "source", "track", "wbr"};
  size_t i;
  for (i = 0; i < sizeof(voids) / sizeof(voids[0]); i++) {
    if (strcmp(name, voids[i]) == 0) {
      return 1;
    }
  }
  return 0;
}

/* Copy a start tag's attributes into the doc attribute pool. */
static void build_attrs(struct capy_dom_doc *doc,
                        const struct capy_html_token *tok, size_t node_idx) {
  size_t start = doc->attr_count;
  size_t count = 0;
  size_t i;
  for (i = 0; i < tok->attr_count; i++) {
    const struct capy_html_attr *src = &tok->attrs[i];
    struct capy_dom_attr *dst;
    size_t noff = 0;
    size_t nlen = 0;
    size_t voff = 0;
    size_t vlen = 0;
    if (doc->attr_count >= CAPY_DOM_MAX_ATTRS) {
      capy_dom_warn(doc, CAPY_DOM_WARN_ATTR_BUDGET);
      doc->truncated = 1;
      break;
    }
    capy_dom_intern(doc, src->name, src->name_len, 1, 0, &noff, &nlen);
    if (src->has_value) {
      capy_dom_intern(doc, src->value, src->value_len, 0, 1, &voff, &vlen);
    }
    dst = &doc->attrs[doc->attr_count];
    dst->name_off = noff;
    dst->name_len = nlen;
    dst->value_off = voff;
    dst->value_len = vlen;
    dst->has_value = src->has_value;
    doc->attr_count++;
    count++;
  }
  doc->nodes[node_idx].attr_start = start;
  doc->nodes[node_idx].attr_count = count;
}

int capy_html_parse(const char *html, size_t html_len,
                    struct capy_dom_doc *doc) {
  return capy_html_parse_mode(html, html_len, doc, 0);
}

int capy_html_parse_fragment(const char *html, size_t html_len,
                             struct capy_dom_doc *doc, int scripting_enabled) {
  return capy_html_parse_mode(html, html_len, doc, scripting_enabled);
}

int capy_dom_in_svg(const struct capy_dom_doc *doc, size_t idx) {
  size_t depth = 0;
  if (!doc) return 0;
  while (idx < doc->node_count && depth++ < doc->node_count) {
    if (strcmp(doc->nodes[idx].name, "svg") == 0) return 1;
    idx = doc->nodes[idx].parent;
  }
  return 0;
}

int capy_dom_in_template(const struct capy_dom_doc *doc, size_t idx) {
  size_t depth = 0;
  if (!doc) return 0;
  while (idx < doc->node_count && depth++ < doc->node_count) {
    if (strcmp(doc->nodes[idx].name, "template") == 0) return 1;
    idx = doc->nodes[idx].parent;
  }
  return 0;
}

/* While parsing, script text nodes hold input offsets. Materialize them last,
 * after attributes, visible text and CSS. Never retain an input pointer or a
 * partial script, and never make the caller allocate another large buffer. */
static void finish_scripts(struct capy_dom_doc *doc, const char *html) {
  size_t i;
  for (i = 1; i < doc->node_count; ++i) {
    struct capy_dom_node *n = &doc->nodes[i];
    if (n->type != CAPY_DOM_TEXT || n->parent >= doc->node_count ||
        strcmp(doc->nodes[n->parent].name, "script") != 0)
      continue;
    if (n->text_len > CAPY_DOM_STRING_ARENA - doc->string_len) {
      n->text_len = n->text_off = 0;
      capy_dom_warn(doc, CAPY_DOM_WARN_STRING_BUDGET);
      doc->truncated = 1;
      continue;
    }
    memcpy(doc->strings + doc->string_len, html + n->text_off, n->text_len);
    n->text_off = doc->string_len;
    doc->string_len += n->text_len;
  }
}

static int hp_is_formatting(const char *name) {
  static const char *const k_fmt[] = {
      "a", "b", "big", "code", "em", "font", "i",
      "nobr", "s", "small", "strike", "strong", "tt", "u"};
  size_t i;
  for (i = 0u; i < sizeof(k_fmt) / sizeof(k_fmt[0]); ++i) {
    if (strcmp(name, k_fmt[i]) == 0) return 1;
  }
  return 0;
}

static int hp_is_scope_barrier(const char *name) {
  return strcmp(name, "table") == 0 || strcmp(name, "tbody") == 0 ||
         strcmp(name, "thead") == 0 || strcmp(name, "tfoot") == 0 ||
         strcmp(name, "tr") == 0 || strcmp(name, "td") == 0 ||
         strcmp(name, "th") == 0 || strcmp(name, "template") == 0 ||
         strcmp(name, "svg") == 0 || strcmp(name, "html") == 0;
}

static int hp_is_special_block(const char *name) {
  return hp_closes_p(name) || hp_is_scope_barrier(name) ||
         strcmp(name, "li") == 0 || strcmp(name, "dt") == 0 ||
         strcmp(name, "dd") == 0 || strcmp(name, "button") == 0;
}

static int hp_attrs_equal(const struct capy_dom_doc *doc, size_t a, size_t b) {
  const struct capy_dom_node *na = &doc->nodes[a], *nb = &doc->nodes[b];
  size_t i;
  if (strcmp(na->name, nb->name) != 0 || na->attr_count != nb->attr_count)
    return 0;
  for (i = 0u; i < na->attr_count; ++i) {
    const struct capy_dom_attr *aa = &doc->attrs[na->attr_start + i];
    const struct capy_dom_attr *ab = &doc->attrs[nb->attr_start + i];
    if (aa->name_len != ab->name_len || aa->has_value != ab->has_value ||
        aa->value_len != ab->value_len)
      return 0;
    if (aa->name_len > 0u &&
        memcmp(doc->strings + aa->name_off, doc->strings + ab->name_off,
               aa->name_len) != 0)
      return 0;
    if (aa->has_value && aa->value_len > 0u &&
        memcmp(doc->strings + aa->value_off, doc->strings + ab->value_off,
               aa->value_len) != 0)
      return 0;
  }
  return 1;
}

static size_t hp_clone_elem_shallow(struct capy_dom_doc *doc, size_t src_idx) {
  size_t di = capy_dom_new_node(doc, CAPY_DOM_ELEMENT);
  size_t i, start, count = 0u;
  if (di == CAPY_DOM_NONE) return CAPY_DOM_NONE;
  strcpy(doc->nodes[di].name, doc->nodes[src_idx].name);
  start = doc->attr_count;
  for (i = 0u; i < doc->nodes[src_idx].attr_count; ++i) {
    if (doc->attr_count >= CAPY_DOM_MAX_ATTRS) {
      capy_dom_warn(doc, CAPY_DOM_WARN_ATTR_BUDGET);
      doc->truncated = 1;
      break;
    }
    doc->attrs[doc->attr_count++] =
        doc->attrs[doc->nodes[src_idx].attr_start + i];
    count++;
  }
  doc->nodes[di].attr_start = start;
  doc->nodes[di].attr_count = count;
  return di;
}

static void hp_detach_child(struct capy_dom_doc *doc, size_t parent,
                            size_t child) {
  size_t c, prev = CAPY_DOM_NONE;
  if (parent == CAPY_DOM_NONE || parent >= doc->node_count) return;
  c = doc->nodes[parent].first_child;
  while (c != CAPY_DOM_NONE && c < doc->node_count) {
    if (c == child) {
      size_t nx = doc->nodes[c].next_sibling;
      if (prev == CAPY_DOM_NONE) doc->nodes[parent].first_child = nx;
      else doc->nodes[prev].next_sibling = nx;
      if (doc->nodes[parent].last_child == c) doc->nodes[parent].last_child = prev;
      doc->nodes[c].parent = CAPY_DOM_NONE;
      doc->nodes[c].next_sibling = CAPY_DOM_NONE;
      return;
    }
    prev = c;
    c = doc->nodes[c].next_sibling;
  }
}

/* Active formatting elements list with Noah's Ark cap (max 3 duplicates). */
#define HP_AFE_MAX 32u
#define HP_AFE_MARKER CAPY_DOM_NONE

static void hp_afe_push(const struct capy_dom_doc *doc, size_t *afe,
                        size_t *afe_len, size_t node_idx) {
  size_t i = *afe_len, same = 0u, oldest = 0u;
  while (i > 0u) {
    i--;
    if (afe[i] == HP_AFE_MARKER) break;
    if (hp_attrs_equal(doc, afe[i], node_idx)) {
      same++;
      oldest = i;
    }
  }
  if (same >= 3u) {
    memmove(&afe[oldest], &afe[oldest + 1u],
            (*afe_len - oldest - 1u) * sizeof(size_t));
    (*afe_len)--;
  }
  if (*afe_len >= HP_AFE_MAX) {
    memmove(&afe[0], &afe[1], (HP_AFE_MAX - 1u) * sizeof(size_t));
    (*afe_len)--;
  }
  afe[(*afe_len)++] = node_idx;
}

static void hp_afe_clear_to_marker(size_t *afe, size_t *afe_len) {
  while (*afe_len > 0u) {
    size_t v = afe[--(*afe_len)];
    if (v == HP_AFE_MARKER) break;
  }
}

/* WHATWG HTML5 adoption agency algorithm (bounded: outer<=8, inner<=3).
 * Returns 1 if recovery handled `tag`, 0 to fall back to normal end-tag scan. */
static int hp_adoption_agency(struct capy_dom_doc *doc, size_t *stack,
                              size_t *depth, size_t *afe, size_t *afe_len,
                              const char *tag) {
  int outer;
  if (!hp_is_formatting(tag)) return 0;
  /* Fast path: matching top of open stack needs no adoption. */
  if (*depth > 1u && strcmp(doc->nodes[stack[*depth - 1u]].name, tag) == 0) {
    size_t closed = stack[--(*depth)];
    size_t i = *afe_len;
    while (i > 0u) {
      i--;
      if (afe[i] == HP_AFE_MARKER) break;
      if (afe[i] == closed) {
        memmove(&afe[i], &afe[i + 1u], (*afe_len - i - 1u) * sizeof(size_t));
        (*afe_len)--;
        break;
      }
    }
    return 1;
  }
  for (outer = 0; outer < 8; ++outer) {
    size_t fmt_afe = *afe_len, fmt_node = CAPY_DOM_NONE;
    size_t fmt_stk = 0u, fb_stk = 0u, k;
    int found_afe = 0, found_stk = 0, found_fb = 0;
    while (fmt_afe > 0u) {
      fmt_afe--;
      if (afe[fmt_afe] == HP_AFE_MARKER) break;
      if (strcmp(doc->nodes[afe[fmt_afe]].name, tag) == 0) {
        fmt_node = afe[fmt_afe];
        found_afe = 1;
        break;
      }
    }
    if (!found_afe) return 0;
    for (k = *depth; k > 1u; ) {
      k--;
      if (stack[k] == fmt_node) { fmt_stk = k; found_stk = 1; break; }
      if (hp_is_scope_barrier(doc->nodes[stack[k]].name)) return 0;
    }
    if (!found_stk) {
      memmove(&afe[fmt_afe], &afe[fmt_afe + 1u],
              (*afe_len - fmt_afe - 1u) * sizeof(size_t));
      (*afe_len)--;
      capy_dom_warn(doc, CAPY_DOM_WARN_STRAY_END_TAG);
      return 1;
    }
    /* Search above fmt_stk for a furthest special block (e.g. <div><b>1<p>2</b>3</p></div>). */
    for (k = fmt_stk + 1u; k < *depth; ++k) {
      if (hp_is_special_block(doc->nodes[stack[k]].name)) {
        fb_stk = k;
        found_fb = 1;
        break;
      }
    }
    if (!found_fb) {
      /* Pure inline misnesting: e.g. <b>bold<i>both</b>italic</i> ->
       * close up through fmt_stk, then reopen active formatting chain in order. */
      size_t reopen_src[8], reopen_cnt = 0u;
      size_t reopen_afe[8];
      size_t parent = stack[fmt_stk - 1u];
      for (k = fmt_stk + 1u; k < *depth && reopen_cnt < 8u; ++k) {
        if (hp_is_formatting(doc->nodes[stack[k]].name)) {
          reopen_src[reopen_cnt] = stack[k];
          reopen_afe[reopen_cnt] = *afe_len;
          for (size_t ai = *afe_len; ai > 0u; ) {
            ai--;
            if (afe[ai] == HP_AFE_MARKER) break;
            if (afe[ai] == stack[k]) { reopen_afe[reopen_cnt] = ai; break; }
          }
          reopen_cnt++;
        }
      }
      *depth = fmt_stk;
      memmove(&afe[fmt_afe], &afe[fmt_afe + 1u],
              (*afe_len - fmt_afe - 1u) * sizeof(size_t));
      (*afe_len)--;
      for (k = 0u; k < reopen_cnt; ++k) {
        size_t clone = hp_clone_elem_shallow(doc, reopen_src[k]);
        size_t slot = reopen_afe[k];
        if (clone == CAPY_DOM_NONE || *depth >= CAPY_DOM_MAX_DEPTH) break;
        if (slot > fmt_afe && slot != *afe_len + 1u) slot--;
        else if (slot == *afe_len + 1u) slot = *afe_len;
        capy_dom_append_child(doc, parent, clone);
        stack[(*depth)++] = clone;
        if (slot < *afe_len) afe[slot] = clone;
        else hp_afe_push(doc, afe, afe_len, clone);
        parent = clone;
      }
      return 1;
    }
    {
      /* Furthest block case: move children inside fb into a clone of fmt_node
       * and close fmt_node from stack & afe. */
      size_t fb_node = stack[fb_stk];
      size_t last_node = fb_node;
      size_t node_stk = fb_stk;
      int inner;
      for (inner = 0; inner < 3 && node_stk > fmt_stk + 1u; ++inner) {
        size_t cur, clone, ai = *afe_len;
        int in_afe = 0;
        node_stk--;
        cur = stack[node_stk];
        while (ai > 0u) {
          ai--;
          if (afe[ai] == HP_AFE_MARKER) break;
          if (afe[ai] == cur) { in_afe = 1; break; }
        }
        if (!in_afe) {
          memmove(&stack[node_stk], &stack[node_stk + 1u],
                  (*depth - node_stk - 1u) * sizeof(size_t));
          (*depth)--;
          continue;
        }
        clone = hp_clone_elem_shallow(doc, cur);
        if (clone == CAPY_DOM_NONE) break;
        afe[ai] = clone;
        stack[node_stk] = clone;
        hp_detach_child(doc, doc->nodes[last_node].parent, last_node);
        capy_dom_append_child(doc, clone, last_node);
        last_node = clone;
      }
      {
        size_t common = stack[fmt_stk - 1u];
        size_t clone = hp_clone_elem_shallow(doc, fmt_node);
        if (clone != CAPY_DOM_NONE) {
          size_t ch = doc->nodes[fb_node].first_child;
          while (ch != CAPY_DOM_NONE && ch < doc->node_count) {
            size_t nx = doc->nodes[ch].next_sibling;
            hp_detach_child(doc, fb_node, ch);
            capy_dom_append_child(doc, clone, ch);
            ch = nx;
          }
          capy_dom_append_child(doc, fb_node, clone);
          hp_detach_child(doc, doc->nodes[last_node].parent, last_node);
          capy_dom_append_child(doc, common, last_node);
          memmove(&afe[fmt_afe], &afe[fmt_afe + 1u],
                  (*afe_len - fmt_afe - 1u) * sizeof(size_t));
          (*afe_len)--;
          memmove(&stack[fmt_stk], &stack[fmt_stk + 1u],
                  (*depth - fmt_stk - 1u) * sizeof(size_t));
          (*depth)--;
          return 1;
        }
      }
    }
  }
  return 0;
}

int capy_html_parse_mode(const char *html, size_t html_len,
                         struct capy_dom_doc *doc, int scripting_enabled) {
  return capy_html_parse_ex(html, html_len, doc, scripting_enabled,
                            scripting_enabled ? CAPY_HTML_FLAG_ADOPTION_AGENCY : 0u);
}

void capy_hp_state_init(struct capy_hp_state *hp, struct capy_dom_doc *doc,
                        int scripting_enabled, unsigned int flags,
                        int stream_mode) {
  size_t root;
  memset(hp, 0, sizeof(*hp));
  memset(doc, 0, sizeof(*doc));
  root = capy_dom_new_node(doc, CAPY_DOM_DOCUMENT);
  doc->root = root; /* index 0; the pool is non-empty so this never fails */
  hp->doc = doc;
  hp->stack[0] = root;
  hp->depth = 1u;
  hp->scripting_enabled = scripting_enabled;
  hp->use_aa = (flags & CAPY_HTML_FLAG_ADOPTION_AGENCY) != 0u;
  hp->stream_mode = stream_mode;
}

static void hp_append_text_node(struct capy_dom_doc *doc, size_t parent,
                                size_t off, size_t len, int coalesce) {
  if (coalesce && doc->nodes[parent].last_child != CAPY_DOM_NONE &&
      doc->nodes[parent].last_child < doc->node_count) {
    size_t prev = doc->nodes[parent].last_child;
    if (doc->nodes[prev].type == CAPY_DOM_TEXT &&
        doc->nodes[prev].text_off + doc->nodes[prev].text_len == off) {
      doc->nodes[prev].text_len += len;
      return;
    }
  }
  {
    size_t idx = capy_dom_new_node(doc, CAPY_DOM_TEXT);
    if (idx != CAPY_DOM_NONE) {
      doc->nodes[idx].text_off = off;
      doc->nodes[idx].text_len = len;
      capy_dom_append_child(doc, parent, idx);
    }
  }
}

void capy_hp_state_handle_token(struct capy_hp_state *hp,
                                const struct capy_html_token *tok,
                                const char *html_base, int text_decoded) {
  struct capy_dom_doc *doc = hp->doc;
  size_t parent = hp->stack[hp->depth - 1u];

  switch (tok->type) {
    case CAPY_HTML_TOKEN_TEXT: {
      size_t off = 0u;
      size_t len = 0u;
      const char *tag = doc->nodes[parent].name;
      if (strcmp(tag, "script") == 0) {
        if (!hp->stream_mode) {
          /* An unfinished script at EOF must not execute, including at the
           * input budget boundary. */
          if (hp->in_script_eof) {
            capy_dom_warn(doc, CAPY_DOM_WARN_UNCLOSED_TAG);
            break;
          }
          off = (size_t)(tok->text - html_base);
          len = tok->text_len;
        } else {
          if (tok->text_len > CAPY_DOM_STRING_ARENA - doc->string_len) {
            capy_dom_warn(doc, CAPY_DOM_WARN_STRING_BUDGET);
            doc->truncated = 1;
            break;
          }
          off = doc->string_len;
          len = tok->text_len;
          if (len > 0u) {
            memcpy(doc->strings + off, tok->text, len);
            doc->string_len += len;
          }
        }
      } else {
        int raw = strcmp(tag, "style") == 0 ||
                  (hp->scripting_enabled && strcmp(tag, "noscript") == 0);
        int decode = (!raw && !text_decoded);
        capy_dom_intern(doc, tok->text, tok->text_len, 0, decode, &off, &len);
      }
      if (len > 0u) {
        if (!hp_stack_in_svg(doc, hp->stack, hp->depth) &&
            hp_is_table_struct(tag)) {
          if (!hp_is_ws_only(doc->strings + off, len)) {
            size_t tbl = hp_find_enclosing_table(doc, hp->stack, hp->depth);
            size_t idx = capy_dom_new_node(doc, CAPY_DOM_TEXT);
            if (idx != CAPY_DOM_NONE) {
              doc->nodes[idx].text_off = off;
              doc->nodes[idx].text_len = len;
              if (tbl != CAPY_DOM_NONE) hp_insert_before_node(doc, tbl, idx);
              else capy_dom_append_child(doc, parent, idx);
            }
          }
        } else {
          hp_append_text_node(doc, parent, off, len, hp->stream_mode);
        }
      }
      break;
    }
    case CAPY_HTML_TOKEN_START: {
      int in_svg = hp_stack_in_svg(doc, hp->stack, hp->depth);
      int self_closing = tok->self_closing;
      if (!in_svg) {
        const char *tn = tok->name;
        if (hp_closes_p(tn) && hp->depth > 1u &&
            strcmp(doc->nodes[hp->stack[hp->depth - 1u]].name, "p") == 0) {
          hp->depth--;
        }
        if (strcmp(tn, "li") == 0 && hp->depth > 1u &&
            strcmp(doc->nodes[hp->stack[hp->depth - 1u]].name, "li") == 0) {
          hp->depth--;
        } else if ((strcmp(tn, "dt") == 0 || strcmp(tn, "dd") == 0) &&
                   hp->depth > 1u &&
                   (strcmp(doc->nodes[hp->stack[hp->depth - 1u]].name, "dt") == 0 ||
                    strcmp(doc->nodes[hp->stack[hp->depth - 1u]].name, "dd") == 0)) {
          hp->depth--;
        } else if (strcmp(tn, "option") == 0 && hp->depth > 1u &&
                   strcmp(doc->nodes[hp->stack[hp->depth - 1u]].name, "option") == 0) {
          hp->depth--;
        } else if ((strcmp(tn, "td") == 0 || strcmp(tn, "th") == 0) &&
                   hp->depth > 1u &&
                   (strcmp(doc->nodes[hp->stack[hp->depth - 1u]].name, "td") == 0 ||
                    strcmp(doc->nodes[hp->stack[hp->depth - 1u]].name, "th") == 0)) {
          hp->depth--;
        } else if (strcmp(tn, "tr") == 0) {
          if (hp->depth > 1u &&
              (strcmp(doc->nodes[hp->stack[hp->depth - 1u]].name, "td") == 0 ||
               strcmp(doc->nodes[hp->stack[hp->depth - 1u]].name, "th") == 0)) {
            hp->depth--;
          }
          if (hp->depth > 1u &&
              strcmp(doc->nodes[hp->stack[hp->depth - 1u]].name, "tr") == 0) {
            hp->depth--;
          }
          /* HTML5 implicit <tbody> when <tr> appears directly inside <table>. */
          if (hp->depth > 1u &&
              strcmp(doc->nodes[hp->stack[hp->depth - 1u]].name, "table") == 0 &&
              hp->depth < CAPY_DOM_MAX_DEPTH) {
            size_t tb = capy_dom_new_node(doc, CAPY_DOM_ELEMENT);
            if (tb != CAPY_DOM_NONE) {
              strcpy(doc->nodes[tb].name, "tbody");
              capy_dom_append_child(doc, hp->stack[hp->depth - 1u], tb);
              hp->stack[hp->depth++] = tb;
            }
          }
        }
        parent = hp->stack[hp->depth - 1u];
      }
      {
        size_t idx = capy_dom_new_node(doc, CAPY_DOM_ELEMENT);
        if (hp->scripting_enabled && strcmp(tok->name, "noscript") == 0) {
          strcpy(hp->raw_end_req, tok->name);
          hp->enter_raw_req = 1;
          self_closing = 0;
        }
        if (strcmp(tok->name, "script") == 0) {
          capy_dom_warn(doc, CAPY_DOM_WARN_SCRIPT_BLOCKED);
        }
        if (idx != CAPY_DOM_NONE) {
          strcpy(doc->nodes[idx].name, tok->name);
          build_attrs(doc, tok, idx);
          capy_dom_append_child(doc, parent, idx);
          if (!self_closing && !is_void_element(doc->nodes[idx].name)) {
            if (hp->depth < CAPY_DOM_MAX_DEPTH) {
              hp->stack[hp->depth++] = idx;
              if (hp->use_aa && !hp_stack_in_svg(doc, hp->stack, hp->depth)) {
                if (hp_is_formatting(doc->nodes[idx].name)) {
                  hp_afe_push(doc, hp->afe, &hp->afe_len, idx);
                } else if (strcmp(doc->nodes[idx].name, "table") == 0 ||
                           strcmp(doc->nodes[idx].name, "td") == 0 ||
                           strcmp(doc->nodes[idx].name, "th") == 0 ||
                           strcmp(doc->nodes[idx].name, "template") == 0) {
                  if (hp->afe_len < CAPY_HP_AFE_MAX)
                    hp->afe[hp->afe_len++] = HP_AFE_MARKER;
                }
              }
            } else {
              capy_dom_warn(doc, CAPY_DOM_WARN_DEPTH_LIMIT);
              doc->truncated = 1;
            }
          }
        }
      }
      if (tok->unclosed_tag) {
        capy_dom_warn(doc, CAPY_DOM_WARN_UNCLOSED_TAG);
      }
      break;
    }
    case CAPY_HTML_TOKEN_END: {
      size_t k = hp->depth;
      int found = 0;
      if (hp->use_aa && !hp_stack_in_svg(doc, hp->stack, hp->depth) &&
          hp_adoption_agency(doc, hp->stack, &hp->depth, hp->afe,
                             &hp->afe_len, tok->name)) {
        if (tok->unclosed_tag) {
          capy_dom_warn(doc, CAPY_DOM_WARN_UNCLOSED_TAG);
        }
        break;
      }
      while (k > 1u) {
        k--;
        if (doc->nodes[hp->stack[k]].type == CAPY_DOM_ELEMENT &&
            strcmp(doc->nodes[hp->stack[k]].name, tok->name) == 0) {
          found = 1;
          break;
        }
      }
      if (found) {
        hp->depth = k; /* close matched element and anything still open in it */
        if (hp->use_aa &&
            (strcmp(tok->name, "table") == 0 || strcmp(tok->name, "td") == 0 ||
             strcmp(tok->name, "th") == 0 || strcmp(tok->name, "template") == 0)) {
          hp_afe_clear_to_marker(hp->afe, &hp->afe_len);
        }
      } else {
        capy_dom_warn(doc, CAPY_DOM_WARN_STRAY_END_TAG);
      }
      if (tok->unclosed_tag) {
        capy_dom_warn(doc, CAPY_DOM_WARN_UNCLOSED_TAG);
      }
      break;
    }
    case CAPY_HTML_TOKEN_COMMENT:
      if (tok->unclosed_comment) {
        capy_dom_warn(doc, CAPY_DOM_WARN_UNCLOSED_COMMENT);
      }
      break;
    case CAPY_HTML_TOKEN_DECL:
    case CAPY_HTML_TOKEN_EOF:
      break;
  }
}

void capy_hp_state_finish_stream(struct capy_hp_state *hp) {
  struct capy_dom_doc *doc;
  size_t top;
  if (!hp || !hp->doc) return;
  doc = hp->doc;
  if (hp->depth > 1u) {
    top = hp->stack[hp->depth - 1u];
    if (strcmp(doc->nodes[top].name, "script") == 0) {
      doc->nodes[top].first_child = CAPY_DOM_NONE;
      doc->nodes[top].last_child = CAPY_DOM_NONE;
      capy_dom_warn(doc, CAPY_DOM_WARN_UNCLOSED_TAG);
    }
  }
}

int capy_html_parse_ex(const char *html, size_t html_len,
                       struct capy_dom_doc *doc, int scripting_enabled,
                       unsigned int flags) {
  struct capy_html_tokenizer tk;
  struct capy_html_token tok;
  struct capy_hp_state hp;
  size_t in_len = html_len;

  if (!html || !doc) {
    return CAPY_DOM_ERR_NULL;
  }
  capy_hp_state_init(&hp, doc, scripting_enabled, flags, 0);

  if (in_len > CAPY_HTML_PARSE_MAX_INPUT) {
    in_len = CAPY_HTML_PARSE_MAX_INPUT;
    capy_dom_warn(doc, CAPY_DOM_WARN_INPUT_TRUNCATED);
    doc->truncated = 1;
  }

  capy_html_tokenizer_init(&tk, html, in_len);
  while (capy_html_tokenizer_next(&tk, &tok)) {
    hp.in_script_eof = (tk.pos == in_len);
    capy_hp_state_handle_token(&hp, &tok, html, 0);
    if (hp.enter_raw_req) {
      strcpy(tk.raw_end, hp.raw_end_req);
      tk.in_raw = 1;
      hp.enter_raw_req = 0;
    }
  }

  finish_scripts(doc, html);
  return CAPY_DOM_OK;
}

static char meta_lower(unsigned char c) {
  return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : (char)c;
}

static int meta_is_space(unsigned char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static int meta_eq_ci(const char *s, size_t len, const char *lit) {
  size_t i, n = strlen(lit);
  if (len != n) return 0;
  for (i = 0; i < n; i++) {
    if (meta_lower((unsigned char)s[i]) != meta_lower((unsigned char)lit[i])) {
      return 0;
    }
  }
  return 1;
}

static int meta_starts_with_ci(const char *s, size_t len, const char *pfx) {
  size_t i, n = strlen(pfx);
  if (len < n) return 0;
  for (i = 0; i < n; i++) {
    if (meta_lower((unsigned char)s[i]) != meta_lower((unsigned char)pfx[i])) {
      return 0;
    }
  }
  return 1;
}

static int meta_url_safe(const char *u, size_t len) {
  size_t i;
  if (len == 0) return 0;
  for (i = 0; i < len; i++) {
    unsigned char c = (unsigned char)u[i];
    if (c < 0x20u || c == 0x7Fu) return 0;
  }
  if (meta_starts_with_ci(u, len, "javascript:") ||
      meta_starts_with_ci(u, len, "vbscript:") ||
      meta_starts_with_ci(u, len, "data:") ||
      meta_starts_with_ci(u, len, "file:") ||
      meta_starts_with_ci(u, len, "blob:")) {
    return 0;
  }
  return 1;
}

int capy_dom_find_meta_refresh(const struct capy_dom_doc *dom,
                               unsigned int *delay_sec_out, char *url_out,
                               size_t url_cap) {
  size_t i;
  if (delay_sec_out) *delay_sec_out = 0u;
  if (url_out && url_cap > 0) url_out[0] = '\0';
  if (!dom || (url_out && url_cap == 0) || (!url_out && url_cap > 0)) {
    return 0;
  }
  for (i = 0; i < dom->node_count; i++) {
    const struct capy_dom_node *n = &dom->nodes[i];
    size_t eoff = 0, elen = 0, coff = 0, clen = 0, p = 0, ustart, uend;
    const char *e;
    const char *c;
    unsigned int delay = 0u;
    if (n->type != CAPY_DOM_ELEMENT || strcmp(n->name, "meta") != 0) continue;
    if (capy_dom_in_template(dom, i)) continue;
    if (!capy_dom_find_attr(dom, n, "http-equiv", &eoff, &elen) ||
        !capy_dom_find_attr(dom, n, "content", &coff, &clen)) {
      continue;
    }
    e = dom->strings + eoff;
    while (elen > 0 && meta_is_space((unsigned char)e[0])) { e++; elen--; }
    while (elen > 0 && meta_is_space((unsigned char)e[elen - 1u])) elen--;
    if (!meta_eq_ci(e, elen, "refresh")) continue;
    c = dom->strings + coff;
    while (p < clen && meta_is_space((unsigned char)c[p])) p++;
    while (p < clen && c[p] >= '0' && c[p] <= '9') {
      unsigned int d = (unsigned int)(c[p] - '0');
      if (delay < 86400u) {
        delay = delay * 10u + d;
        if (delay > 86400u) delay = 86400u;
      }
      p++;
    }
    if (p < clen && c[p] == '.') {
      p++;
      while (p < clen && c[p] >= '0' && c[p] <= '9') p++;
    }
    while (p < clen && meta_is_space((unsigned char)c[p])) p++;
    if (p >= clen || (c[p] != ';' && c[p] != ',')) continue;
    p++;
    while (p < clen && meta_is_space((unsigned char)c[p])) p++;
    if (p + 3u <= clen && meta_starts_with_ci(c + p, clen - p, "url")) {
      size_t q = p + 3u;
      while (q < clen && meta_is_space((unsigned char)c[q])) q++;
      if (q < clen && c[q] == '=') {
        p = q + 1u;
        while (p < clen && meta_is_space((unsigned char)c[p])) p++;
      }
    }
    ustart = p;
    uend = clen;
    while (uend > ustart && meta_is_space((unsigned char)c[uend - 1u])) uend--;
    if (uend > ustart && (c[ustart] == '"' || c[ustart] == '\'')) {
      char quote = c[ustart++];
      if (uend > ustart && c[uend - 1u] == quote) {
        uend--;
      } else {
        size_t q = ustart;
        while (q < uend && c[q] != quote) q++;
        uend = q;
      }
      while (ustart < uend && meta_is_space((unsigned char)c[ustart])) ustart++;
      while (uend > ustart && meta_is_space((unsigned char)c[uend - 1u])) uend--;
    }
    if (!meta_url_safe(c + ustart, uend - ustart)) continue;
    if (url_out) {
      size_t ulen = uend - ustart;
      if (ulen >= url_cap) {
        url_out[0] = '\0';
        return 0;
      }
      memcpy(url_out, c + ustart, ulen);
      url_out[ulen] = '\0';
    }
    if (delay_sec_out) *delay_sec_out = delay;
    return 1;
  }
  return 0;
}
