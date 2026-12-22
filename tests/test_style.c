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
  return capy_test_report(&ctx, "style_px");
}
