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

int capy_html_parse_mode(const char *html, size_t html_len,
                         struct capy_dom_doc *doc, int scripting_enabled) {
  struct capy_html_tokenizer tk;
  struct capy_html_token tok;
  size_t stack[CAPY_DOM_MAX_DEPTH];
  size_t depth;
  size_t in_len = html_len;
  size_t root;

  if (!html || !doc) {
    return CAPY_DOM_ERR_NULL;
  }
  memset(doc, 0, sizeof(*doc));

  root = capy_dom_new_node(doc, CAPY_DOM_DOCUMENT);
  doc->root = root; /* index 0; the pool is non-empty so this never fails */
  stack[0] = root;
  depth = 1;

  if (in_len > CAPY_HTML_PARSE_MAX_INPUT) {
    in_len = CAPY_HTML_PARSE_MAX_INPUT;
    capy_dom_warn(doc, CAPY_DOM_WARN_INPUT_TRUNCATED);
    doc->truncated = 1;
  }

  capy_html_tokenizer_init(&tk, html, in_len);
  while (capy_html_tokenizer_next(&tk, &tok)) {
    size_t parent = stack[depth - 1];

    switch (tok.type) {
      case CAPY_HTML_TOKEN_TEXT: {
        size_t off = 0;
        size_t len = 0;
        const char *tag = doc->nodes[parent].name;
        if (strcmp(tag, "script") == 0) {
          /* An unfinished script at EOF must not execute, including at the
           * input budget boundary. */
          if (tk.pos == in_len) {
            capy_dom_warn(doc, CAPY_DOM_WARN_UNCLOSED_TAG);
            break;
          }
          off = (size_t)(tok.text - html);
          len = tok.text_len;
        } else {
          int raw = strcmp(tag, "style") == 0 ||
                    (scripting_enabled && strcmp(tag, "noscript") == 0);
          capy_dom_intern(doc, tok.text, tok.text_len, 0, !raw, &off, &len);
        }
        if (len > 0) {
          if (!hp_stack_in_svg(doc, stack, depth) && hp_is_table_struct(tag)) {
            if (!hp_is_ws_only(doc->strings + off, len)) {
              size_t tbl = hp_find_enclosing_table(doc, stack, depth);
              size_t idx = capy_dom_new_node(doc, CAPY_DOM_TEXT);
              if (idx != CAPY_DOM_NONE) {
                doc->nodes[idx].text_off = off;
                doc->nodes[idx].text_len = len;
                if (tbl != CAPY_DOM_NONE) hp_insert_before_node(doc, tbl, idx);
                else capy_dom_append_child(doc, parent, idx);
              }
            }
          } else {
            size_t idx = capy_dom_new_node(doc, CAPY_DOM_TEXT);
            if (idx != CAPY_DOM_NONE) {
              doc->nodes[idx].text_off = off;
              doc->nodes[idx].text_len = len;
              capy_dom_append_child(doc, parent, idx);
            }
          }
        }
        break;
      }
      case CAPY_HTML_TOKEN_START: {
        int in_svg = hp_stack_in_svg(doc, stack, depth);
        if (!in_svg) {
          const char *tn = tok.name;
          if (hp_closes_p(tn) && depth > 1u &&
              strcmp(doc->nodes[stack[depth - 1u]].name, "p") == 0) {
            depth--;
          }
          if (strcmp(tn, "li") == 0 && depth > 1u &&
              strcmp(doc->nodes[stack[depth - 1u]].name, "li") == 0) {
            depth--;
          } else if ((strcmp(tn, "dt") == 0 || strcmp(tn, "dd") == 0) &&
                     depth > 1u &&
                     (strcmp(doc->nodes[stack[depth - 1u]].name, "dt") == 0 ||
                      strcmp(doc->nodes[stack[depth - 1u]].name, "dd") == 0)) {
            depth--;
          } else if (strcmp(tn, "option") == 0 && depth > 1u &&
                     strcmp(doc->nodes[stack[depth - 1u]].name, "option") == 0) {
            depth--;
          } else if ((strcmp(tn, "td") == 0 || strcmp(tn, "th") == 0) &&
                     depth > 1u &&
                     (strcmp(doc->nodes[stack[depth - 1u]].name, "td") == 0 ||
                      strcmp(doc->nodes[stack[depth - 1u]].name, "th") == 0)) {
            depth--;
          } else if (strcmp(tn, "tr") == 0) {
            if (depth > 1u &&
                (strcmp(doc->nodes[stack[depth - 1u]].name, "td") == 0 ||
                 strcmp(doc->nodes[stack[depth - 1u]].name, "th") == 0)) {
              depth--;
            }
            if (depth > 1u &&
                strcmp(doc->nodes[stack[depth - 1u]].name, "tr") == 0) {
              depth--;
            }
            /* HTML5 implicit <tbody> when <tr> appears directly inside <table>. */
            if (depth > 1u &&
                strcmp(doc->nodes[stack[depth - 1u]].name, "table") == 0 &&
                depth < CAPY_DOM_MAX_DEPTH) {
              size_t tb = capy_dom_new_node(doc, CAPY_DOM_ELEMENT);
              if (tb != CAPY_DOM_NONE) {
                strcpy(doc->nodes[tb].name, "tbody");
                capy_dom_append_child(doc, stack[depth - 1u], tb);
                stack[depth++] = tb;
              }
            }
          }
          parent = stack[depth - 1u];
        }
        {
          size_t idx = capy_dom_new_node(doc, CAPY_DOM_ELEMENT);
          if (scripting_enabled && strcmp(tok.name, "noscript") == 0) {
            strcpy(tk.raw_end, tok.name);
            tk.in_raw = 1;
            tok.self_closing = 0;
          }
          if (strcmp(tok.name, "script") == 0) {
            capy_dom_warn(doc, CAPY_DOM_WARN_SCRIPT_BLOCKED);
          }
          if (idx != CAPY_DOM_NONE) {
            strcpy(doc->nodes[idx].name, tok.name);
            build_attrs(doc, &tok, idx);
            capy_dom_append_child(doc, parent, idx);
            if (!tok.self_closing && !is_void_element(doc->nodes[idx].name)) {
              if (depth < CAPY_DOM_MAX_DEPTH) {
                stack[depth++] = idx;
              } else {
                capy_dom_warn(doc, CAPY_DOM_WARN_DEPTH_LIMIT);
                doc->truncated = 1;
              }
            }
          }
        }
        if (tok.unclosed_tag) {
          capy_dom_warn(doc, CAPY_DOM_WARN_UNCLOSED_TAG);
        }
        break;
      }
      case CAPY_HTML_TOKEN_END: {
        size_t k = depth;
        int found = 0;
        while (k > 1) {
          k--;
          if (doc->nodes[stack[k]].type == CAPY_DOM_ELEMENT &&
              strcmp(doc->nodes[stack[k]].name, tok.name) == 0) {
            found = 1;
            break;
          }
        }
        if (found) {
          depth = k; /* close the matched element and anything still open in it */
        } else {
          capy_dom_warn(doc, CAPY_DOM_WARN_STRAY_END_TAG);
        }
        if (tok.unclosed_tag) {
          capy_dom_warn(doc, CAPY_DOM_WARN_UNCLOSED_TAG);
        }
        break;
      }
      case CAPY_HTML_TOKEN_COMMENT:
        if (tok.unclosed_comment) {
          capy_dom_warn(doc, CAPY_DOM_WARN_UNCLOSED_COMMENT);
        }
        break;
      case CAPY_HTML_TOKEN_DECL:
      case CAPY_HTML_TOKEN_EOF:
        break;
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
