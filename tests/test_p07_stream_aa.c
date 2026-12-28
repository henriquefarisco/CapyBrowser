/*
 * tests/test_p07_stream_aa.c — P07 incremental chunked HTML5 tokenizer
 * (split UTF-8 / entities / tags / comments / rawtext across chunk sizes
 * 1, 2, 3, 5, 7, full) and WHATWG adoption-agency recovery.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dom.h"
#include "html_parse_stream.h"
#include "html_tokenizer.h"

static struct capy_dom_doc g_doc;
static struct capy_dom_doc g_doc_ref;
static int g_failures = 0;

#define CHECK(cond, msg)                                                      \
  do {                                                                        \
    if (!(cond)) {                                                            \
      fprintf(stderr, "FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__);       \
      g_failures++;                                                           \
    }                                                                         \
  } while (0)

struct tok_log {
  char buf[4096];
  size_t len;
  int last_was_text;
};

static void log_append(struct tok_log *lg, const char *s, size_t n) {
  if (lg->len + n + 1u > sizeof(lg->buf)) return;
  memcpy(lg->buf + lg->len, s, n);
  lg->len += n;
  lg->buf[lg->len] = '\0';
}

static void stream_emit(void *ctx, const struct capy_html_token *tok) {
  struct tok_log *lg = (struct tok_log *)ctx;
  if (tok->type == CAPY_HTML_TOKEN_TEXT) {
    if (!lg->last_was_text) log_append(lg, "[T:", 3u);
    log_append(lg, tok->text, tok->text_len);
    lg->last_was_text = 1;
    return;
  }
  if (lg->last_was_text) { log_append(lg, "]", 1u); lg->last_was_text = 0; }
  if (tok->type == CAPY_HTML_TOKEN_START) {
    log_append(lg, "<", 1u);
    log_append(lg, tok->name, strlen(tok->name));
    if (tok->has_href) {
      log_append(lg, " href=", 6u);
      log_append(lg, tok->href, strlen(tok->href));
    }
    log_append(lg, ">", 1u);
  } else if (tok->type == CAPY_HTML_TOKEN_END) {
    log_append(lg, "</", 2u);
    log_append(lg, tok->name, strlen(tok->name));
    log_append(lg, ">", 1u);
  } else if (tok->type == CAPY_HTML_TOKEN_COMMENT) {
    log_append(lg, "<!--", 4u);
  } else if (tok->type == CAPY_HTML_TOKEN_DECL) {
    log_append(lg, "<!D>", 4u);
  }
}

static void run_chunked(const char *input, size_t in_len, size_t chunk_sz,
                        struct tok_log *lg) {
  struct capy_html_stream_tok st;
  size_t pos = 0u;
  memset(lg, 0, sizeof(*lg));
  CHECK(capy_html_stream_tok_init(&st) == 0, "stream init");
  while (pos < in_len) {
    size_t take = (in_len - pos) < chunk_sz ? (in_len - pos) : chunk_sz;
    CHECK(capy_html_stream_tok_feed(&st, input + pos, take, stream_emit, lg) == 0,
          "stream feed");
    pos += take;
  }
  CHECK(capy_html_stream_tok_finish(&st, stream_emit, lg) == 0, "stream finish");
  if (lg->last_was_text) { log_append(lg, "]", 1u); lg->last_was_text = 0; }
}

static size_t find_nth_tag(const struct capy_dom_doc *d, const char *tag, size_t nth) {
  size_t seen = 0u;
  for (size_t i = 1u; i < d->node_count; ++i) {
    if (d->nodes[i].type == CAPY_DOM_ELEMENT &&
        strcmp(d->nodes[i].name, tag) == 0) {
      if (seen++ == nth) return i;
    }
  }
  return CAPY_DOM_NONE;
}

int main(void) {
  /* 1. Chunked tokenizer equivalence across sizes 1, 2, 3, 5, 7, full. */
  {
    const char *html =
        "<!DOCTYPE html>"
        "<!-- split comment -->"
        "<div data-x=\"1>2\">"
        "a\xC3\xA7\xC3\xA3o \xE2\x86\x92 \xF0\x9F\x98\x80 "
        "&amp;&lt;&copy;&#65;&#x20AC;&bogus;"
        "<a href=\"/go?a=1&amp;b=2\">ok</a>"
        "<script>var s='1<2';</script>"
        "</div>";
    size_t len = strlen(html);
    static const size_t k_sizes[] = {1u, 2u, 3u, 5u, 7u, 1024u};
    struct tok_log ref, cur;
    run_chunked(html, len, len, &ref);
    CHECK(strstr(ref.buf, "a\xC3\xA7\xC3\xA3o \xE2\x86\x92 \xF0\x9F\x98\x80 &<\xC2\xA9""A\xE2\x82\xAC&bogus;") != NULL,
          "decoded UTF-8 (2/3/4-byte) + named/numeric entities + literal unknown");
    CHECK(strstr(ref.buf, "<script>[T:var s='1<2';]</script>") != NULL,
          "rawtext script with '<' and split close tag");
    CHECK(strstr(ref.buf, "<a href=/go?a=1&amp;b=2>") != NULL,
          "split start tag preserves href across '>' inside attribute");
    for (size_t i = 0u; i < sizeof(k_sizes) / sizeof(k_sizes[0]); ++i) {
      run_chunked(html, len, k_sizes[i], &cur);
      CHECK(strcmp(ref.buf, cur.buf) == 0, "chunk size produces identical token stream");
    }
  }
  /* 2. Truncated UTF-8 at EOF produces U+FFFD replacement instead of dropping/crash. */
  {
    const char trunc[] = "x\xE2\x86";
    struct tok_log lg;
    run_chunked(trunc, 3u, 1u, &lg);
    CHECK(strcmp(lg.buf, "[T:x\xEF\xBF\xBD]") == 0, "truncated UTF-8 yields U+FFFD");
  }
  /* 3. Adoption-agency recovery: <b>bold<i>both</b>italic</i> (HTML5 mode). */
  {
    const char *html = "<b>bold<i>both</b>italic</i>";
    size_t b0, i0, i1;
    char tbuf[64];
    CHECK(capy_html_parse_mode(html, strlen(html), &g_doc, 1) == CAPY_DOM_OK, "parse aa");
    b0 = find_nth_tag(&g_doc, "b", 0u);
    i0 = find_nth_tag(&g_doc, "i", 0u);
    i1 = find_nth_tag(&g_doc, "i", 1u);
    CHECK(b0 != CAPY_DOM_NONE && i0 != CAPY_DOM_NONE && i1 != CAPY_DOM_NONE,
          "reopened <i> created");
    CHECK(g_doc.nodes[i0].parent == b0, "first <i> stays inside <b>");
    CHECK(g_doc.nodes[i1].parent == g_doc.root, "reopened <i> attached after <b>");
    capy_dom_get_text(&g_doc, i1, tbuf, sizeof(tbuf));
    CHECK(strcmp(tbuf, "italic") == 0, "reopened <i> wraps 'italic'");
    {
      int saw_stray = 0;
      for (size_t wi = 0u; wi < g_doc.warnings.count; ++wi)
        if (g_doc.warnings.codes[wi] == CAPY_DOM_WARN_STRAY_END_TAG) saw_stray = 1;
      CHECK(!saw_stray, "no stray </i> warning after adoption agency");
    }
  }
  /* 4. Multi-level inline misnesting + attribute cloning. */
  {
    const char *html = "<a href=\"/k\">1<b>2<i>3</a>4</i>5</b>";
    size_t a0, b1, off = 0u, alen = 0u;
    CHECK(capy_html_parse_ex(html, strlen(html), &g_doc, 0,
                             CAPY_HTML_FLAG_ADOPTION_AGENCY) == CAPY_DOM_OK,
          "parse explicit aa flag");
    a0 = find_nth_tag(&g_doc, "a", 0u);
    b1 = find_nth_tag(&g_doc, "b", 1u);
    CHECK(a0 != CAPY_DOM_NONE && b1 != CAPY_DOM_NONE, "multi-level reopen");
    CHECK(capy_dom_find_attr(&g_doc, &g_doc.nodes[a0], "href", &off, &alen) == 1,
          "original <a> keeps href");
    CHECK(find_nth_tag(&g_doc, "i", 1u) != CAPY_DOM_NONE, "inner <i> reopened too");
  }
  /* 5. Furthest-block recovery: <div><b>1<p>2</b>3</p></div>. */
  {
    const char *html = "<div><b>1<p>2</b>3</p></div>";
    size_t div, p, b1;
    char tbuf[64];
    CHECK(capy_html_parse_mode(html, strlen(html), &g_doc, 1) == CAPY_DOM_OK, "parse fb");
    div = find_nth_tag(&g_doc, "div", 0u);
    p = find_nth_tag(&g_doc, "p", 0u);
    b1 = find_nth_tag(&g_doc, "b", 1u);
    CHECK(p != CAPY_DOM_NONE && g_doc.nodes[p].parent == div, "<p> hoisted under <div>");
    CHECK(b1 != CAPY_DOM_NONE && g_doc.nodes[b1].parent == p, "<b> cloned inside <p>");
    capy_dom_get_text(&g_doc, b1, tbuf, sizeof(tbuf));
    CHECK(strcmp(tbuf, "2") == 0, "cloned <b> wraps '2'");
  }
  /* 6. Scope barrier: never adopt across <table> or <svg>. */
  {
    const char *html = "<b><table><tr><td>cell</b></td></tr></table>";
    size_t td = CAPY_DOM_NONE;
    CHECK(capy_html_parse_mode(html, strlen(html), &g_doc, 1) == CAPY_DOM_OK, "parse scope");
    td = find_nth_tag(&g_doc, "td", 0u);
    CHECK(td != CAPY_DOM_NONE && find_nth_tag(&g_doc, "b", 1u) == CAPY_DOM_NONE,
          "no adoption across table scope barrier");
  }

  /* 7. Streaming HTML5 DOM parser equivalence across chunk sizes 1, 3, 7, 0. */
  {
    const char *doc_html =
        "<!DOCTYPE html><div>"
        "utf8:\xC3\xA7\xE2\x86\x92\xF0\x9F\x98\x80 "
        "ent:&amp;lt;&copy;&#x41;"
        "<b>bold<i>both</b>italic</i>"
        "<title>T&amp;1</title>"
        "<script>var x='1<2';var y='3>4';</script>"
        "<noscript><p>nojs</p></noscript>"
        "</div>";
    size_t len = strlen(doc_html);
    static const size_t k_chunks[] = {1u, 3u, 7u, 0u};
    CHECK(capy_html_parse_ex(doc_html, len, &g_doc_ref, 1,
                             CAPY_HTML_FLAG_ADOPTION_AGENCY) == CAPY_DOM_OK,
          "stream ref parse");
    for (size_t ci = 0u; ci < sizeof(k_chunks) / sizeof(k_chunks[0]); ++ci) {
      CHECK(capy_html_parse_streaming(doc_html, len, k_chunks[ci], &g_doc, 1,
                                      CAPY_HTML_FLAG_ADOPTION_AGENCY) == CAPY_DOM_OK,
            "streaming parse ok");
      CHECK(g_doc.node_count == g_doc_ref.node_count,
            "streaming DOM node_count matches batch parse");
      {
        char t_ref[256], t_cur[256];
        size_t s_ref = find_nth_tag(&g_doc_ref, "script", 0u);
        size_t s_cur = find_nth_tag(&g_doc, "script", 0u);
        size_t ns_ref = find_nth_tag(&g_doc_ref, "noscript", 0u);
        size_t ns_cur = find_nth_tag(&g_doc, "noscript", 0u);
        capy_dom_get_text(&g_doc_ref, g_doc_ref.root, t_ref, sizeof(t_ref));
        capy_dom_get_text(&g_doc, g_doc.root, t_cur, sizeof(t_cur));
        CHECK(strcmp(t_ref, t_cur) == 0, "streaming full text matches batch");
        CHECK(strstr(t_cur, "ent:&lt;\xC2\xA9""A") != NULL,
              "streaming does not double-decode &amp;lt;");
        CHECK(s_ref != CAPY_DOM_NONE && s_cur != CAPY_DOM_NONE, "script exists");
        capy_dom_get_text(&g_doc_ref, s_ref, t_ref, sizeof(t_ref));
        capy_dom_get_text(&g_doc, s_cur, t_cur, sizeof(t_cur));
        CHECK(strcmp(t_ref, t_cur) == 0, "streaming script text matches batch");
        CHECK(ns_ref != CAPY_DOM_NONE && ns_cur != CAPY_DOM_NONE, "noscript exists");
        capy_dom_get_text(&g_doc_ref, ns_ref, t_ref, sizeof(t_ref));
        capy_dom_get_text(&g_doc, ns_cur, t_cur, sizeof(t_cur));
        CHECK(strcmp(t_ref, t_cur) == 0, "streaming noscript rawtext matches batch");
        CHECK(find_nth_tag(&g_doc, "i", 1u) != CAPY_DOM_NONE,
              "streaming preserves adoption agency reopen");
      }
    }
    /* Unclosed <script> at EOF warns and drops text. */
    {
      const char *unclosed = "<div>ok<script>alert(1)";
      int saw_unclosed = 0;
      size_t sc;
      char tbuf[64];
      CHECK(capy_html_parse_streaming(unclosed, strlen(unclosed), 2u, &g_doc, 1,
                                      CAPY_HTML_FLAG_ADOPTION_AGENCY) == CAPY_DOM_OK,
            "streaming unclosed script");
      sc = find_nth_tag(&g_doc, "script", 0u);
      CHECK(sc != CAPY_DOM_NONE, "unclosed script node created");
      capy_dom_get_text(&g_doc, sc, tbuf, sizeof(tbuf));
      CHECK(tbuf[0] == '\0', "unclosed script text dropped at EOF");
      for (size_t wi = 0u; wi < g_doc.warnings.count; ++wi)
        if (g_doc.warnings.codes[wi] == CAPY_DOM_WARN_UNCLOSED_TAG) saw_unclosed = 1;
      CHECK(saw_unclosed, "unclosed script warns UNCLOSED_TAG");
    }
    /* Incremental feed API check (noscript scripting_enabled=0 parses <p>). */
    {
      struct capy_html_stream_parser sp;
      const char *part1 = "<noscript><p>fa";
      const char *part2 = "llback</p></noscript>";
      CHECK(capy_html_stream_parser_init(&sp, &g_doc, 0, 0u) == CAPY_DOM_OK, "sp init");
      CHECK(capy_html_stream_parser_feed(&sp, part1, strlen(part1)) == CAPY_DOM_OK, "sp feed1");
      CHECK(capy_html_stream_parser_feed(&sp, part2, strlen(part2)) == CAPY_DOM_OK, "sp feed2");
      CHECK(capy_html_stream_parser_finish(&sp) == CAPY_DOM_OK, "sp finish");
      CHECK(find_nth_tag(&g_doc, "p", 0u) != CAPY_DOM_NONE, "noscript non-scripting parses <p>");
    }
  }

  printf("[test_p07_stream_aa] failures=%d\n", g_failures);
  return g_failures ? 1 : 0;
}
