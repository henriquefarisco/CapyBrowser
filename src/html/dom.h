#ifndef CAPY_DOM_H
#define CAPY_DOM_H

/*
 * capy-browser-core: tolerant HTML -> DOM-like tree (Fase M1).
 *
 * Builds a deterministic element/text tree from HTML, reusing the Fase C2
 * tokenizer. Tolerant (never aborts on malformed input; recovers with
 * warnings) and allocation-free: the caller provides a `struct capy_dom_doc`
 * arena (node pool + attribute pool + string arena). This is the structural
 * substrate for CSS (Fase M2) and static layout / display-list (Fase M3); it is
 * not a full HTML5 tree builder (no implied-tag insertion or adoption agency).
 */

#include <stddef.h>
#include <stdint.h>

/* Arena capacities for modern web documents (Etapa 16B / P07). */
#define CAPY_DOM_MAX_NODES 16384u
#define CAPY_DOM_MAX_ATTRS 24576u
#define CAPY_DOM_STRING_ARENA (6u * 1024u * 1024u)
#define CAPY_DOM_MAX_DEPTH 128u
#define CAPY_DOM_TAG_MAX 32u

/* Sentinel "no node / no offset" index. */
#define CAPY_DOM_NONE ((size_t)-1)

enum capy_dom_status {
  CAPY_DOM_OK = 0,
  CAPY_DOM_ERR_NULL = -1
};

enum capy_dom_node_type {
  CAPY_DOM_DOCUMENT = 0, /* synthetic root */
  CAPY_DOM_ELEMENT = 1,
  CAPY_DOM_TEXT = 2
};

/* Deterministic warnings, recorded once each in first-occurrence order during
 * the single parse pass (same input -> same sequence). */
enum capy_dom_warning {
  CAPY_DOM_WARN_INPUT_TRUNCATED = 1,  /* HTML exceeded the input budget */
  CAPY_DOM_WARN_NODE_BUDGET = 2,      /* node pool full */
  CAPY_DOM_WARN_ATTR_BUDGET = 3,      /* attribute pool full */
  CAPY_DOM_WARN_STRING_BUDGET = 4,    /* string arena full */
  CAPY_DOM_WARN_DEPTH_LIMIT = 5,      /* nesting exceeded CAPY_DOM_MAX_DEPTH */
  CAPY_DOM_WARN_STRAY_END_TAG = 6,    /* end tag with no open match */
  CAPY_DOM_WARN_UNCLOSED_TAG = 7,     /* a tag ran to end-of-input */
  CAPY_DOM_WARN_UNCLOSED_COMMENT = 8, /* a comment ran to end-of-input */
  CAPY_DOM_WARN_SCRIPT_BLOCKED = 9    /* script present; never executed */
};

#define CAPY_DOM_WARN_MAX 16u

struct capy_dom_warnings {
  enum capy_dom_warning codes[CAPY_DOM_WARN_MAX];
  size_t count;
};

/* An attribute: name/value as ranges into doc->strings (name lower-cased,
 * value entity-decoded). value_len is 0 for a value-less attribute. */
struct capy_dom_attr {
  size_t name_off;
  size_t name_len;
  size_t value_off;
  size_t value_len;
  int has_value;
};

struct capy_dom_node {
  enum capy_dom_node_type type;
  char name[CAPY_DOM_TAG_MAX + 1]; /* ELEMENT: lower-cased tag; "" otherwise */
  size_t attr_start;               /* ELEMENT: first attr index in doc->attrs */
  size_t attr_count;
  size_t text_off; /* TEXT: range into doc->strings */
  size_t text_len;
  size_t parent;
  size_t first_child;
  size_t last_child;
  size_t next_sibling;
};

#define CAPY_DOM_MAX_SHADOW_ROOTS 16u

struct capy_dom_shadow_link {
  size_t host_node;
  size_t sr_node;
  uint8_t is_open;
};

struct capy_dom_doc {
  struct capy_dom_node nodes[CAPY_DOM_MAX_NODES];
  size_t node_count;
  struct capy_dom_attr attrs[CAPY_DOM_MAX_ATTRS];
  size_t attr_count;
  char strings[CAPY_DOM_STRING_ARENA];
  size_t string_len;
  size_t root; /* index of the synthetic CAPY_DOM_DOCUMENT node */
  int truncated;
  struct capy_dom_warnings warnings;
  /* Wave 6 additive: attached Shadow DOM roots for layout/style projection. */
  struct capy_dom_shadow_link shadows[CAPY_DOM_MAX_SHADOW_ROOTS];
  size_t shadow_count;
};

/*
 * Parse HTML into a DOM-like tree. Always resets *doc first. Tolerant: returns
 * CAPY_DOM_OK except for a NULL argument (CAPY_DOM_ERR_NULL). Arena exhaustion
 * sets doc->truncated and the matching warning rather than failing.
 */
int capy_html_parse(const char *html, size_t html_len, struct capy_dom_doc *doc);

/* Enable scripting-dependent tokenization without executing any scripts. */
int capy_html_parse_mode(const char *html, size_t html_len,
                         struct capy_dom_doc *doc, int scripting_enabled);

/* Shared HTML fragment parser used by innerHTML and DOMParser (P07). */
int capy_html_parse_fragment(const char *html, size_t html_len,
                             struct capy_dom_doc *doc, int scripting_enabled);

/* Resources in template contents are inert until instantiated. */
int capy_dom_in_template(const struct capy_dom_doc *doc, size_t idx);
int capy_dom_in_svg(const struct capy_dom_doc *doc, size_t idx);

/* Accessors (also usable by M2/M3 and tests). */
const struct capy_dom_node *capy_dom_node_at(const struct capy_dom_doc *doc,
                                             size_t index);
const char *capy_dom_string(const struct capy_dom_doc *doc, size_t off);

/* Find an attribute by (lower-case) name on an element node. Returns 1 and sets
 * value_off/value_len on success, 0 otherwise. */
int capy_dom_find_attr(const struct capy_dom_doc *doc,
                       const struct capy_dom_node *node, const char *name,
                       size_t *value_off, size_t *value_len);

/* Find the first element node whose lower-cased "id" attribute equals `id`.
 * Returns the node index or CAPY_DOM_NONE. */
size_t capy_dom_find_by_id(const struct capy_dom_doc *doc, const char *id,
                           size_t id_len);

/* Copy concatenated text of the first <title> element into `out` (NUL-terminated
 * when `out_cap > 0`). Returns bytes written (excluding NUL). */
size_t capy_dom_get_title(const struct capy_dom_doc *doc, char *out,
                          size_t out_cap);

/* Replace or create the <title> element text in `doc`. Returns 1 on success,
 * 0 on invalid arguments or arena exhaustion. */
int capy_dom_set_title(struct capy_dom_doc *doc, const char *title,
                       size_t title_len);

/* Collect concatenated text descendants of `node_idx` into `out` (NUL-terminated
 * when `out_cap > 0`). Returns bytes written (excluding NUL). */
size_t capy_dom_get_text(const struct capy_dom_doc *doc, size_t node_idx,
                         char *out, size_t out_cap);

/* Replace `node_idx`'s children with a single text node containing `text`.
 * Returns 1 on success, 0 on invalid node or arena exhaustion. */
int capy_dom_set_text(struct capy_dom_doc *doc, size_t node_idx,
                      const char *text, size_t text_len);

/* Set (or append) an element attribute (name lower-cased). Returns 1 on success,
 * 0 on invalid node/name or arena/attribute pool exhaustion. */
int capy_dom_set_attr(struct capy_dom_doc *doc, size_t node_idx,
                      const char *name, size_t name_len,
                      const char *value, size_t value_len);

/* Find the first element matching a simple selector (`#id`, `.class`, or `tag`).
 * Returns the node index or CAPY_DOM_NONE. */
size_t capy_dom_query_selector(const struct capy_dom_doc *doc, const char *sel,
                               size_t sel_len);

/* Create a detached element node with lower-cased `tag`. Returns CAPY_DOM_NONE
 * on invalid tag or node pool exhaustion. */
size_t capy_dom_create_element(struct capy_dom_doc *doc, const char *tag,
                               size_t tag_len);

/* Optional flags for capy_html_parse_ex(). */
#define CAPY_HTML_FLAG_ADOPTION_AGENCY 1u

int capy_html_parse_ex(const char *html, size_t html_len,
                       struct capy_dom_doc *doc, int scripting_enabled,
                       unsigned int flags);

/* Wave 6 additive: streaming HTML5 parse over capy_html_stream_tok.
 * Splits `html` into chunks of `chunk_size` bytes (0 = single chunk). */
int capy_html_parse_streaming(const char *html, size_t html_len,
                              size_t chunk_size, struct capy_dom_doc *doc,
                              int scripting_enabled, unsigned int flags);

/* Attach detached `child_idx` as last child of `parent_idx`. Rejects cycles or
 * already-attached children. Returns 1 on success, 0 otherwise. */
int capy_dom_attach_child(struct capy_dom_doc *doc, size_t parent_idx,
                          size_t child_idx);

/*
 * Inspect <meta http-equiv="refresh" content="delay;url=..."> elements.
 * Returns 1 if a valid safe redirect URL was found (writing delay to
 * `delay_sec_out` if non-NULL and NUL-terminated URL to `url_out`), or 0 if
 * none exists, the scheme is unsafe (javascript:/file:/data:/vbscript:/blob:),
 * or the URL does not fit `url_cap`.
 */
int capy_dom_find_meta_refresh(const struct capy_dom_doc *dom,
                               unsigned int *delay_sec_out, char *url_out,
                               size_t url_cap);

/* Bounded form inspection types for host-side GET/POST form submission. */
#define CAPY_DOM_FORM_MAX_FIELDS 32u
#define CAPY_DOM_FORM_NAME_MAX 64u
#define CAPY_DOM_FORM_VAL_MAX 512u
#define CAPY_DOM_FORM_ACTION_MAX 2048u

struct capy_dom_form_field {
  size_t dom_node;
  char name[CAPY_DOM_FORM_NAME_MAX + 1];
  char value[CAPY_DOM_FORM_VAL_MAX + 1];
  char type[24];
  int is_submit;
};

struct capy_dom_form_info {
  size_t form_node;
  char action[CAPY_DOM_FORM_ACTION_MAX + 1];
  int is_post;
  struct capy_dom_form_field fields[CAPY_DOM_FORM_MAX_FIELDS];
  size_t field_count;
};

/* Find the nearest enclosing <form> element (or `node_idx` itself if it is a
 * <form>). Returns CAPY_DOM_NONE if none exists. */
size_t capy_dom_find_enclosing_form(const struct capy_dom_doc *doc,
                                    size_t node_idx);

/* Collect form metadata (action, method) and submittable fields (<input>,
 * <textarea>, <select>, and the activated submit button `submit_node` if any)
 * for the form containing `form_or_control_node`. Returns 1 if a form or
 * standalone named control was collected, 0 otherwise. */
int capy_dom_collect_form_fields(const struct capy_dom_doc *doc,
                                 size_t form_or_control_node,
                                 size_t submit_node,
                                 struct capy_dom_form_info *out);

const char *capy_dom_warning_name(enum capy_dom_warning w);

#endif /* CAPY_DOM_H */
