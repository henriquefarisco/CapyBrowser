/*
 * tests/test_p08_p09_css3.c — P08/P09 CSS3 parity tests:
 * cycle-safe @import, bounded :has(), ::before/::after generated content in
 * style & display-list, @keyframes monotonic-clock sampling (+ reduce_motion),
 * transform/filter metadata in capy_dl_px_node & hit-test, and
 * overflow:hidden with auto/explicit height.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "css_style.h"
#include "dom.h"
#include "layout_px.h"

static struct capy_dom_doc g_dom;
static struct capy_style_sheet g_sheet;
static struct capy_style_tree g_tree;
static struct capy_dl_px g_dl;
static int g_failures = 0;

#define CHECK(cond, msg)                                                      \
  do {                                                                        \
    if (!(cond)) {                                                            \
      fprintf(stderr, "FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__);       \
      g_failures++;                                                           \
    }                                                                         \
  } while (0)

struct imp_ctx {
  int a_calls;
  int b_calls;
  int dark_calls;
};

static int mock_import(void *ctx, const char *url, size_t ulen,
                       const char **out_css, size_t *out_len) {
  struct imp_ctx *ic = (struct imp_ctx *)ctx;
  static const char a_css[] = "@import 'b.css'; @import 'a.css'; .impA { color: #112233; }";
  static const char b_css[] = "@import 'a.css'; .impB { color: #445566; }";
  static const char dark_css[] = ".dk { background-color: #010203; }";
  (void)ulen;
  if (strcmp(url, "https://css.local/dir/a.css") == 0) {
    ic->a_calls++;
    *out_css = a_css; *out_len = sizeof(a_css) - 1u;
    return 0;
  }
  if (strcmp(url, "https://css.local/dir/b.css") == 0) {
    ic->b_calls++;
    *out_css = b_css; *out_len = sizeof(b_css) - 1u;
    return 0;
  }
  if (strcmp(url, "https://css.local/dir/dark.css") == 0) {
    ic->dark_calls++;
    *out_css = dark_css; *out_len = sizeof(dark_css) - 1u;
    return 0;
  }
  return -1;
}

static uint32_t mock_measure(const char *s, size_t len, uint32_t fs, int bold, void *ctx) {
  (void)s; (void)bold; (void)ctx;
  return (uint32_t)(len * (fs ? fs / 2u : 7u));
}

int main(void) {
  /* 1. Cycle-safe @import + relative URL + media-gated import. */
  {
    struct imp_ctx ic = {0, 0, 0};
    const char *root_css =
        "@import url(\"a.css\");"
        "@import \"dark.css\" (prefers-color-scheme: dark);";
    const char *html = "<div id='a' class='impA'>A</div><div id='b' class='impB'>B</div>"
                       "<div id='d' class='dk'>D</div>";
    CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "parse html");
    capy_style_sheet_init(&g_sheet, 1280u, 720u, 0);
    CHECK(capy_style_parse_ex(&g_sheet, root_css, strlen(root_css),
                              "https://css.local/dir/index.css",
                              mock_import, &ic) == 1, "parse import light");
    CHECK(ic.a_calls == 1 && ic.b_calls == 1 && ic.dark_calls == 0,
          "mutual cycle stopped, single fetch, light skips dark @import");
    CHECK(capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0, "compute import");
    CHECK(g_tree.styles[capy_dom_find_by_id(&g_dom, "a", 1u)].color == 0xFF112233u,
          ".impA applied");
    CHECK(g_tree.styles[capy_dom_find_by_id(&g_dom, "b", 1u)].color == 0xFF445566u,
          ".impB applied");
    CHECK(g_tree.styles[capy_dom_find_by_id(&g_dom, "d", 1u)].bg_color == 0u,
          ".dk skipped in light mode");

    capy_style_sheet_init(&g_sheet, 1280u, 720u, 1);
    ic = (struct imp_ctx){0, 0, 0};
    CHECK(capy_style_parse_ex(&g_sheet, root_css, strlen(root_css),
                              "https://css.local/dir/index.css",
                              mock_import, &ic) == 1, "parse import dark");
    CHECK(ic.dark_calls == 1, "dark @import loaded in dark mode");
  }

  /* 2. Bounded :has() selector (descendant, >, +, ~, list). */
  {
    const char *html =
        "<div id='c1' class='card'><span class='badge'>NEW</span></div>"
        "<div id='c2' class='card'><p>Plain</p></div>"
        "<h2 id='h'>T</h2><p id='after' class='lead'>L</p>";
    CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "parse has");
    CHECK(capy_style_query_one(&g_dom, g_dom.root, ".card:has(.badge)", 17u) ==
              capy_dom_find_by_id(&g_dom, "c1", 2u),
          ":has(descendant) matches c1");
    CHECK(capy_style_query_one(&g_dom, g_dom.root, ".card:has(> span)", 17u) ==
              capy_dom_find_by_id(&g_dom, "c1", 2u),
          ":has(> child) matches c1");
    CHECK(capy_style_query_one(&g_dom, g_dom.root, "h2:has(+ .lead)", 15u) ==
              capy_dom_find_by_id(&g_dom, "h", 1u),
          ":has(+ sibling) matches h2");
    CHECK(capy_style_query_one(&g_dom, g_dom.root, "div:has(.nope)", 14u) == CAPY_DOM_NONE,
          ":has(missing) returns none");
  }

  /* 3. ::before / ::after generated content in layout / display-list. */
  {
    const char *html = "<div id='tag' data-k='OK'>Body</div>";
    const char *css =
        "#tag { color: #000000; }"
        "#tag::before { content: \"[\"; color: #ff0000; }"
        "#tag::after { content: attr(data-k) \"]\"; color: #0000ff; }";
    size_t tag_n;
    int saw_pre = 0, saw_body = 0, saw_post = 0, order_ok = 0;
    CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "parse pseudo");
    capy_style_sheet_init(&g_sheet, 800u, 600u, 0);
    CHECK(capy_style_parse(&g_sheet, css, strlen(css)) == 1, "parse pseudo css");
    CHECK(capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0, "compute pseudo");
    tag_n = capy_dom_find_by_id(&g_dom, "tag", 3u);
    CHECK(g_tree.styles[tag_n].color == 0xFF000000u, "::before color does not leak onto host");
    CHECK(capy_style_find_pseudo(&g_tree, tag_n, 0) != NULL, "has ::before");
    CHECK(capy_style_find_pseudo(&g_tree, tag_n, 1) != NULL, "has ::after");
    CHECK(capy_layout_px(&g_dom, &g_tree, "https://p.local/", 800, 600,
                         mock_measure, NULL, &g_dl) == 0, "layout pseudo");
    for (size_t i = 0u; i < g_dl.node_count; ++i) {
      const struct capy_dl_px_node *n = &g_dl.nodes[i];
      if (n->kind == CAPY_DL_PX_TEXT) {
        if (n->text_len == 1u && g_dl.strings[n->text_off] == '[') saw_pre = 1;
        else if (n->text_len == 4u && memcmp(g_dl.strings + n->text_off, "Body", 4u) == 0) {
          if (saw_pre) saw_body = 1;
        } else if (n->text_len == 3u && memcmp(g_dl.strings + n->text_off, "OK]", 3u) == 0) {
          if (saw_body) order_ok = 1;
          saw_post = 1;
        }
      }
    }
    CHECK(saw_pre && saw_body && saw_post && order_ok, "::before, body, ::after emitted in order");
  }

  /* 4. @keyframes monotonic clock sampling + transform/filter metadata + hit-test. */
  {
    const char *html = "<div id='anim' style='width:100px;height:40px;'>Box</div>";
    const char *css =
        "@keyframes slide {"
        "  from { opacity: 0; transform: translateX(0px) scale(1); filter: blur(0px); }"
        "  to   { opacity: 1; transform: translateX(100px) scale(2); filter: blur(10px); }"
        "}"
        "#anim { animation: slide 1000ms linear 0ms infinite; background-color: #102030; }";
    size_t anim_n;
    struct capy_style_computed st_mid, st_rm;
    int saw_tx = 0, saw_blur = 0;
    CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "parse anim");
    capy_style_sheet_init(&g_sheet, 800u, 600u, 0);
    CHECK(capy_style_parse(&g_sheet, css, strlen(css)) == 1, "parse anim css");
    CHECK(capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0, "compute anim");
    anim_n = capy_dom_find_by_id(&g_dom, "anim", 4u);
    st_mid = g_tree.styles[anim_n];
    CHECK(capy_style_sample_animation(&g_sheet, &st_mid, 500u, 0) == 1, "sample @500ms");
    CHECK(st_mid.opacity >= 120u && st_mid.opacity <= 135u, "mid opacity ~0.5");
    CHECK(st_mid.has_transform && st_mid.tx_px == 50 && st_mid.scale_x_pct == 150,
          "mid transform tx=50 scale=150%");
    CHECK(st_mid.has_filter && st_mid.filter_blur_px == 5u, "mid filter blur=5px");

    st_rm = g_tree.styles[anim_n];
    CHECK(capy_style_sample_animation(&g_sheet, &st_rm, 100u, 1) == 1, "sample reduce_motion");
    CHECK(st_rm.opacity == 255u && st_rm.tx_px == 100, "reduce_motion snaps to final stop");

    CHECK(capy_style_sample_tree(&g_sheet, &g_tree, 500u, 0) == 1, "sample tree");
    CHECK(capy_layout_px(&g_dom, &g_tree, "https://a.local/", 800, 600,
                         mock_measure, NULL, &g_dl) == 0, "layout anim");
    for (size_t i = 0u; i < g_dl.node_count; ++i) {
      const struct capy_dl_px_node *n = &g_dl.nodes[i];
      if (n->dom_node == anim_n && n->kind == CAPY_DL_PX_RECT) {
        if (n->has_transform && n->tx_px == 50 && n->scale_x_pct == 150) saw_tx = 1;
        if (n->has_filter && n->filter_blur_px == 5u) saw_blur = 1;
      }
    }
    CHECK(saw_tx && saw_blur, "transform & filter metadata propagated to capy_dl_px_node");
    CHECK(capy_dl_px_hit_test(&g_dl, 0, 75, 20) == anim_n,
          "hit-test reflects translateX(50px)");
  }

  /* 5. overflow:hidden with height:auto clips wide child while auto-sizing height. */
  {
    const char *html =
        "<div id='box' style='overflow:hidden;width:100px;height:auto;background:#eeeeee;'>"
        "  <div id='wide' style='width:300px;height:40px;background:#ff0000;'>W</div>"
        "</div>"
        "<div id='fixed' style='overflow:hidden;width:100px;height:30px;background:#dddddd;'>"
        "  <div id='tall' style='width:80px;height:120px;background:#00ff00;'>T</div>"
        "</div>";
    size_t wide_n, box_n, fixed_n;
    int wide_clipped = 0, box_h = 0, fixed_h = 0;
    CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "parse ovf");
    capy_style_sheet_init(&g_sheet, 800u, 600u, 0);
    CHECK(capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0, "compute ovf");
    CHECK(capy_layout_px(&g_dom, &g_tree, "https://o.local/", 800, 600,
                         mock_measure, NULL, &g_dl) == 0, "layout ovf");
    box_n = capy_dom_find_by_id(&g_dom, "box", 3u);
    wide_n = capy_dom_find_by_id(&g_dom, "wide", 4u);
    fixed_n = capy_dom_find_by_id(&g_dom, "fixed", 5u);
    for (size_t i = 0u; i < g_dl.node_count; ++i) {
      const struct capy_dl_px_node *n = &g_dl.nodes[i];
      if (n->dom_node == box_n && n->kind == CAPY_DL_PX_RECT) box_h = n->h;
      if (n->dom_node == fixed_n && n->kind == CAPY_DL_PX_RECT) fixed_h = n->h;
      if (n->dom_node == wide_n && n->kind == CAPY_DL_PX_RECT &&
          n->has_clip && n->clip_w == 100 && n->clip_h == 40) {
        wide_clipped = 1;
      }
    }
    CHECK(box_h == 40 && wide_clipped, "overflow:hidden height:auto clips x=100,h=40");
    CHECK(fixed_h == 30, "overflow:hidden height:30px clamps box height to 30px");
  }

  /* 6. Wave 8b: pre-wrap wrapping, hidden input flex width, transparent/none border. */
  {
    const char *html =
        "<pre id='pw' style='width:80px;white-space:pre-wrap;'>uiCookie=true</pre>"
        "<pre id='pr' style='width:80px;white-space:pre;'>uiCookie=true</pre>"
        "<form id='fm' style='display:flex;width:300px;'>"
        "  <input id='q' type='search' style='width:100%;height:100%;border:1px solid transparent;' placeholder='Pesquisar na Web'>"
        "  <input id='go' type='submit' value='Go' hidden='hidden'>"
        "</form>"
        "<button id='btn' style='border:none;'>Pesquisa</button>"
        "<div id='lsbb' style='border:solid 1px;border-color:#d2d2d2 #70757a #70757a #d2d2d2;width:40px;height:20px;'></div>";
    size_t pw_n, pr_n, q_n, go_n, btn_n, lsbb_n;
    int pw_lines = 0, pr_lines = 0, q_w = 0, q_h = 0, go_seen = 0;
    uint32_t q_bc = 1u, btn_bc = 1u, lsbb_bc = 0u;
    CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "parse w8b");
    capy_style_sheet_init(&g_sheet, 800u, 600u, 0);
    CHECK(capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0, "compute w8b");
    pw_n = capy_dom_find_by_id(&g_dom, "pw", 2u);
    pr_n = capy_dom_find_by_id(&g_dom, "pr", 2u);
    q_n = capy_dom_find_by_id(&g_dom, "q", 1u);
    go_n = capy_dom_find_by_id(&g_dom, "go", 2u);
    btn_n = capy_dom_find_by_id(&g_dom, "btn", 3u);
    lsbb_n = capy_dom_find_by_id(&g_dom, "lsbb", 4u);
    CHECK(g_tree.styles[pw_n].white_space_wrap == 1 && g_tree.styles[pr_n].white_space_wrap == 0,
          "white_space_wrap set only for pre-wrap");
    CHECK(g_tree.styles[go_n].display == CAPY_DISP_NONE, "hidden attr sets display:none");
    CHECK(capy_layout_px(&g_dom, &g_tree, "https://w.local/", 800, 600,
                         mock_measure, NULL, &g_dl) == 0, "layout w8b");
    for (size_t i = 0u; i < g_dl.node_count; ++i) {
      const struct capy_dl_px_node *n = &g_dl.nodes[i];
      if (n->kind == CAPY_DL_PX_TEXT && g_dom.nodes[n->dom_node].parent == pw_n) pw_lines++;
      if (n->kind == CAPY_DL_PX_TEXT && g_dom.nodes[n->dom_node].parent == pr_n) pr_lines++;
      if (n->dom_node == q_n && n->kind == CAPY_DL_PX_INPUT) { q_w = n->w; q_h = n->h; q_bc = n->border_color; }
      if (n->dom_node == go_n) go_seen = 1;
      if (n->dom_node == btn_n && n->kind == CAPY_DL_PX_BUTTON) btn_bc = n->border_color;
      if (n->dom_node == lsbb_n && n->kind == CAPY_DL_PX_RECT) lsbb_bc = n->border_color;
    }
    CHECK(pw_lines >= 2 && pr_lines == 1, "pre-wrap breaks long token while pre keeps 1 line");
    CHECK(q_w >= 280 && q_h == 34 && !go_seen, "search input full width, auto height on 100%, hidden sibling excluded");
    CHECK(q_bc == 0u && btn_bc == 0u && lsbb_bc == 0xFFD2D2D2u,
          "transparent/none borders stay 0 and multi-token border-color parses");
  }

  printf("[test_p08_p09_css3] failures=%d\n", g_failures);
  return g_failures ? 1 : 0;
}
