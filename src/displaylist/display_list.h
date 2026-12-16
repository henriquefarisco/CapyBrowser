#ifndef CAPY_DISPLAY_LIST_H
#define CAPY_DISPLAY_LIST_H

/*
 * capy-browser-core: display-list emitter (Fase M3, part b).
 *
 * Walks the Fase M3a box tree (with M2 computed styles and the M1 DOM) and
 * emits a flat, ordered, versioned list of draw nodes that a compositor (the
 * CapyOS render backend, later) consumes -- text runs, background rectangles,
 * image placeholders and link bounds (with URLs resolved through the Fase C1
 * URL core), plus the scroll extent. There is no compositor-specific
 * assumption; the list is pure data.
 *
 * Versioned and additive: `version` is CAPY_DL_VERSION; new node kinds, node
 * fields and warnings are appended, never repurposed. Deterministic: the same
 * `(DOM, stylesheet, computed styles, box tree, base URL)` yields the same node
 * sequence, geometry and strings. Pure, allocation-free (caller-provided
 * arena), fail-closed (node/string budgets). No network, filesystem, clock,
 * RNG or image decode (placeholders only).
 */

#include <stddef.h>

#include "cascade.h"
#include "css_parse.h"
#include "dom.h"
#include "layout.h"

#define CAPY_DL_VERSION 1

/* Arena capacities (alpha; configurable per integration stage). */
#define CAPY_DL_MAX_NODES 4096u
#define CAPY_DL_STRING_ARENA 65536u

enum capy_dl_status {
  CAPY_DL_OK = 0,
  CAPY_DL_ERR_NULL = -1
};

/* Node kinds. Additive: append new kinds; never renumber. */
enum capy_dl_node_kind {
  CAPY_DL_TEXT = 0,   /* a run of text */
  CAPY_DL_RECT = 1,   /* a filled rectangle (e.g. a background) */
  CAPY_DL_IMAGE = 2,  /* an image: alt label + resolved src URL (no decode here) */
  CAPY_DL_LINK = 3,   /* a link bound with a resolved absolute URL */
  CAPY_DL_VIDEO = 4,  /* a video element: src + optional poster + media flags */
  CAPY_DL_INPUT = 5,  /* an <input>/<textarea>: label, value, form action, input flags */
  CAPY_DL_BUTTON = 6, /* a <button> or <input type=submit|button>: text, form action */
  CAPY_DL_CANVAS = 7, /* a <canvas>: dom_node + cell box sized from width/height */
  CAPY_DL_HR = 8      /* a horizontal divider rule <hr> */
};

/* Media flags for CAPY_DL_VIDEO (additive bitmask). */
#define CAPY_DL_MEDIA_CONTROLS (1u << 0)
#define CAPY_DL_MEDIA_AUTOPLAY (1u << 1)
#define CAPY_DL_MEDIA_LOOP     (1u << 2)
#define CAPY_DL_MEDIA_MUTED    (1u << 3)

/* Input type & state bitmask for CAPY_DL_INPUT / CAPY_DL_BUTTON (media_flags). */
#define CAPY_DL_INPUT_TEXT     (1u << 0)
#define CAPY_DL_INPUT_SEARCH   (1u << 1)
#define CAPY_DL_INPUT_PASSWORD (1u << 2)
#define CAPY_DL_INPUT_SUBMIT   (1u << 3)
#define CAPY_DL_INPUT_HIDDEN   (1u << 4)
#define CAPY_DL_INPUT_CHECKBOX (1u << 5)
#define CAPY_DL_INPUT_RADIO    (1u << 6)
#define CAPY_DL_INPUT_TEXTAREA (1u << 7)
#define CAPY_DL_INPUT_CHECKED  (1u << 8)
#define CAPY_DL_INPUT_DISABLED (1u << 9)

/* Additive general node flags (stored in media_flags). */
#define CAPY_DL_NODE_FLAG_DOWNLOAD (1u << 16) /* <a download> */
#define CAPY_DL_NODE_FLAG_SUBMIT   (1u << 17) /* button/input submits enclosing form */
#define CAPY_DL_NODE_FLAG_POST     (1u << 18) /* enclosing form uses POST */

enum capy_dl_warning {
  CAPY_DL_WARN_NODE_BUDGET = 1,  /* node pool full */
  CAPY_DL_WARN_STRING_BUDGET = 2 /* string arena full */
};

#define CAPY_DL_WARN_MAX 8u

struct capy_dl_warnings {
  enum capy_dl_warning codes[CAPY_DL_WARN_MAX];
  size_t count;
};

/*
 * A draw node. Geometry is in layout cells (top-left origin). String payloads
 * are ranges into dl->strings; an unused payload has a zero length. Per kind:
 *   TEXT  -> text (run bytes), color (if the node has a computed color);
 *   RECT  -> color (the fill);
 *   IMAGE -> label (the alt / a11y text, if any), url (the resolved absolute
 *            src URL, if it resolves -- lets the consumer fetch/decode it);
 *   LINK  -> url (the resolved absolute URL);
 *   VIDEO -> url (resolved src URL), poster (optional poster URL),
 *            label (optional aria-label/title), media_flags (controls/etc),
 *            dom_node (originating DOM node index).
 */
struct capy_dl_node {
  enum capy_dl_node_kind kind;
  long x;
  long y;
  long width;
  long height;
  size_t text_off;
  size_t text_len;
  size_t color_off;
  size_t color_len;
  size_t url_off;
  size_t url_len;
  size_t label_off;
  size_t label_len;
  size_t poster_off;
  size_t poster_len;
  uint32_t media_flags;
  size_t dom_node;
};

struct capy_dl {
  int version;
  struct capy_dl_node nodes[CAPY_DL_MAX_NODES];
  size_t node_count;
  char strings[CAPY_DL_STRING_ARENA];
  size_t string_len;
  long content_width;  /* scroll extent (viewport width) */
  long content_height; /* scroll extent (laid-out height) */
  int truncated;
  struct capy_dl_warnings warnings;
};

/*
 * Emit the display list for a laid-out, styled document. base_url (may be NULL)
 * resolves link hrefs through Fase C1; an href that cannot resolve to an
 * absolute URL is dropped (no LINK node). Always resets *out. Returns
 * CAPY_DL_OK, or CAPY_DL_ERR_NULL on a NULL argument. Budget exhaustion sets
 * out->truncated and the matching warning.
 */
int capy_displaylist(const struct capy_dom_doc *dom,
                     const struct capy_css_stylesheet *sheet,
                     const struct capy_css_cascade *casc,
                     const struct capy_layout_tree *layout, const char *base_url,
                     struct capy_dl *out);

const char *capy_dl_node_kind_name(enum capy_dl_node_kind k);
const char *capy_dl_warning_name(enum capy_dl_warning w);

#endif /* CAPY_DISPLAY_LIST_H */
