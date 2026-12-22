/* T07 (P07, Etapa 16B) — HTML5 tree builder (implicit <p>/<li>/<tbody>,
 * foster-parenting stray text outside table cells, SVG namespace), noscript
 * scripting on/off, template inertness, 128 KiB+1 / 512 KiB+1 / 1 MiB script,
 * 5 MiB HTML doc, 15,000 nodes, 20,000 attrs, and exact form encoding. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dom.h"
#include "forms.h"

static struct capy_dom_doc g_doc;
static int g_failures = 0;

#define CHECK(cond, msg)                                                      \
  do {                                                                        \
    if (!(cond)) {                                                            \
      fprintf(stderr, "FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__);       \
      g_failures++;                                                           \
    }                                                                         \
  } while (0)

static size_t find_first_tag(const struct capy_dom_doc *d, const char *tag) {
  for (size_t i = 1u; i < d->node_count; ++i) {
    if (d->nodes[i].type == CAPY_DOM_ELEMENT &&
        strcmp(d->nodes[i].name, tag) == 0) {
      return i;
    }
  }
  return CAPY_DOM_NONE;
}

static void check_script_size(size_t payload_sz, const char *label) {
  const char *pfx = "<html><body><script>var a='";
  const char *sfx = "';/*END*/</script><div id=\"after\">OK</div></body></html>";
  size_t total = strlen(pfx) + payload_sz + strlen(sfx);
  char *buf = (char *)malloc(total + 1u);
  size_t sc, div;
  char txt[32];
  CHECK(buf != NULL, label);
  if (!buf) return;
  memcpy(buf, pfx, strlen(pfx));
  memset(buf + strlen(pfx), 'x', payload_sz);
  memcpy(buf + strlen(pfx) + payload_sz, sfx, strlen(sfx) + 1u);
  CHECK(capy_html_parse_mode(buf, total, &g_doc, 1) == CAPY_DOM_OK, label);
  CHECK(g_doc.truncated == 0, label);
  sc = find_first_tag(&g_doc, "script");
  CHECK(sc != CAPY_DOM_NONE && g_doc.nodes[sc].first_child != CAPY_DOM_NONE, label);
  if (sc != CAPY_DOM_NONE && g_doc.nodes[sc].first_child != CAPY_DOM_NONE) {
    const struct capy_dom_node *tn = &g_doc.nodes[g_doc.nodes[sc].first_child];
    CHECK(tn->text_len == strlen("var a='") + payload_sz + strlen("';/*END*/"), label);
  }
  div = capy_dom_find_by_id(&g_doc, "after", 5u);
  CHECK(div != CAPY_DOM_NONE, label);
  if (div != CAPY_DOM_NONE) {
    capy_dom_get_text(&g_doc, div, txt, sizeof(txt));
    CHECK(strcmp(txt, "OK") == 0, label);
  }
  free(buf);
}

int main(void) {
  /* 1. Malformed HTML: implicit </p>, implicit <tbody>, foster-parenting, SVG. */
  {
    const char *html =
        "<p>para<div>box</div>"
        "<table>foster<tr><td>cell</td></tr></table>"
        "<svg><path d=\"M0 0L1 1\"/><rect width=\"4\" height=\"4\"/></svg>";
    size_t p, tbl, tb, path, rect;
    CHECK(capy_html_parse_mode(html, strlen(html), &g_doc, 1) == CAPY_DOM_OK,
          "parse malformed HTML");
    p = find_first_tag(&g_doc, "p");
    CHECK(p != CAPY_DOM_NONE && g_doc.nodes[p].next_sibling != CAPY_DOM_NONE &&
              strcmp(g_doc.nodes[g_doc.nodes[p].next_sibling].name, "div") == 0,
          "implicit </p> before <div>");
    tbl = find_first_tag(&g_doc, "table");
    tb = find_first_tag(&g_doc, "tbody");
    CHECK(tbl != CAPY_DOM_NONE && tb != CAPY_DOM_NONE &&
              g_doc.nodes[tb].parent == tbl,
          "implicit <tbody> inserted inside <table>");
    CHECK(g_doc.nodes[tbl].first_child == tb,
          "stray text foster-parented out of <table> (first child is tbody)");
    path = find_first_tag(&g_doc, "path");
    rect = find_first_tag(&g_doc, "rect");
    CHECK(path != CAPY_DOM_NONE && capy_dom_in_svg(&g_doc, path) == 1,
          "SVG <path> stays inside SVG namespace");
    CHECK(rect != CAPY_DOM_NONE && capy_dom_in_svg(&g_doc, rect) == 1,
          "SVG <rect> stays inside SVG namespace");
  }

  /* 2. <noscript> scripting on/off + <template> inertness + unclosed <script>. */
  {
    const char *ns = "<noscript><p id=\"fb\">OFF</p></noscript>"
                     "<template><img id=\"ti\" src=\"x\"></template>"
                     "<script>var incomplete=1";
    CHECK(capy_html_parse_mode(ns, strlen(ns), &g_doc, 0) == CAPY_DOM_OK,
          "parse noscript scripting=0");
    CHECK(capy_dom_find_by_id(&g_doc, "fb", 2u) != CAPY_DOM_NONE,
          "noscript parsed when scripting=0");
    CHECK(capy_html_parse_mode(ns, strlen(ns), &g_doc, 1) == CAPY_DOM_OK,
          "parse noscript scripting=1");
    CHECK(capy_dom_find_by_id(&g_doc, "fb", 2u) == CAPY_DOM_NONE,
          "noscript kept raw when scripting=1");
    CHECK(capy_dom_in_template(&g_doc, capy_dom_find_by_id(&g_doc, "ti", 2u)) == 1,
          "element inside <template> marked inert");
    {
      size_t sc = find_first_tag(&g_doc, "script");
      CHECK(sc != CAPY_DOM_NONE && g_doc.nodes[sc].first_child == CAPY_DOM_NONE,
            "unclosed <script> at EOF stays empty/inert");
    }
  }

  /* 3. Scripts > 128 KiB, > 512 KiB, and 1 MiB. */
  check_script_size(131073u, "script 128KiB+1");
  check_script_size(524289u, "script 512KiB+1");
  check_script_size(1048576u, "script 1MiB");

  /* 4. 5 MiB HTML document with trailing marker. */
  {
    const char *pfx = "<html><body><!--";
    const char *sfx = "--><div id=\"end5m\">DONE5M</div></body></html>";
    size_t pad = 5u * 1024u * 1024u;
    size_t total = strlen(pfx) + pad + strlen(sfx);
    char *buf = (char *)malloc(total + 1u);
    CHECK(buf != NULL, "alloc 5MiB HTML doc");
    if (buf) {
      memcpy(buf, pfx, strlen(pfx));
      memset(buf + strlen(pfx), 'z', pad);
      memcpy(buf + strlen(pfx) + pad, sfx, strlen(sfx) + 1u);
      CHECK(capy_html_parse_mode(buf, total, &g_doc, 1) == CAPY_DOM_OK,
            "parse 5MiB HTML");
      CHECK(g_doc.truncated == 0, "5MiB HTML not truncated");
      CHECK(capy_dom_find_by_id(&g_doc, "end5m", 5u) != CAPY_DOM_NONE,
            "marker after 5MiB comment found");
      free(buf);
    }
  }

  /* 5. 15,000 nodes & 20,000 attributes without truncation. */
  {
    size_t cap = 15200u * 32u;
    char *buf = (char *)malloc(cap);
    size_t pos = 0u;
    CHECK(buf != NULL, "alloc 15k nodes HTML");
    if (buf) {
      pos += (size_t)sprintf(buf + pos, "<div>");
      for (int i = 0; i < 15000; ++i) {
        if (i < 5000) pos += (size_t)sprintf(buf + pos, "<b a=\"1\" b=\"2\" c=\"3\"></b>");
        else if (i < 10000) pos += (size_t)sprintf(buf + pos, "<b d=\"4\"></b>");
        else pos += (size_t)sprintf(buf + pos, "<b></b>");
      }
      pos += (size_t)sprintf(buf + pos, "<span id=\"last\">Z</span></div>");
      CHECK(capy_html_parse_mode(buf, pos, &g_doc, 1) == CAPY_DOM_OK,
            "parse 15k nodes + 20k attrs");
      CHECK(g_doc.truncated == 0, "15k nodes + 20k attrs not truncated");
      CHECK(g_doc.node_count >= 15000u && g_doc.attr_count >= 20000u,
            "counts >= 15k nodes and >= 20k attrs");
      CHECK(capy_dom_find_by_id(&g_doc, "last", 4u) != CAPY_DOM_NONE,
            "final node after 15k nodes reachable");
      free(buf);
    }
  }

  /* 6. Exact form serialization: accents, spaces, '&', '=', select/checkbox/disabled. */
  {
    const char *fhtml =
        "<form method=\"post\" action=\"https://e.com/save\">"
        "<input name=\"msg\" value=\"a\xC3\xA7\xC3\xA3o teste&amp;x=1\">"
        "<input type=\"checkbox\" name=\"agree\" checked>"
        "<input type=\"checkbox\" name=\"skip\">"
        "<input name=\"off\" value=\"nope\" disabled>"
        "<select name=\"role\"><option value=\"a\">A</option>"
        "<option value=\"b\" selected>B</option></select>"
        "<button type=\"submit\" name=\"go\" value=\"1\">Send</button></form>";
    struct capy_dom_form_info fi;
    struct capy_form_field ff[CAPY_DOM_FORM_MAX_FIELDS];
    struct capy_form_request req;
    size_t btn;
    CHECK(capy_html_parse_mode(fhtml, strlen(fhtml), &g_doc, 1) == CAPY_DOM_OK,
          "parse form HTML");
    btn = find_first_tag(&g_doc, "button");
    CHECK(capy_dom_collect_form_fields(&g_doc, find_first_tag(&g_doc, "form"), btn, &fi) == 1,
          "collect form fields");
    CHECK(fi.field_count == 4u, "disabled & unchecked omitted (4 fields left)");
    for (size_t i = 0u; i < fi.field_count; ++i) {
      ff[i].name = fi.fields[i].name;
      ff[i].value = fi.fields[i].value;
    }
    CHECK(capy_form_submit(CAPY_FORM_POST, fi.action, NULL, ff, fi.field_count, &req) ==
              CAPY_FORM_OK,
          "serialize form POST");
    CHECK(strcmp(req.body, "msg=a%C3%A7%C3%A3o+teste%26x%3D1&agree=on&role=b&go=1") == 0,
          "exact UTF-8 + space + & + = form body");
  }

  printf("[test_p07_html5] failures=%d\n", g_failures);
  return g_failures ? 1 : 0;
}
