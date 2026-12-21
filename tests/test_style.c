#include "capy_test.h"
#include "css_style.h"
#include "dom.h"
#include "layout_px.h"

#include <stdio.h>
#include <string.h>

static struct capy_dom_doc g_dom;
static struct capy_style_sheet g_sheet;
static struct capy_style_tree g_tree;
static struct capy_dl_px g_dl;

static uint32_t mock_measure(const char *s, size_t len, uint32_t fs, int bold,
                             void *ctx) {
  (void)s;
  (void)bold;
  (void)ctx;
  return (uint32_t)len * (fs >= 20u ? 10u : 7u);
}

int main(void) {
  struct capy_test_ctx ctx = {0, 0};
  const char *html =
      "<html><head><style>"
      ":root{--accent:#0f766e;}"
      ".row{display:flex;justify-content:space-between;gap:12px;}"
      ".card{width:180px;padding:10px;border-radius:12px;"
      "background:linear-gradient(135deg,#ffffff,#e0f2fe);"
      "box-shadow:0 4px 12px rgba(0,0,0,0.1);}"
      ".card > p.lead{color:var(--accent) !important;}"
      "@media (min-width: 800px){.wide{display:grid;grid-template-columns:1fr 1fr;}}"
      "@media (max-width: 400px){.wide{display:none;}}"
      "</style></head><body>"
      "<div class=\"row\" id=\"hero\">"
      "<div class=\"card\"><p class=\"lead\" style=\"color:#ff0000\">Olá</p></div>"
      "<div class=\"card\"><a href=\"https://example.com\">Link</a></div>"
      "</div>"
      "<div class=\"wide\"><div>A</div><div>B</div></div>"
      "</body></html>";
  size_t hits[8];
  size_t nh;
  size_t lead, row;
  int found_grad = 0, found_shadow = 0, found_link = 0;
  int32_t card0_x = -1, card1_x = -1;
  size_t i;

  CAPY_TEST_CHECK(&ctx, capy_html_parse(html, strlen(html), &g_dom) == CAPY_DOM_OK);
  capy_style_sheet_init(&g_sheet, 1024u, 640u, 0);
  {
    const char *css =
        ":root{--accent:#0f766e;}"
        ".row{display:flex;justify-content:space-between;gap:12px;}"
        ".card{width:180px;padding:10px;border-radius:12px;"
        "background:linear-gradient(135deg,#ffffff,#e0f2fe);"
        "box-shadow:0 4px 12px rgba(0,0,0,0.1);}"
        ".card > p.lead{color:var(--accent) !important;}"
        "@media (min-width: 800px){.wide{display:grid;grid-template-columns:1fr 1fr;}}"
        "@media (max-width: 400px){.wide{display:none;}}";
    CAPY_TEST_CHECK(&ctx, capy_style_parse(&g_sheet, css, strlen(css)) == 1);
  }
  CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);

  lead = capy_style_query_one(&g_dom, g_dom.root, ".card > p.lead", 14u);
  CAPY_TEST_CHECK(&ctx, lead != CAPY_DOM_NONE);
  if (lead != CAPY_DOM_NONE) {
    /* !important CSS variable beats inline style="color:#ff0000". */
    CAPY_TEST_CHECK(&ctx, g_tree.styles[lead].color == 0xFF0F766Eu);
  }
  row = capy_style_query_one(&g_dom, g_dom.root, "div#hero.row", 12u);
  CAPY_TEST_CHECK(&ctx, row != CAPY_DOM_NONE);
  nh = capy_style_query_all(&g_dom, g_dom.root, ".card", 5u, hits, 8u);
  CAPY_TEST_CHECK(&ctx, nh == 2u);
  CAPY_TEST_CHECK(&ctx, capy_style_query_one(&g_dom, g_dom.root, ".card:first-child", 17u) == hits[0]);
  CAPY_TEST_CHECK(&ctx, capy_style_query_one(&g_dom, g_dom.root, ".card:last-child", 16u) == hits[1]);
  {
    size_t wide = capy_style_query_one(&g_dom, g_dom.root, ".wide", 5u);
    CAPY_TEST_CHECK(&ctx, wide != CAPY_DOM_NONE && g_tree.styles[wide].display == CAPY_DISP_GRID);
  }

  CAPY_TEST_CHECK(&ctx, capy_layout_px(&g_dom, &g_tree, "https://test.local/",
                                       1024, 640, mock_measure, NULL, &g_dl) == 0);
  for (i = 0u; i < g_dl.node_count; ++i) {
    const struct capy_dl_px_node *n = &g_dl.nodes[i];
    if (n->kind == CAPY_DL_PX_RECT && n->has_gradient) found_grad = 1;
    if (n->kind == CAPY_DL_PX_RECT && n->has_shadow) found_shadow = 1;
    if (n->kind == CAPY_DL_PX_LINK) found_link = 1;
    if (n->kind == CAPY_DL_PX_RECT && n->dom_node == hits[0]) card0_x = n->x;
    if (n->kind == CAPY_DL_PX_RECT && n->dom_node == hits[1]) card1_x = n->x;
  }
  CAPY_TEST_CHECK(&ctx, found_grad == 1);
  CAPY_TEST_CHECK(&ctx, found_shadow == 1);
  CAPY_TEST_CHECK(&ctx, found_link == 1);
  /* Flex space-between places second card on the far right, NOT stacked below. */
  CAPY_TEST_CHECK(&ctx, card0_x >= 0 && card1_x > card0_x + 500);

  return capy_test_report(&ctx, "style_px");
}
