/*
 * tests/test_wave6_js_shadow.c — Wave 6 verification:
 *   1. Visual Shadow DOM + shadow <style> + <slot> light-DOM projection & fallback
 *   2. JSON.stringify() 3rd `space` argument (number, string, clamp, empty)
 *   3. Canvas2D DOM width/height getters + rgba() & CSS4 rgb(r g b / a%) blending
 *   4. CapyJS 2.0 tokbuf pre-tokenizer speedup benchmark vs raw lexer
 */
#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "capy_js2.h"
#include "capy_js2_eval_internal.h"
#include "capy_js2_tokbuf.h"
#include "css_style.h"
#include "dom.h"
#include "layout_px.h"

static struct capy_dom_doc g_dom;
static struct capy_style_sheet g_sheet;
static struct capy_style_tree g_tree;
static struct capy_dl_px g_dl;
static struct j2_vm g_vm;
static int g_failures = 0;

#define CHECK(cond, msg)                                                      \
  do {                                                                        \
    if (!(cond)) {                                                            \
      fprintf(stderr, "FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__);       \
      g_failures++;                                                           \
    }                                                                         \
  } while (0)

static void *h_alloc(void *ctx, size_t n) { (void)ctx; return calloc(1u, n ? n : 1u); }
static void h_free(void *ctx, void *p, size_t n) { (void)n; (void)ctx; free(p); }
static uint32_t mock_measure(const char *s, size_t len, uint32_t fs, int bold, void *ctx) {
  (void)s; (void)bold; (void)ctx;
  return (uint32_t)len * (fs >= 20u ? 10u : 7u);
}

static double now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static void test_shadow_dom_visual(void) {
  struct j2_hooks hk;
  const char *html =
      "<style>capy-badge{display:inline-block;}</style>"
      "<capy-badge id='b1'><span slot='label'>SlotProjectedOK</span></capy-badge>"
      "<capy-badge id='b2'></capy-badge>"
      "<script>"
      "class CapyBadge extends HTMLElement {"
      "  connectedCallback() {"
      "    const sr = this.attachShadow({ mode: 'open' });"
      "    sr.innerHTML = '<style>.pill{display:inline-block;background:#0f766e;color:#fff;padding:4px 10px;border-radius:999px;}</style>"
      "<span class=\"pill\">CE: <slot name=\"label\">default</slot></span>';"
      "  }"
      "}"
      "customElements.define('capy-badge', CapyBadge);"
      "</script>";
  int saw_teal = 0, saw_ce = 0, saw_proj = 0, saw_def = 0;
  int32_t teal_x = 0, teal_w = 0, ce_y = -1, proj_x = 0, proj_w = 0, proj_y = -2;
  size_t i;

  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free;
  CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "sh parse");
  CHECK(j2_init(&g_vm, &g_dom, "https://app.local/", &hk) == 0, "sh init");
  CHECK(j2_run_page_scripts(&g_vm) == 0, "sh run");
  CHECK(g_dom.shadow_count == 2u, "sh two shadow roots registered");
  /* Light DOM query must NOT leak shadow .pill elements. */
  CHECK(capy_dom_query_selector(&g_dom, ".pill", 5u) == CAPY_DOM_NONE ||
        g_dom.nodes[capy_dom_query_selector(&g_dom, ".pill", 5u)].parent != g_dom.root,
        "sh pill not in root");
  capy_style_sheet_init(&g_sheet, 800u, 600u, 0);
  CHECK(capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0, "sh style");
  CHECK(capy_layout_px(&g_dom, &g_tree, "https://app.local/", 800, 600,
                       mock_measure, NULL, &g_dl) == 0, "sh layout");
  for (i = 0u; i < g_dl.node_count; ++i) {
    const struct capy_dl_px_node *n = &g_dl.nodes[i];
    if (n->kind == CAPY_DL_PX_RECT && (n->color & 0x00FFFFFFu) == 0x000f766eu && !saw_teal) {
      saw_teal = 1; teal_x = n->x; teal_w = n->w;
    }
    if (n->kind == CAPY_DL_PX_TEXT) {
      const char *t = g_dl.strings + n->text_off;
      if (n->text_len >= 3u && memcmp(t, "CE:", 3u) == 0 && !saw_ce) {
        saw_ce = 1; ce_y = n->y;
      }
      if (n->text_len == 15u && memcmp(t, "SlotProjectedOK", 15u) == 0 && !saw_proj) {
        saw_proj = 1; proj_x = n->x; proj_w = n->w; proj_y = n->y;
      }
      if (n->text_len == 7u && memcmp(t, "default", 7u) == 0) saw_def = 1;
    }
  }
  CHECK(saw_teal && saw_ce && saw_proj && saw_def,
        "sh teal pill + CE: + SlotProjectedOK + unmatched fallback");
  CHECK(proj_y == ce_y && proj_x >= teal_x && proj_x + proj_w <= teal_x + teal_w,
        "sh SlotProjectedOK stays on one line inside teal pill bounds");
  j2_destroy(&g_vm);
}

static void test_json_and_canvas(void) {
  struct j2_hooks hk;
  const char *html =
      "<pre id='j1'></pre><pre id='j2'></pre><pre id='j3'></pre>"
      "<canvas id='cv' width='420' height='240'></canvas>"
      "<canvas id='cvd'></canvas>"
      "<div id='cd'></div>"
      "<script>"
      "document.getElementById('j1').textContent = JSON.stringify({a:1,b:[2,3]}, null, 2);"
      "document.getElementById('j2').textContent = JSON.stringify({a:{}}, null, '\\t');"
      "document.getElementById('j3').textContent = JSON.stringify([1], null, 20);"
      "const cv = document.getElementById('cv');"
      "const cvd = document.getElementById('cvd');"
      "document.getElementById('cd').textContent = cv.width + 'x' + cv.height + ':' + cvd.width + 'x' + cvd.height;"
      "const ctx = cv.getContext('2d');"
      "ctx.fillStyle = '#020617';"
      "ctx.fillRect(0, 0, cv.width, cv.height);"
      "ctx.fillStyle = 'rgba(255 255 255 / 50%)';"
      "ctx.fillRect(10, 10, 20, 20);"
      "ctx.strokeStyle = 'rgba(255,255,255,0.2)';"
      "ctx.lineWidth = 1;"
      "ctx.beginPath(); ctx.moveTo(60, 0); ctx.lineTo(60, cv.height); ctx.stroke();"
      "</script>";
  char buf[512];
  size_t n;
  uint32_t bg_px, blend_px, line_px;
  int found_cv = 0;

  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free;
  CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "jc parse");
  CHECK(j2_init(&g_vm, &g_dom, "https://app.local/", &hk) == 0, "jc init");
  CHECK(j2_run_page_scripts(&g_vm) == 0, "jc run");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "j1", 2u), buf, sizeof(buf));
  buf[n] = '\0';
  CHECK(strcmp(buf, "{\n  \"a\": 1,\n  \"b\": [\n    2,\n    3\n  ]\n}") == 0,
        "JSON.stringify space=2");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "j2", 2u), buf, sizeof(buf));
  buf[n] = '\0';
  CHECK(strcmp(buf, "{\n\t\"a\": {}\n}") == 0, "JSON.stringify tab indent + empty obj");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "j3", 2u), buf, sizeof(buf));
  buf[n] = '\0';
  CHECK(strcmp(buf, "[\n          1\n]") == 0, "JSON.stringify space clamped to 10");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "cd", 2u), buf, sizeof(buf));
  buf[n] = '\0';
  CHECK(strcmp(buf, "420x240:300x150") == 0, "canvas width/height getters + defaults");
  for (size_t i = 0u; i < CAPY_JS_MAX_CANVASES; ++i) {
    if (g_vm.canvases[i].width == 420u && g_vm.canvases[i].height == 240u) {
      const uint32_t *px = g_vm.canvases[i].pixels;
      found_cv = 1;
      bg_px = px[5u * 420u + 5u];
      blend_px = px[15u * 420u + 15u];
      line_px = px[50u * 420u + 60u];
      CHECK((bg_px & 0x00FFFFFFu) == 0x00020617u, "canvas #020617 bg fill");
      CHECK(((blend_px >> 16) & 0xFFu) > 100u && ((blend_px >> 16) & 0xFFu) < 160u,
            "canvas CSS4 rgba(255 255 255 / 50%) alpha blend");
      CHECK(((line_px >> 16) & 0xFFu) > 35u && ((line_px >> 16) & 0xFFu) < 75u,
            "canvas rgba(255,255,255,0.2) gridline stroke over #020617");
    }
  }
  CHECK(found_cv, "canvas 420x240 located");
  j2_destroy(&g_vm);
}

static void test_tokbuf_benchmark(void) {
  struct j2_hooks hk;
  const char *code =
      "function bench(n) {"
      "  let s = 0;"
      "  for (let i = 0; i < n; i++) {"
      "    if ((i & 1) === 0) { s += (i * 3) + 1; } else { s += i; }"
      "  }"
      "  return s;"
      "}";
  struct j2_val fv, arg = j2_v_num(2000.0), r_tb, r_raw;
  struct j2_fn *fn;
  const struct j2_tokbuf *saved_tb;
  double t0, t1, ms_tb, ms_raw;
  int rep;

  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free;
  CHECK(capy_html_parse_mode("<div></div>", 11u, &g_dom, 1) == CAPY_DOM_OK, "bm parse");
  CHECK(j2_init(&g_vm, &g_dom, "https://app.local/", &hk) == 0, "bm init");
  CHECK(j2_eval(&g_vm, code, strlen(code), NULL) == 0, "bm def");
  CHECK(j2_env_get(g_vm.global_env, "bench", 5u, &fv) && fv.kind == J2_FN, "bm get fn");
  fn = (struct j2_fn *)fv.u.ptr;
  CHECK(fn->body_tb != NULL, "bm fn uses tokbuf");
  fn->bc_tried = 2u; /* Isolate tokbuf vs raw lexer comparison. */

  g_vm.steps = 0u; g_vm.has_error = 0; g_vm.flow = 0;
  t0 = now_ms();
  for (rep = 0; rep < 20; ++rep) {
    g_vm.steps = 0u;
    r_tb = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  }
  t1 = now_ms();
  ms_tb = t1 - t0;

  saved_tb = fn->body_tb;
  fn->body_tb = NULL;
  g_vm.steps = 0u; g_vm.has_error = 0; g_vm.flow = 0;
  t0 = now_ms();
  for (rep = 0; rep < 20; ++rep) {
    g_vm.steps = 0u;
    r_raw = j2_call(&g_vm, fv, j2_v_undef(), &arg, 1u);
  }
  t1 = now_ms();
  ms_raw = t1 - t0;
  fn->body_tb = saved_tb;

  CHECK(r_tb.kind == J2_NUM && r_raw.kind == J2_NUM && r_tb.u.n == r_raw.u.n,
        "tokbuf and raw lexer produce identical loop result");
  if (r_tb.kind != r_raw.kind || r_tb.u.n != r_raw.u.n)
    fprintf(stderr, "[tokbuf_bench] tb=(%d,%.0f) raw=(%d,%.0f) err=%s\n",
            (int)r_tb.kind, r_tb.u.n, (int)r_raw.kind, r_raw.u.n, g_vm.last_error);
  printf("[tokbuf_bench] result=%.0f tokbuf=%.2fms raw=%.2fms speedup=%.2fx\n",
         r_tb.u.n, ms_tb, ms_raw, ms_tb > 0.001 ? (ms_raw / ms_tb) : 0.0);
  j2_destroy(&g_vm);
}

static int g_pm_calls = 0;
static size_t g_pm_node = CAPY_DOM_NONE;
static char g_pm_origin[128];
static char g_pm_msg[256];

static int mock_iframe_pm(void *ctx, size_t iframe_node_id,
                          const char *target_origin, const char *msg_json,
                          size_t msg_len) {
  (void)ctx;
  g_pm_calls++;
  g_pm_node = iframe_node_id;
  if (target_origin) {
    size_t n = strlen(target_origin);
    if (n >= sizeof(g_pm_origin)) n = sizeof(g_pm_origin) - 1u;
    memcpy(g_pm_origin, target_origin, n);
    g_pm_origin[n] = '\0';
  }
  if (msg_json) {
    size_t n = msg_len < sizeof(g_pm_msg) - 1u ? msg_len : sizeof(g_pm_msg) - 1u;
    memcpy(g_pm_msg, msg_json, n);
    g_pm_msg[n] = '\0';
  }
  return 0;
}

static void test_iframe_post_message(void) {
  struct j2_hooks hk;
  const char *html =
      "<iframe id='sec' src='http://sec.local/child'></iframe>"
      "<div id='out'></div>"
      "<script>"
      "let loaded = 0, loadedProp = 0, pong = null, fromOrig = '', selfMsgs = [];"
      "const fr = document.getElementById('sec');"
      "fr.addEventListener('load', () => {"
      "  loaded++;"
      "  fr.contentWindow.postMessage('ping', 'http://sec.local');"
      "});"
      "fr.onload = () => { loadedProp++; };"
      "window.addEventListener('message', (ev) => {"
      "  if (ev.origin === 'http://sec.local') {"
      "    pong = ev.data; fromOrig = ev.origin;"
      "    ev.source.postMessage({ ack: true, v: 2 }, ev.origin);"
      "  } else {"
      "    selfMsgs.push(ev.data);"
      "  }"
      "});"
      "window.onmessage = (ev) => {"
      "  if (ev.origin === 'http://sec.local') {"
      "    document.getElementById('out').textContent ="
      "      loaded + ':' + loadedProp + ':' + pong + ':' + fromOrig + ':' + selfMsgs.join(',') + ':' + location.origin;"
      "  }"
      "};"
      "window.postMessage('same-ok', 'http://app.local');"
      "window.postMessage('slash-ok', '/');"
      "window.postMessage('blocked', 'https://evil.example');"
      "</script>";
  char buf[256];
  size_t n, fr_node;

  g_pm_calls = 0; g_pm_node = CAPY_DOM_NONE; g_pm_origin[0] = '\0'; g_pm_msg[0] = '\0';
  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free;
  hk.iframe_post_message = mock_iframe_pm;
  CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "pm parse");
  fr_node = capy_dom_find_by_id(&g_dom, "sec", 3u);
  CHECK(fr_node != CAPY_DOM_NONE, "pm iframe node found");
  CHECK(j2_init(&g_vm, &g_dom, "http://app.local/app-game", &hk) == 0, "pm init");
  CHECK(j2_run_page_scripts(&g_vm) == 0, "pm run");
  CHECK(j2_dispatch_iframe_load(&g_vm, fr_node) == 1, "pm dispatch iframe load");
  CHECK(g_pm_calls == 1 && g_pm_node == fr_node &&
        strcmp(g_pm_origin, "http://sec.local") == 0 &&
        strcmp(g_pm_msg, "\"ping\"") == 0,
        "pm contentWindow.postMessage forwards ping to hook");
  CHECK(j2_dispatch_message_event(&g_vm, fr_node, "http://sec.local",
                                  "\"got:21\"", 8u) == 1,
        "pm dispatch MessageEvent from iframe");
  CHECK(g_pm_calls == 2 && g_pm_node == fr_node &&
        strcmp(g_pm_origin, "http://sec.local") == 0 &&
        strstr(g_pm_msg, "\"ack\":true") != NULL &&
        strstr(g_pm_msg, "\"v\":2") != NULL,
        "pm ev.source.postMessage replies JSON object to same iframe");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "out", 3u), buf, sizeof(buf));
  buf[n] = '\0';
  CHECK(strcmp(buf, "1:1:got:21:http://sec.local:same-ok,slash-ok:http://app.local") == 0,
        "pm load + onload + got:21 + origin + self targetOrigin filter + location.origin");
  j2_destroy(&g_vm);

  /* Without hook: contentWindow.postMessage is a safe no-op. */
  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free;
  {
    const char *nh =
        "<iframe id='f'></iframe><script>"
        "document.getElementById('f').contentWindow.postMessage('x','*');"
        "</script>";
    CHECK(capy_html_parse_mode(nh, strlen(nh), &g_dom, 1) == CAPY_DOM_OK, "pm nohook parse");
  }
  CHECK(j2_init(&g_vm, &g_dom, "http://app.local/", &hk) == 0, "pm nohook init");
  CHECK(j2_run_page_scripts(&g_vm) == 0, "pm nohook run ok");
  j2_destroy(&g_vm);
}

static void test_short_circuit(void) {
  struct j2_hooks hk;
  const char *html =
      "<div id='sc'></div>"
      "<script>"
      "let hits = 0;"
      "function boom(v) { hits++; return v; }"
      "const obj = {};"
      "const f = obj.missing;"
      "const r0 = f && boom('bad');"
      "const r1 = false && boom(1) && boom(2) || boom(3);"
      "const r2 = true || boom(4) && boom(5);"
      "const r3 = 0 ?? boom(6);"
      "const r4 = null ?? boom(7);"
      "const r5 = true ? boom(8) : boom(9);"
      "const r6 = false ? boom(10) : boom(11);"
      "const r7 = false ? true ? boom(12) : boom(13) : boom(14);"
      "const r8 = true ? (false ? boom(15) : boom(16)) : boom(17);"
      "let a = 0; a &&= boom(18);"
      "let b = 5; b ||= boom(19);"
      "let c = 0; c ?\?= boom(20);"
      "let d = 1; d &&= boom(21);"
      "let e = 0; e ||= boom(22);"
      "let g = null; g ?\?= boom(23);"
      "const k = false && function() { return boom(24); }();"
      "const m = true || (x => boom(x))(25);"
      "const n = false && typeof boom(26);"
      "const o = false && obj.sub ? boom(27) : boom(28);"
      "const p = true ? { x: 1 }.x : { x: boom(29) }.x;"
      "const q = f && setTimeout(function() { boom(30); }, 0);"
      "document.getElementById('sc').textContent = ["
      "  hits, r0, r1, r2, r3, r4, r5, r6, r7, r8, a, b, c, d, e, g, k, m, n, o, p, q"
      "].join(',');"
      "</script>";
  char buf[256];
  size_t n;

  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free;
  CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "sc parse");
  CHECK(j2_init(&g_vm, &g_dom, "http://app.local/", &hk) == 0, "sc init");
  CHECK(j2_run_page_scripts(&g_vm) == 0, "sc run");
  g_vm.dom_dirty = 0; g_vm.canvas_dirty = 0;
  CHECK(j2_tick(&g_vm, 100u) == 0, "sc tick");
  CHECK(!g_vm.timers[0].active, "sc guarded setTimeout never scheduled");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "sc", 2u), buf, sizeof(buf));
  buf[n] = '\0';
  CHECK(strcmp(buf, "10,undefined,3,true,0,7,8,11,14,16,0,5,0,21,22,23,false,true,false,28,1,undefined") == 0,
        "short-circuit skips untaken arms for && || ?? ?: &&= ||= ?\?= and guards setTimeout");
  if (strcmp(buf, "10,undefined,3,true,0,7,8,11,14,16,0,5,0,21,22,23,false,true,false,28,1,undefined") != 0)
    fprintf(stderr, "[sc] got='%s'\n", buf);
  j2_destroy(&g_vm);
}

static void test_location_fields(void) {
  struct j2_hooks hk;
  const char *html =
      "<div id='loc'></div>"
      "<script>"
      "document.getElementById('loc').textContent = ["
      "  location.origin, location.protocol, location.host, location.hostname,"
      "  location.port, location.pathname, location.search, location.hash,"
      "  new URLSearchParams(location.search).get('sec')"
      "].join('|');"
      "</script>";
  char buf[512];
  size_t n;

  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free;
  CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "loc1 parse");
  CHECK(j2_init(&g_vm, &g_dom,
                "http://10.0.2.2:42403/app-game?sec=http://10.0.2.2:33117#top",
                &hk) == 0, "loc1 init");
  CHECK(j2_run_page_scripts(&g_vm) == 0, "loc1 run");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "loc", 3u), buf, sizeof(buf));
  buf[n] = '\0';
  CHECK(strcmp(buf,
               "http://10.0.2.2:42403|http:|10.0.2.2:42403|10.0.2.2|42403|"
               "/app-game|?sec=http://10.0.2.2:33117|#top|http://10.0.2.2:33117") == 0,
        "location fields + URLSearchParams(location.search).get('sec')");
  j2_destroy(&g_vm);

  {
    const char *h2 =
        "<div id='loc'></div><script>"
        "document.getElementById('loc').textContent="
        "[location.origin,location.protocol,location.host,"
        "location.hostname,location.port,location.pathname,"
        "location.search,location.hash].join('|');</script>";
    CHECK(capy_html_parse_mode(h2, strlen(h2), &g_dom, 1) == CAPY_DOM_OK, "loc2 parse");
  }
  CHECK(j2_init(&g_vm, &g_dom, "https://example.com/", &hk) == 0, "loc2 init");
  CHECK(j2_run_page_scripts(&g_vm) == 0, "loc2 run");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "loc", 3u), buf, sizeof(buf));
  buf[n] = '\0';
  CHECK(strcmp(buf, "https://example.com|https:|example.com|example.com||/||") == 0,
        "location fields for https://example.com/");
  j2_destroy(&g_vm);

  {
    const char *h3 =
        "<div id='loc'></div><script>"
        "document.getElementById('loc').textContent="
        "[location.origin,location.protocol,location.host,location.port,"
        "location.pathname,location.search,location.hash].join('|');</script>";
    CHECK(capy_html_parse_mode(h3, strlen(h3), &g_dom, 1) == CAPY_DOM_OK, "loc3 parse");
    CHECK(j2_init(&g_vm, &g_dom, "about:blank", &hk) == 0, "loc3 init");
    CHECK(j2_run_page_scripts(&g_vm) == 0, "loc3 run");
    n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "loc", 3u), buf, sizeof(buf));
    buf[n] = '\0';
    CHECK(strcmp(buf, "null|about:|||blank||") == 0,
          "location fields for opaque about:blank");
    j2_destroy(&g_vm);
  }
}

int main(void) {
  test_shadow_dom_visual();
  test_json_and_canvas();
  test_tokbuf_benchmark();
  test_iframe_post_message();
  test_short_circuit();
  test_location_fields();
  printf("[test_wave6_js_shadow] failures=%d\n", g_failures);
  return g_failures ? 1 : 0;
}
