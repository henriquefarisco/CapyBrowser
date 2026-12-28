#include "capy_test.h"
#include "css_style.h"
#include "dom.h"
#include "layout_px.h"

#include <stdio.h>
#include <stdio.h>
#include <stdlib.h>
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

/* Reproduces fractional glyph rounding where per-word rounded widths sum
 * slightly higher than measuring the whole string at once (e.g. 57 vs 54). */
static uint32_t rounding_measure(const char *s, size_t len, uint32_t fs,
                                 int bold, void *ctx) {
  (void)s;
  (void)fs;
  (void)bold;
  (void)ctx;
  return (uint32_t)((len * 63u + 9u) / 10u);
}

static const struct capy_dl_px_node *box(const char *selector) {
  size_t i, idx = capy_style_query_one(&g_dom, g_dom.root, selector, strlen(selector));
  if (idx == CAPY_DOM_NONE) return NULL;
  for (i = 0u; i < g_dl.node_count; i++)
    if (g_dl.nodes[i].dom_node == idx) return &g_dl.nodes[i];
  return NULL;
}

static void check_alignment(struct capy_test_ctx *ctx) {
  const char *html =
      "<body style='margin:0'>"
      "<center><form id='f' style='width:400px;background:red'>"
      "<table id='t' width='300' style='background:red'><tbody><tr><td align='center'>"
      "<span id='ib' style='display:inline-block;width:200px;background:red'>"
      "<div><input id='q' style='width:100%'></div></span></td></tr></tbody></table>"
      "<input id='b' style='display:block;width:100px;margin:0 auto'>"
      "<div id='r' style='width:100px;margin-left:auto;background:blue'></div>"
      "</form></center>"
      "<div style='text-align:center'>"
      "<div id='plain' style='width:120px;background:blue'></div>"
      "<div id='auto' style='max-width:280px;padding:10px;margin:0 auto;background:blue'></div>"
      "<span style='display:inline-block;width:50%;background:blue' id='pct'></span></div>"
      "<div style='width:40px;white-space:nowrap'><span>Two words</span></div>"
      "<div style='display:flex;align-items:center'>"
      "<div id='short' style='width:40px;height:20px;background:red'></div>"
      "<div id='tall' style='width:40px;height:40px;background:blue'></div></div>"
      "<div style='display:flex;flex-direction:column;align-items:center'>"
      "<div id='col' style='width:120px;background:red'></div></div>"
      "<div style='text-align:center;width:140px'>"
      "<input id='one' style='width:100px'><input type='hidden'>"
      "<input id='two' style='width:60px'></div></body>";
  size_t i;
  int whole = 0;
  CAPY_TEST_CHECK(ctx, capy_html_parse(html, strlen(html), &g_dom) == CAPY_DOM_OK);
  capy_style_sheet_init(&g_sheet, 800u, 600u, 0);
  CAPY_TEST_CHECK(ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
  CAPY_TEST_CHECK(ctx, capy_layout_px(&g_dom, &g_tree, "", 800, 600, mock_measure, NULL, &g_dl) == 0);
  CAPY_TEST_CHECK(ctx, box("#f") && box("#f")->x == 200);
  CAPY_TEST_CHECK(ctx, box("#t") && box("#t")->x == 250 && box("#t")->w == 300);
  CAPY_TEST_CHECK(ctx, box("#ib") && box("#ib")->x == 300);
  CAPY_TEST_CHECK(ctx, box("#q") && box("#q")->x == 300 && box("#q")->w == 200);
  CAPY_TEST_CHECK(ctx, box("#b") && box("#b")->x == 350);
  CAPY_TEST_CHECK(ctx, box("#r") && box("#r")->x == 500);
  CAPY_TEST_CHECK(ctx, box("#plain") && box("#plain")->x == 0);
  CAPY_TEST_CHECK(ctx, box("#auto") && box("#auto")->x == 250 && box("#auto")->w == 300);
  CAPY_TEST_CHECK(ctx, box("#pct") && box("#pct")->x == 200 && box("#pct")->w == 400);
  for (i = 0u; i < g_dl.node_count; i++) {
    const struct capy_dl_px_node *n = &g_dl.nodes[i];
    if (n->kind == CAPY_DL_PX_TEXT && n->text_len == 9u &&
        memcmp(g_dl.strings + n->text_off, "Two words", 9u) == 0) whole++;
  }
  CAPY_TEST_CHECK(ctx, whole == 1);
  CAPY_TEST_CHECK(ctx, box("#short") && box("#tall") && box("#short")->y == box("#tall")->y + 10);
  CAPY_TEST_CHECK(ctx, box("#col") && box("#col")->x == 340);
  CAPY_TEST_CHECK(ctx, box("#one") && box("#one")->x == 20);
  CAPY_TEST_CHECK(ctx, box("#two") && box("#two")->x == 40);
}

static void check_nested_layout(struct capy_test_ctx *ctx) {
  static char html[8192];
  const char *css = "div{display:flex;flex-direction:column;align-items:center}"
                    ".nested{width:400px}.second{width:120px;height:8px;background:blue}";
  size_t i;
  strcpy(html, "<body style='margin:0'>");
  for (i = 0; i < 84u; i++) strcat(html, "<div class='nested'>");
  strcat(html, "<input id='deep' style='width:100px'>");
  for (i = 0; i < 84u; i++) strcat(html, "<span class='second'></span></div>");
  strcat(html, "</body>");
  CAPY_TEST_CHECK(ctx, capy_html_parse(html, strlen(html), &g_dom) == CAPY_DOM_OK);
  capy_style_sheet_init(&g_sheet, 400u, 600u, 0);
  CAPY_TEST_CHECK(ctx, capy_style_parse(&g_sheet, css, strlen(css)) == 1);
  CAPY_TEST_CHECK(ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
  CAPY_TEST_CHECK(ctx, capy_layout_px(&g_dom, &g_tree, "", 400, 600, mock_measure, NULL, &g_dl) == 0);
  CAPY_TEST_CHECK(ctx, box("#deep") && box("#deep")->x == 150);
  CAPY_TEST_CHECK(ctx, !g_dl.truncated && g_dl.node_count == 85u);
  CAPY_TEST_CHECK(ctx, g_dl.nodes[84].x == 140 && g_dl.nodes[84].y == 34 + 83 * 8);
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

  /* Step 3: <noscript> hidden, // protocol-relative, srcset, <picture>, <video><source>. */
  {
    static const char *s3 =
        "<html><body>"
        "<noscript><p id=\"ns\">hidden</p></noscript>"
        "<img id=\"i1\" src=\"//cdn.example/logo@2x.svg\">"
        "<img id=\"i2\" srcset=\"/a-1x.png 1x, /a-2x.png 2x\">"
        "<picture><source srcset=\"/pic.webp 1x, /pic2.webp 2x\"><img alt=\"p\"></picture>"
        "<video><source src=\"/bad.ogv\" type=\"video/ogg\">"
        "<source src=\"/clip.mp4\" type=\"video/mp4\"></video>"
        "</body></html>";
    int saw_ns = 0, saw_i1 = 0, saw_i2 = 0, saw_pic = 0, saw_vid = 0;
    CAPY_TEST_CHECK(&ctx, capy_html_parse(s3, strlen(s3), &g_dom) == CAPY_DOM_OK);
    capy_style_sheet_init(&g_sheet, 1024u, 640u, 0);
    CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
    CAPY_TEST_CHECK(&ctx, capy_layout_px(&g_dom, &g_tree, "https://test.local/app/",
                                         1024, 640, mock_measure, NULL, &g_dl) == 0);
    for (i = 0u; i < g_dl.node_count; ++i) {
      const struct capy_dl_px_node *n = &g_dl.nodes[i];
      const char *u = g_dl.strings + n->url_off;
      if (n->kind == CAPY_DL_PX_TEXT && n->text_len == 6u &&
          memcmp(g_dl.strings + n->text_off, "hidden", 6u) == 0) saw_ns = 1;
      if (n->kind == CAPY_DL_PX_IMAGE &&
          n->url_len == strlen("https://cdn.example/logo@2x.svg") &&
          memcmp(u, "https://cdn.example/logo@2x.svg", n->url_len) == 0) saw_i1 = 1;
      if (n->kind == CAPY_DL_PX_IMAGE &&
          n->url_len == strlen("https://test.local/a-1x.png") &&
          memcmp(u, "https://test.local/a-1x.png", n->url_len) == 0) saw_i2 = 1;
      if (n->kind == CAPY_DL_PX_IMAGE &&
          n->url_len == strlen("https://test.local/pic.webp") &&
          memcmp(u, "https://test.local/pic.webp", n->url_len) == 0) saw_pic = 1;
      if (n->kind == CAPY_DL_PX_VIDEO &&
          n->url_len == strlen("https://test.local/clip.mp4") &&
          memcmp(u, "https://test.local/clip.mp4", n->url_len) == 0) saw_vid = 1;
    }
    CAPY_TEST_CHECK(&ctx, !saw_ns);
    CAPY_TEST_CHECK(&ctx, saw_i1);
    CAPY_TEST_CHECK(&ctx, saw_i2);
    CAPY_TEST_CHECK(&ctx, saw_pic);
    CAPY_TEST_CHECK(&ctx, saw_vid);
  }

  /* Step 4: background-image, calc(), :empty, :nth-child(2n+1), abs/z-index,
   * overflow clip, margin-left:auto, inline flow, grid auto-fit+span, table colspan. */
  {
    static const char *s4_html =
        "<html><body>"
        "<div class=\"rel\"><div class=\"abs\">top</div></div>"
        "<div class=\"hero\">bg</div>"
        "<div class=\"calcbox\">c</div>"
        "<div class=\"clip\"><p>clipped</p></div>"
        "<div class=\"right\">r</div>"
        "<div class=\"emp\"></div>"
        "<ul class=\"lst\"><li>1</li><li>2</li><li>3</li></ul>"
        "<p class=\"inl\"><span>Hello</span> <b>World</b></p>"
        "<div class=\"grd\"><div class=\"sp2\">A</div><div>B</div><div>C</div></div>"
        "<table><tr><td colspan=\"2\">Wide</td></tr><tr><td>L</td><td>R</td></tr></table>"
        "</body></html>";
    static const char *s4_css =
        ".rel{position:relative;width:400px;height:100px;}"
        ".abs{position:absolute;right:10px;bottom:5px;width:80px;height:20px;z-index:5;}"
        ".hero{background-image:url(/banner.webp);background-size:cover;width:200px;height:100px;}"
        ".calcbox{width:calc(100px + 50px);}"
        ".clip{overflow:hidden;height:20px;width:100px;}"
        ".right{width:100px;margin-left:auto;}"
        ".grd{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:10px;}"
        ".sp2{grid-column:span 2;}";
    size_t abs_n, hero_n, calc_n, emp_n, li_odd[4], sp2_n;
    int saw_bg = 0, saw_clip = 0, saw_z = 0, abs_x = -1, right_x = -1;
    int32_t hello_y = -1, world_y = -1, world_x = -1, hello_x = -1;
    CAPY_TEST_CHECK(&ctx, capy_html_parse(s4_html, strlen(s4_html), &g_dom) == CAPY_DOM_OK);
    capy_style_sheet_init(&g_sheet, 1000u, 600u, 0);
    CAPY_TEST_CHECK(&ctx, capy_style_parse(&g_sheet, s4_css, strlen(s4_css)) == 1);
    CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
    abs_n = capy_style_query_one(&g_dom, g_dom.root, ".abs", 4u);
    hero_n = capy_style_query_one(&g_dom, g_dom.root, ".hero", 5u);
    calc_n = capy_style_query_one(&g_dom, g_dom.root, ".calcbox", 8u);
    emp_n = capy_style_query_one(&g_dom, g_dom.root, ".emp:empty", 10u);
    sp2_n = capy_style_query_one(&g_dom, g_dom.root, ".sp2", 4u);
    CAPY_TEST_CHECK(&ctx, emp_n != CAPY_DOM_NONE);
    CAPY_TEST_CHECK(&ctx, capy_style_query_all(&g_dom, g_dom.root, ".lst li:nth-child(2n+1)", 23u, li_odd, 4u) == 2u);
    CAPY_TEST_CHECK(&ctx, calc_n != CAPY_DOM_NONE && g_tree.styles[calc_n].width.value == 15000);
    CAPY_TEST_CHECK(&ctx, hero_n != CAPY_DOM_NONE && g_tree.styles[hero_n].bg_image_idx == 1u &&
                    g_tree.styles[hero_n].bg_image_size == 1u);
    CAPY_TEST_CHECK(&ctx, sp2_n != CAPY_DOM_NONE && g_tree.styles[sp2_n].grid_col_span == 2u);
    CAPY_TEST_CHECK(&ctx, capy_layout_px(&g_dom, &g_tree, "https://test.local/",
                                         1000, 600, mock_measure, NULL, &g_dl) == 0);
    for (i = 0u; i < g_dl.node_count; ++i) {
      const struct capy_dl_px_node *n = &g_dl.nodes[i];
      if (n->kind == CAPY_DL_PX_RECT && n->bg_image_len > 0u) saw_bg = 1;
      if (n->has_clip) saw_clip = 1;
      if (n->z_index == 5) saw_z = 1;
      if (n->kind == CAPY_DL_PX_TEXT && n->text_len == 3u &&
          memcmp(g_dl.strings + n->text_off, "top", 3u) == 0) abs_x = n->x;
      if (n->kind == CAPY_DL_PX_TEXT && n->text_len == 1u &&
          g_dl.strings[n->text_off] == 'r') right_x = n->x;
      if (n->kind == CAPY_DL_PX_TEXT && n->text_len == 5u &&
          memcmp(g_dl.strings + n->text_off, "Hello", 5u) == 0) { hello_x = n->x; hello_y = n->y; }
      if (n->kind == CAPY_DL_PX_TEXT && n->text_len == 5u &&
          memcmp(g_dl.strings + n->text_off, "World", 5u) == 0) { world_x = n->x; world_y = n->y; }
    }
    (void)abs_n;
    CAPY_TEST_CHECK(&ctx, saw_bg && saw_clip && saw_z);
    CAPY_TEST_CHECK(&ctx, abs_x > 250);
    CAPY_TEST_CHECK(&ctx, right_x > 800);
    CAPY_TEST_CHECK(&ctx, hello_y >= 0 && world_y == hello_y && world_x > hello_x);
  }

  check_alignment(&ctx);
  check_nested_layout(&ctx);

  /* T08 (P08, Etapa 16B): per-element scoped --vars & cycles, 4097 rules,
   * 65 matching rules on one target, @layer/@supports, :is/:where/:nth-of-type. */
  {
    const char *vhtml =
        "<div id=\"s1\"><span id=\"c1\"></span><span id=\"ov\"></span></div>"
        "<div id=\"s2\"><span id=\"c2\"></span></div>"
        "<div id=\"cyc\"></div>"
        "<p id=\"t65\" class=\"m\"></p>"
        "<input id=\"cb\" type=\"checkbox\" checked>"
        "<input id=\"dis\" disabled>";
    const char *vcss =
        "#s1 { --cor: #ff0000; }"
        "#s2 { --cor: #0000ff; }"
        "#c1, #c2, #ov { color: var(--cor); }"
        "#ov { --cor: #00ff00; }"
        "#cyc { --a: var(--b); --b: var(--a); color: var(--a, #112233); }"
        "@layer base { #c1 { opacity: 0.5; } }"
        "@supports (display: flex) { #s1 { display: flex; } }"
        "@supports (bogus-prop: 1) { #s2 { display: none; } }"
        ":is(#c1, #c2) { font-size: 16px; }"
        ":where(#s2) span:nth-of-type(1) { font-weight: bold; }";
    size_t s1, s2, c1, c2, ov, cyc, cb, dis;
    CAPY_TEST_CHECK(&ctx, capy_html_parse(vhtml, strlen(vhtml), &g_dom) == CAPY_DOM_OK);
    capy_style_sheet_init(&g_sheet, 1280u, 720u, 0);
    CAPY_TEST_CHECK(&ctx, capy_style_parse(&g_sheet, vcss, strlen(vcss)) == 1);
    CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
    s1 = capy_dom_find_by_id(&g_dom, "s1", 2u);
    s2 = capy_dom_find_by_id(&g_dom, "s2", 2u);
    c1 = capy_dom_find_by_id(&g_dom, "c1", 2u);
    c2 = capy_dom_find_by_id(&g_dom, "c2", 2u);
    ov = capy_dom_find_by_id(&g_dom, "ov", 2u);
    cyc = capy_dom_find_by_id(&g_dom, "cyc", 3u);
    cb = capy_dom_find_by_id(&g_dom, "cb", 2u);
    dis = capy_dom_find_by_id(&g_dom, "dis", 3u);
    CAPY_TEST_CHECK(&ctx, g_tree.styles[c1].color == 0xFFFF0000u);
    CAPY_TEST_CHECK(&ctx, g_tree.styles[c2].color == 0xFF0000FFu);
    CAPY_TEST_CHECK(&ctx, g_tree.styles[ov].color == 0xFF00FF00u);
    CAPY_TEST_CHECK(&ctx, g_tree.styles[cyc].var_cycle_hit == 1u);
    CAPY_TEST_CHECK(&ctx, g_tree.styles[cyc].color == 0xFF112233u);
    CAPY_TEST_CHECK(&ctx, g_tree.styles[s1].display == CAPY_DISP_FLEX);
    CAPY_TEST_CHECK(&ctx, g_tree.styles[s2].display != CAPY_DISP_NONE);
    CAPY_TEST_CHECK(&ctx, g_tree.styles[c1].font_size == 16u &&
                              g_tree.styles[c2].font_bold == 1);
    CAPY_TEST_CHECK(&ctx, capy_style_match_selector(&g_dom, cb, ":checked", 8u) == 1);
    CAPY_TEST_CHECK(&ctx, capy_style_match_selector(&g_dom, dis, ":disabled", 9u) == 1);

    /* 4,097 rules + 65 matching rules on #t65 (rule #65 must win!). */
    {
      char *big = (char *)malloc(262144u);
      size_t pos = 0u, t65;
      CAPY_TEST_CHECK(&ctx, big != NULL);
      if (big) {
        int k;
        for (k = 0; k < 4032; ++k) {
          pos += (size_t)sprintf(big + pos, ".x%d { color: #111111; }\n", k);
        }
        for (k = 0; k < 64; ++k) {
          pos += (size_t)sprintf(big + pos, ".m { background-color: #222222; }\n");
        }
        pos += (size_t)sprintf(big + pos, ".m { background-color: #00aa55; }\n");
        capy_style_sheet_init(&g_sheet, 1280u, 720u, 0);
        CAPY_TEST_CHECK(&ctx, capy_style_parse(&g_sheet, big, pos) == 1);
        CAPY_TEST_CHECK(&ctx, g_sheet.rule_count == 4097u);
        CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
        t65 = capy_dom_find_by_id(&g_dom, "t65", 3u);
        CAPY_TEST_CHECK(&ctx, t65 != CAPY_DOM_NONE &&
                                  g_tree.styles[t65].bg_color == 0xFF00AA55u);
        free(big);
      }
    }
  }

  /* T09 (P09, Etapa 16B): 13-col grid, 65 flex items, sticky, nested clips,
   * and hit-test / z-index / clip parity. */
  {
    char *html = (char *)malloc(16384u);
    size_t pos = 0u;
    const char *p9css =
        ".g13 { display: grid; grid-template-columns: repeat(13, 1fr); gap: 2px; }"
        ".g13 > div { background: #eeeeee; }"
        ".f65 { display: flex; flex-wrap: wrap; gap: 2px; }"
        ".fi { width: 20px; height: 10px; background: #cccccc; }"
        ".stk { position: sticky; top: 8px; height: 24px; background: #123456; }"
        ".co { overflow: hidden; width: 100px; height: 80px; }"
        ".ci { overflow: hidden; width: 60px; height: 40px; }"
        ".hit { width: 80px; height: 40px; background: #aaaaaa; }"
        ".ovl { position: relative; height: 40px; }"
        ".z1 { position: absolute; left: 0; top: 0; width: 50px; height: 50px; z-index: 1; background: #ff0000; }"
        ".z9 { position: absolute; left: 0; top: 0; width: 50px; height: 50px; z-index: 9; background: #00ff00; }";
    CAPY_TEST_CHECK(&ctx, html != NULL);
    if (html) {
      int k;
      size_t stk_n, z9_n;
      pos += (size_t)sprintf(html + pos, "<div class=\"g13\">");
      for (k = 0; k < 13; ++k) pos += (size_t)sprintf(html + pos, "<div id=\"gc%d\">c</div>", k);
      pos += (size_t)sprintf(html + pos, "</div><div class=\"f65\">");
      for (k = 0; k < 65; ++k) pos += (size_t)sprintf(html + pos, "<div class=\"fi\" id=\"fx%d\"></div>", k);
      pos += (size_t)sprintf(html + pos,
          "</div><div class=\"stk\" id=\"stk\">bar</div>"
          "<div class=\"co\"><div class=\"ci\"><div class=\"hit\" id=\"hin\">ok</div></div></div>"
          "<div class=\"ovl\"><div class=\"z1\" id=\"lo\"></div><div class=\"z9\" id=\"hi\"></div></div>");
      CAPY_TEST_CHECK(&ctx, capy_html_parse(html, pos, &g_dom) == CAPY_DOM_OK);
      capy_style_sheet_init(&g_sheet, 1000u, 600u, 0);
      CAPY_TEST_CHECK(&ctx, capy_style_parse(&g_sheet, p9css, strlen(p9css)) == 1);
      CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
      CAPY_TEST_CHECK(&ctx, capy_layout_px(&g_dom, &g_tree, "https://t9.local/",
                                           1000, 600, mock_measure, NULL, &g_dl) == 0);
      {
        size_t gc12 = capy_dom_find_by_id(&g_dom, "gc12", 4u);
        size_t fx64 = capy_dom_find_by_id(&g_dom, "fx64", 4u);
        size_t hin = capy_dom_find_by_id(&g_dom, "hin", 3u);
        int saw_gc12 = 0, saw_fx64 = 0, gc12_x = 0, gc0_x = 0, hin_x = 0, hin_y = 0, z9_x = 0, z9_y = 0;
        size_t gc0 = capy_dom_find_by_id(&g_dom, "gc0", 3u);
        stk_n = capy_dom_find_by_id(&g_dom, "stk", 3u);
        z9_n = capy_dom_find_by_id(&g_dom, "hi", 2u);
        for (size_t i = 0u; i < g_dl.node_count; ++i) {
          const struct capy_dl_px_node *n = &g_dl.nodes[i];
          if (n->dom_node == gc0 && !gc0_x) gc0_x = n->x;
          if (n->dom_node == gc12) { saw_gc12 = 1; gc12_x = n->x; }
          if (n->dom_node == fx64) saw_fx64 = 1;
          if (n->dom_node == hin) { hin_x = n->x; hin_y = n->y; }
          if (n->dom_node == z9_n) { z9_x = n->x; z9_y = n->y; }
        }
        CAPY_TEST_CHECK(&ctx, saw_gc12 && gc12_x > gc0_x + 500);
        CAPY_TEST_CHECK(&ctx, saw_fx64);
        /* Sticky element stays pinned at top=8px when scrolled past it. */
        CAPY_TEST_CHECK(&ctx, capy_dl_px_hit_test(&g_dl, 400, 100, 12) == stk_n);
        {
          size_t ht = capy_dl_px_hit_test(&g_dl, 400, 10, 12);
          CAPY_TEST_CHECK(&ctx, ht == stk_n || (ht != CAPY_DOM_NONE && g_dom.nodes[ht].parent == stk_n));
        }
        /* Nested clip blocks hits outside the inner 60x40 clip box. */
        CAPY_TEST_CHECK(&ctx, capy_dl_px_hit_test(&g_dl, 0, hin_x + 70, hin_y + 10) != hin);
        /* Overlapping z-index=9 wins over z-index=1. */
        CAPY_TEST_CHECK(&ctx, capy_dl_px_hit_test(&g_dl, 0, z9_x + 10, z9_y + 10) == z9_n);
      }
      free(html);
    }
  }
  {
    /* P09: flex pill with per-word rounding never spuriously wraps onto 2 lines. */
    const char *pill_html =
        "<div class='hero'><div class='row'><svg width='40' height='40'></svg>"
        "<div><h1>Title</h1><p>Subtitle text here</p></div></div>"
        "<span class='pill' id='p'>9/9 JS OK</span></div>";
    const char *pill_css =
        ".hero{display:flex;justify-content:space-between;align-items:center;padding:14px 18px;}"
        ".row{display:flex;gap:10px;align-items:center;}"
        ".pill{padding:6px 14px;font-size:12px;font-weight:bold;}";
    size_t pill_n, text_nodes = 0u;
    int32_t first_y = -1;
    int same_y = 1;
    CAPY_TEST_CHECK(&ctx, capy_html_parse_mode(pill_html, strlen(pill_html), &g_dom, 1) == CAPY_DOM_OK);
    capy_style_sheet_init(&g_sheet, 820u, 500u, 0);
    CAPY_TEST_CHECK(&ctx, capy_style_parse(&g_sheet, pill_css, strlen(pill_css)) == 1);
    CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
    CAPY_TEST_CHECK(&ctx, capy_layout_px(&g_dom, &g_tree, "https://pill.local/",
                                         820, 500, rounding_measure, NULL, &g_dl) == 0);
    pill_n = capy_dom_find_by_id(&g_dom, "p", 1u);
    for (size_t i = 0u; i < g_dl.node_count; ++i) {
      const struct capy_dl_px_node *n = &g_dl.nodes[i];
      if (n->kind == CAPY_DL_PX_TEXT && n->dom_node < g_dom.node_count &&
          g_dom.nodes[n->dom_node].parent == pill_n) {
        if (first_y < 0) first_y = n->y;
        else if (n->y != first_y) same_y = 0;
        text_nodes++;
      }
    }
    CAPY_TEST_CHECK(&ctx, text_nodes >= 1u && same_y == 1);
  }
  {
    /* Wave 6: grid row equalization (stretch/center/end), border-radius:50%,
     * flex pill nowrap + rgba, table-layout:auto, float:right nav, pos:abs
     * inside pos:rel, and background-image metadata in capy_dl_px_node. */
    const char *w6_html =
        "<div class='nav' id='nav'>"
        "<a class='btn' id='btn' href='/login'>Sign in</a>"
        "<a class='nlnk' id='nlnk' href='/img'>Images</a>"
        "</div>"
        "<div class='hero2'>"
        "<div><h1>Parity Dashboard</h1><p>Full rendering comparison suite</p></div>"
        "<span class='wpill' id='wpill'><span class='dot' id='dot'></span>"
        "<span>OK &middot; JS 540 KiB</span></span>"
        "</div>"
        "<div class='grid2'>"
        "<div class='card' id='c1'><p>Line 1</p><p>Line 2</p><p>Line 3</p><p>Line 4</p></div>"
        "<div class='card' id='c2'><p>Short</p></div>"
        "<div class='card cc' id='c3'><p id='c3t'>Mid</p></div>"
        "<div class='card ce' id='c4'><p id='c4t'>Bot</p></div>"
        "</div>"
        "<table class='tbl' style='width:420px'><thead><tr>"
        "<th id='th0'>ID</th><th id='th1'>Status</th><th id='th2'>Note</th>"
        "</tr></thead><tbody><tr>"
        "<td>1</td><td id='td1'>OK:C-&gt;M leak=undefined</td><td>ok</td>"
        "</tr></tbody></table>"
        "<div class='sbox' id='sbox'><input id='sinp' style='width:300px;height:34px'>"
        "<a class='adv' id='adv' href='/adv'>Advanced</a></div>"
        "<div class='bgi' id='bgi'>bg</div>";
    const char *w6_css =
        ".nav{width:600px;text-align:right;height:36px;}"
        ".btn{float:right;white-space:nowrap;min-width:96px;padding:9px 23px;background:#1a73e8;color:#fff;margin-left:8px;}"
        ".nlnk{margin-right:8px;white-space:nowrap;}"
        ".hero2{display:flex;justify-content:space-between;align-items:center;width:640px;padding:12px;}"
        ".wpill{display:flex;align-items:center;gap:6px;flex-shrink:0;white-space:nowrap;"
        "padding:6px 10px;background:rgba(16,185,129,0.16);border-radius:999px;}"
        ".dot{display:inline-block;width:12px;height:12px;border-radius:50%;background:#10b981;}"
        ".grid2{display:grid;grid-template-columns:1fr 1fr 1fr 1fr;gap:12px;width:640px;align-items:stretch;}"
        ".card{background:#111827;padding:8px;border:1px solid #334155;}"
        ".cc{align-self:center;}"
        ".ce{align-self:end;}"
        ".tbl th,.tbl td{border:1px solid #334155;padding:4px;}"
        ".sbox{position:relative;width:400px;height:36px;}"
        ".adv{position:absolute;left:410px;top:6px;white-space:nowrap;}"
        ".bgi{width:120px;height:60px;background-image:url('/bg.png');background-size:cover;}";
    const struct capy_dl_px_node *n1, *n2, *n3, *n4, *dot_n, *btn_n, *nlnk_n;
    const struct capy_dl_px_node *sinp_n, *adv_n, *bgi_n, *th0_n, *th1_n, *th2_n;
    size_t wpill_id, td1_id, bgi_id;
    int32_t pill_y = -1, pill_same = 1, td1_y = -1, td1_same = 1;
    size_t pill_tx = 0u, td1_tx = 0u;
    CAPY_TEST_CHECK(&ctx, capy_html_parse_mode(w6_html, strlen(w6_html), &g_dom, 1) == CAPY_DOM_OK);
    capy_style_sheet_init(&g_sheet, 820u, 600u, 0);
    CAPY_TEST_CHECK(&ctx, capy_style_parse(&g_sheet, w6_css, strlen(w6_css)) == 1);
    CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
    CAPY_TEST_CHECK(&ctx, capy_layout_px(&g_dom, &g_tree, "https://w6.local/",
                                         820, 600, mock_measure, NULL, &g_dl) == 0);
    n1 = box("#c1"); n2 = box("#c2"); n3 = box("#c3"); n4 = box("#c4");
    CAPY_TEST_CHECK(&ctx, n1 && n2 && n1->h == n2->h && n1->h > 40);
    CAPY_TEST_CHECK(&ctx, n1 && n3 && n4 && n3->y > n1->y && n4->y > n3->y);
    dot_n = box("#dot");
    CAPY_TEST_CHECK(&ctx, dot_n && dot_n->w == 12 && dot_n->h == 12 && dot_n->radius == 6);
    btn_n = box("#btn"); nlnk_n = box("#nlnk");
    CAPY_TEST_CHECK(&ctx, btn_n && nlnk_n && nlnk_n->x + nlnk_n->w <= btn_n->x);
    CAPY_TEST_CHECK(&ctx, btn_n && btn_n->x + btn_n->w <= 600);
    sinp_n = box("#sinp"); adv_n = box("#adv");
    CAPY_TEST_CHECK(&ctx, sinp_n && adv_n && adv_n->x >= sinp_n->x + sinp_n->w);
    th0_n = box("#th0"); th1_n = box("#th1"); th2_n = box("#th2");
    CAPY_TEST_CHECK(&ctx, th0_n && th1_n && th2_n && th1_n->w > th0_n->w && th1_n->w > th2_n->w);
    wpill_id = capy_dom_find_by_id(&g_dom, "wpill", 5u);
    td1_id = capy_dom_find_by_id(&g_dom, "td1", 3u);
    bgi_id = capy_dom_find_by_id(&g_dom, "bgi", 3u);
    bgi_n = NULL;
    for (size_t i = 0u; i < g_dl.node_count; ++i) {
      const struct capy_dl_px_node *n = &g_dl.nodes[i];
      if (n->dom_node == wpill_id && n->kind == CAPY_DL_PX_RECT)
        CAPY_TEST_CHECK(&ctx, ((n->color >> 24) & 0xFFu) > 0u && ((n->color >> 24) & 0xFFu) < 255u);
      if (n->kind == CAPY_DL_PX_TEXT && n->dom_node < g_dom.node_count) {
        size_t par = g_dom.nodes[n->dom_node].parent;
        if (par == wpill_id || (par < g_dom.node_count && g_dom.nodes[par].parent == wpill_id)) {
          if (pill_y < 0) pill_y = n->y;
          else if (n->y != pill_y) pill_same = 0;
          pill_tx++;
        }
        if (par == td1_id) {
          if (td1_y < 0) td1_y = n->y;
          else if (n->y != td1_y) td1_same = 0;
          td1_tx++;
        }
      }
      if (n->dom_node == bgi_id && n->kind == CAPY_DL_PX_RECT && n->bg_image_len > 0u)
        bgi_n = n;
    }
    CAPY_TEST_CHECK(&ctx, pill_tx >= 1u && pill_same == 1);
    CAPY_TEST_CHECK(&ctx, td1_tx >= 1u && td1_same == 1);
    CAPY_TEST_CHECK(&ctx, bgi_n != NULL && bgi_n->bg_image_size == 1u &&
                    strstr(g_dl.strings + bgi_n->bg_image_off, "/bg.png") != NULL);
    /* Wave 9b: <textarea rows> intrinsic height (rows=1, rows=4, default=72). */
    {
      const char *ta_html =
          "<textarea id='ta1' rows='1' style='width:100%;height:100%;'></textarea>"
          "<textarea id='ta4' rows='4'></textarea>"
          "<textarea id='tad'></textarea>";
      const struct capy_dl_px_node *t1, *t4, *td;
      CAPY_TEST_CHECK(&ctx, capy_html_parse_mode(ta_html, strlen(ta_html), &g_dom, 1) == CAPY_DOM_OK);
      capy_style_sheet_init(&g_sheet, 800u, 600u, 0);
      CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
      CAPY_TEST_CHECK(&ctx, capy_layout_px(&g_dom, &g_tree, "https://ta.local/",
                                           800, 600, mock_measure, NULL, &g_dl) == 0);
      t1 = box("#ta1"); t4 = box("#ta4"); td = box("#tad");
      CAPY_TEST_CHECK(&ctx, t1 && t1->h == 34);
      CAPY_TEST_CHECK(&ctx, t4 && t4->h >= 72 && t4->h <= 120);
      CAPY_TEST_CHECK(&ctx, td && td->h == 72);
    }
    /* Wave 12: margin 2/3/4-value auto centering w/ max-width + flex space-between single-line heading. */
    {
      const char *w12_html =
          "<body style='margin:0'>"
          "<div id='m2' style='max-width:600px;margin:28px auto;height:20px;background:#111'></div>"
          "<div id='m3' style='max-width:400px;margin:10px auto 20px;height:20px;background:#222'></div>"
          "<div id='m4' style='max-width:500px;margin:8px auto 12px auto;height:20px;background:#333'></div>"
          "<div id='ml' style='max-width:200px;margin:0 0 0 auto;height:20px;background:#444'></div>"
          "<div id='tb' style='display:flex;justify-content:space-between;align-items:center;padding:8px 12px'>"
          "<h1 id='th' style='margin:0;font-size:18px'>E02 Parity - acao | <span dir='rtl'>مرحبا بالعالم</span> | 日本語テスト</h1>"
          "<span id='tp' style='padding:3px 10px;background:#115e59'>OK 540 KiB</span></div></body>";
      size_t th_id, i2, h_tx = 0u;
      int32_t h_y = -1;
      int h_same = 1;
      const struct capy_dl_px_node *m2, *m3, *m4, *ml, *tp;
      CAPY_TEST_CHECK(&ctx, capy_html_parse_mode(w12_html, strlen(w12_html), &g_dom, 1) == CAPY_DOM_OK);
      capy_style_sheet_init(&g_sheet, 1280u, 720u, 0);
      CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
      CAPY_TEST_CHECK(&ctx, capy_layout_px(&g_dom, &g_tree, "https://w12.local/",
                                           1280, 720, mock_measure, NULL, &g_dl) == 0);
      m2 = box("#m2"); m3 = box("#m3"); m4 = box("#m4"); ml = box("#ml"); tp = box("#tp");
      CAPY_TEST_CHECK(&ctx, m2 && m2->x == 340 && m2->w == 600);
      CAPY_TEST_CHECK(&ctx, m3 && m3->x == 440 && m3->w == 400);
      CAPY_TEST_CHECK(&ctx, m4 && m4->x == 390 && m4->w == 500);
      CAPY_TEST_CHECK(&ctx, ml && ml->x == 1080 && ml->w == 200);
      CAPY_TEST_CHECK(&ctx, tp && tp->x > 900);
      th_id = capy_style_query_one(&g_dom, g_dom.root, "#th", 3u);
      for (i2 = 0u; i2 < g_dl.node_count; ++i2) {
        const struct capy_dl_px_node *n = &g_dl.nodes[i2];
        if (n->kind == CAPY_DL_PX_TEXT && n->dom_node < g_dom.node_count) {
          size_t par = g_dom.nodes[n->dom_node].parent;
          if (par == th_id || (par < g_dom.node_count && g_dom.nodes[par].parent == th_id)) {
            if (h_y < 0) h_y = n->y;
            else if (n->y != h_y) h_same = 0;
            h_tx++;
          }
        }
      }
      CAPY_TEST_CHECK(&ctx, h_tx >= 2u && h_same == 1);
    }
    /* Wave 13: download.html card y==18 + CSS Grid equal-height row stretch (auto vs explicit height). */
    {
      const char *dl_css =
          "body{margin:0;padding:18px;background:#f8fafc}"
          ".card{max-width:960px;margin:0 auto;padding:16px;border:1px solid #cbd5e1;background:#fff}"
          ".g{display:grid;grid-template-columns:1fr 1fr 1fr;gap:8px}"
          ".ga{background:#eee}.gb{background:#ddd;height:30px}";
      const char *dl_html =
          "<!doctype html><html><head><title>E06</title></head><body><div class='card' id='dc'>"
          "<div class='g'><div class='ga' id='g1'>Line1<br>Line2<br>Line3</div>"
          "<div class='ga' id='g2'>Short</div><div class='gb' id='g3'>Fixed</div></div>"
          "</div></body></html>";
      const struct capy_dl_px_node *dc, *g1, *g2, *g3;
      CAPY_TEST_CHECK(&ctx, capy_html_parse_mode(dl_html, strlen(dl_html), &g_dom, 1) == CAPY_DOM_OK);
      capy_style_sheet_init(&g_sheet, 1280u, 720u, 0);
      CAPY_TEST_CHECK(&ctx, capy_style_parse(&g_sheet, dl_css, strlen(dl_css)) > 0);
      CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
      CAPY_TEST_CHECK(&ctx, capy_layout_px(&g_dom, &g_tree, "https://w13.local/",
                                           1280, 720, mock_measure, NULL, &g_dl) == 0);
      dc = box("#dc"); g1 = box("#g1"); g2 = box("#g2"); g3 = box("#g3");
      CAPY_TEST_CHECK(&ctx, dc && dc->y == 18 && dc->x == 143);
      CAPY_TEST_CHECK(&ctx, g1 && g2 && g1->h > 30 && g2->h == g1->h);
      CAPY_TEST_CHECK(&ctx, g3 && g3->h == 30);
    }
    /* Wave 14: parity.html .row2 + .card (border:2px; padding:8px; box-sizing:border-box) equal-height stretch. */
    {
      const char *p_css =
          "*{box-sizing:border-box}body{margin:0;font-size:12px}"
          ".row2{display:grid;grid-template-columns:1fr 1fr;gap:8px;margin-bottom:8px}"
          ".card{background:#fff;border:2px solid #cbd5e1;border-radius:8px;padding:8px}";
      const char *p_html =
          "<!doctype html><html><head><title>Row2</title></head><body>"
          "<div class='row2'>"
          "<div class='card' id='lc'><p>A</p><p>B</p><p>C</p><p>D</p><p>E</p></div>"
          "<div class='card' id='rc'><p>Short</p></div>"
          "</div></body></html>";
      const struct capy_dl_px_node *lc, *rc;
      CAPY_TEST_CHECK(&ctx, capy_html_parse_mode(p_html, strlen(p_html), &g_dom, 1) == CAPY_DOM_OK);
      capy_style_sheet_init(&g_sheet, 1280u, 720u, 0);
      CAPY_TEST_CHECK(&ctx, capy_style_parse(&g_sheet, p_css, strlen(p_css)) > 0);
      CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
      CAPY_TEST_CHECK(&ctx, capy_layout_px(&g_dom, &g_tree, "https://w14.local/",
                                           1280, 720, mock_measure, NULL, &g_dl) == 0);
      lc = box("#lc"); rc = box("#rc");
      CAPY_TEST_CHECK(&ctx, lc && rc && lc->y == rc->y && lc->h == rc->h && lc->h > 80);
    }
    /* Wave 15: inline <span> pill with background/border-radius/padding inside non-flex div. */
    {
      const char *ip_css =
          "body{margin:0;font-size:12px}"
          ".bar{display:flex;justify-content:space-between;align-items:center;padding:8px 12px;background:#0f766e}"
          ".pill{background:#115e59;color:#fff;border-radius:999px;padding:3px 10px}";
      const char *ip_html =
          "<!doctype html><html><head><title>Pill</title></head><body>"
          "<div class='bar'><h1>Title</h1><div><span class='pill' id='ip'>OK</span></div></div>"
          "</body></html>";
      const struct capy_dl_px_node *ip;
      CAPY_TEST_CHECK(&ctx, capy_html_parse_mode(ip_html, strlen(ip_html), &g_dom, 1) == CAPY_DOM_OK);
      capy_style_sheet_init(&g_sheet, 1280u, 720u, 0);
      CAPY_TEST_CHECK(&ctx, capy_style_parse(&g_sheet, ip_css, strlen(ip_css)) > 0);
      CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
      CAPY_TEST_CHECK(&ctx, capy_layout_px(&g_dom, &g_tree, "https://w15.local/",
                                           1280, 720, mock_measure, NULL, &g_dl) == 0);
      ip = box("#ip");
      CAPY_TEST_CHECK(&ctx, ip && ip->color == 0xFF115E59u && ip->radius == 999 && ip->w >= 28 && ip->h >= 18);
    }
    /* Wave 16: `color: inherit` overrides UA blue on <a> + inline-block dot centered w/ pill. */
    {
      const char *w16_css =
          "body{margin:0;font-size:12px}"
          ".scopes{color:rgba(255,255,255,.8);background:#555}"
          ".scopes .scope a{color:inherit;text-decoration:none}"
          ".bar{display:flex;justify-content:space-between;align-items:center;padding:8px 12px;background:#0f766e}"
          ".dot{display:inline-block;width:12px;height:12px;border-radius:50%;background:#14b8a6}"
          ".pill{background:#115e59;color:#fff;border-radius:999px;padding:3px 10px}";
      const char *w16_html =
          "<!doctype html><html><body>"
          "<ul class='scopes'><li class='scope'><a href='/i' id='nav-a'>Images</a></li></ul>"
          "<div class='bar'><h1>T</h1><div><span class='dot' id='dot'></span> <span class='pill' id='p16'>OK</span></div></div>"
          "</body></html>";
      const struct capy_dl_px_node *dot, *p16;
      size_t aid;
      CAPY_TEST_CHECK(&ctx, capy_html_parse_mode(w16_html, strlen(w16_html), &g_dom, 1) == CAPY_DOM_OK);
      capy_style_sheet_init(&g_sheet, 1280u, 720u, 0);
      CAPY_TEST_CHECK(&ctx, capy_style_parse(&g_sheet, w16_css, strlen(w16_css)) > 0);
      CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
      aid = capy_dom_find_by_id(&g_dom, "nav-a", 5u);
      CAPY_TEST_CHECK(&ctx, aid != CAPY_DOM_NONE && g_tree.styles[aid].color == 0xCCFFFFFFu);
      CAPY_TEST_CHECK(&ctx, capy_layout_px(&g_dom, &g_tree, "https://w16.local/",
                                           1280, 720, mock_measure, NULL, &g_dl) == 0);
      dot = box("#dot"); p16 = box("#p16");
      CAPY_TEST_CHECK(&ctx, dot && p16 && (dot->y + dot->h / 2) == (p16->y + p16->h / 2));
    }
    /* Wave 16b: inline-block button shifts both pill rect AND descendant text by same dy. */
    {
      const char *ib_css =
          "body{margin:0;font-size:14px}"
          ".hdr{padding:4px 8px}"
          ".tall{display:inline-block;width:24px;height:48px;background:#333}"
          ".btn{display:inline-block;padding:6px 14px;background:#1a73e8;color:#fff;border-radius:4px}";
      const char *ib_html =
          "<!doctype html><html><body>"
          "<div class='hdr'><span class='tall' id='tall'></span> "
          "<a href='#login' class='btn' id='gbtn'>Fazer login</a></div>"
          "</body></html>";
      const struct capy_dl_px_node *tall, *gbtn, *gtxt = NULL;
      size_t k, bid;
      CAPY_TEST_CHECK(&ctx, capy_html_parse_mode(ib_html, strlen(ib_html), &g_dom, 1) == CAPY_DOM_OK);
      capy_style_sheet_init(&g_sheet, 1280u, 720u, 0);
      CAPY_TEST_CHECK(&ctx, capy_style_parse(&g_sheet, ib_css, strlen(ib_css)) > 0);
      CAPY_TEST_CHECK(&ctx, capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0);
      CAPY_TEST_CHECK(&ctx, capy_layout_px(&g_dom, &g_tree, "https://w16b.local/",
                                           1280, 720, mock_measure, NULL, &g_dl) == 0);
      tall = box("#tall"); gbtn = box("#gbtn");
      bid = capy_dom_find_by_id(&g_dom, "gbtn", 4u);
      for (k = 0u; k < g_dl.node_count; ++k) {
        const struct capy_dl_px_node *n = &g_dl.nodes[k];
        if (n->kind == CAPY_DL_PX_TEXT &&
            (n->dom_node == bid ||
             (n->dom_node < g_dom.node_count && g_dom.nodes[n->dom_node].parent == bid))) {
          gtxt = n;
          break;
        }
      }
      CAPY_TEST_CHECK(&ctx, tall && gbtn && gtxt);
      if (tall && gbtn && gtxt) {
        /* Pill rect centered against taller sibling, AND text sits inside pill with exact 6px top pad. */
        CAPY_TEST_CHECK(&ctx, (gbtn->y + gbtn->h / 2) == (tall->y + tall->h / 2));
        CAPY_TEST_CHECK(&ctx, (gtxt->y - gbtn->y) == 6);
        CAPY_TEST_CHECK(&ctx, gtxt->y >= gbtn->y && (gtxt->y + gtxt->h) <= (gbtn->y + gbtn->h));
      }
    }
  }
  return capy_test_report(&ctx, "style_px");
}
