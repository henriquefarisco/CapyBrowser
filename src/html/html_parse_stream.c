#include "html_parse_stream.h"

#include <string.h>

#define CAPY_HTML_STREAM_MAX_INPUT (8u * 1024u * 1024u)

static void hps_emit(void *ctx, const struct capy_html_token *tok) {
  struct capy_html_stream_parser *p = (struct capy_html_stream_parser *)ctx;
  struct capy_hp_state *hp = &p->hp;
  int text_decoded = 1;
  if (!tok) return;
  if (tok->type == CAPY_HTML_TOKEN_TEXT && hp->depth > 0u) {
    const char *tag = hp->doc->nodes[hp->stack[hp->depth - 1u]].name;
    /* capy_html_stream_tok emits rawtext undecoded for title/textarea. */
    if (strcmp(tag, "title") == 0 || strcmp(tag, "textarea") == 0) {
      text_decoded = 0;
    }
  }
  capy_hp_state_handle_token(hp, tok, NULL, text_decoded);
  if (hp->enter_raw_req) {
    strcpy(p->st.raw_end, hp->raw_end_req);
    p->st.in_raw = 1;
    p->st.state = 3;
    hp->enter_raw_req = 0;
  }
}

int capy_html_stream_parser_init(struct capy_html_stream_parser *p,
                                 struct capy_dom_doc *doc,
                                 int scripting_enabled, unsigned int flags) {
  if (!p || !doc) return CAPY_DOM_ERR_NULL;
  memset(p, 0, sizeof(*p));
  if (capy_html_stream_tok_init(&p->st) != 0) return CAPY_DOM_ERR_NULL;
  capy_hp_state_init(&p->hp, doc, scripting_enabled, flags, 1);
  return CAPY_DOM_OK;
}

int capy_html_stream_parser_feed(struct capy_html_stream_parser *p,
                                 const char *chunk, size_t len) {
  size_t take = len;
  if (!p || !p->hp.doc || (!chunk && len > 0u)) return CAPY_DOM_ERR_NULL;
  if (p->finished || len == 0u) return CAPY_DOM_OK;
  if (p->bytes_seen >= CAPY_HTML_STREAM_MAX_INPUT) {
    capy_dom_warn(p->hp.doc, CAPY_DOM_WARN_INPUT_TRUNCATED);
    p->hp.doc->truncated = 1;
    return CAPY_DOM_OK;
  }
  if (take > CAPY_HTML_STREAM_MAX_INPUT - p->bytes_seen) {
    take = CAPY_HTML_STREAM_MAX_INPUT - p->bytes_seen;
    capy_dom_warn(p->hp.doc, CAPY_DOM_WARN_INPUT_TRUNCATED);
    p->hp.doc->truncated = 1;
  }
  p->bytes_seen += take;
  return capy_html_stream_tok_feed(&p->st, chunk, take, hps_emit, p) == 0
             ? CAPY_DOM_OK
             : CAPY_DOM_ERR_NULL;
}

int capy_html_stream_parser_finish(struct capy_html_stream_parser *p) {
  if (!p || !p->hp.doc) return CAPY_DOM_ERR_NULL;
  if (p->finished) return CAPY_DOM_OK;
  p->finished = 1;
  if (capy_html_stream_tok_finish(&p->st, hps_emit, p) != 0)
    return CAPY_DOM_ERR_NULL;
  capy_hp_state_finish_stream(&p->hp);
  return CAPY_DOM_OK;
}

int capy_html_parse_streaming(const char *html, size_t html_len,
                              size_t chunk_size, struct capy_dom_doc *doc,
                              int scripting_enabled, unsigned int flags) {
  struct capy_html_stream_parser p;
  size_t pos = 0u;
  size_t step;
  int rc;
  if (!html || !doc) return CAPY_DOM_ERR_NULL;
  rc = capy_html_stream_parser_init(&p, doc, scripting_enabled, flags);
  if (rc != CAPY_DOM_OK) return rc;
  step = (chunk_size == 0u) ? html_len : chunk_size;
  while (pos < html_len) {
    size_t rem = html_len - pos;
    size_t take = rem < step ? rem : step;
    rc = capy_html_stream_parser_feed(&p, html + pos, take);
    if (rc != CAPY_DOM_OK) return rc;
    pos += take;
  }
  return capy_html_stream_parser_finish(&p);
}
