#ifndef CAPY_HTML_PARSE_STREAM_H
#define CAPY_HTML_PARSE_STREAM_H

/*
 * Incremental streaming HTML5 DOM parser built on capy_html_stream_tok and
 * the shared tree-builder state in html_parse.c. Pure freestanding C11, zero
 * malloc. Separate header so dom.h stays free of html_tokenizer.h.
 */

#include "dom.h"
#include "dom_internal.h"
#include "html_tokenizer.h"

struct capy_html_stream_parser {
  struct capy_html_stream_tok st;
  struct capy_hp_state hp;
  size_t bytes_seen;
  int finished;
};

int capy_html_stream_parser_init(struct capy_html_stream_parser *p,
                                 struct capy_dom_doc *doc,
                                 int scripting_enabled, unsigned int flags);
int capy_html_stream_parser_feed(struct capy_html_stream_parser *p,
                                 const char *chunk, size_t len);
int capy_html_stream_parser_finish(struct capy_html_stream_parser *p);

#endif /* CAPY_HTML_PARSE_STREAM_H */
