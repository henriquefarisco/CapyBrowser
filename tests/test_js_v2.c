#include "capy_js2.h"
#include "capy_test.h"
#include "css_style.h"
#include "dom.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *h_alloc(void *ctx, size_t sz) { (void)ctx; return malloc(sz); }
static void h_free(void *ctx, void *p, size_t sz) { (void)ctx; (void)sz; free(p); }

struct store_entry { char k[64], v[128]; int used; };
static struct store_entry g_store[16];

static int h_sget(void *ctx, int is_s, const char *k, char *out, size_t cap) {
  size_t i; (void)ctx; (void)is_s;
  for (i = 0u; i < 16u; ++i)
    if (g_store[i].used && strcmp(g_store[i].k, k) == 0) {
      strncpy(out, g_store[i].v, cap - 1u); out[cap - 1u] = '\0'; return 1;
    }
  return 0;
}
static void h_sset(void *ctx, int is_s, const char *k, const char *v) {
  size_t i; (void)ctx; (void)is_s;
  for (i = 0u; i < 16u; ++i) {
    if (!g_store[i].used || strcmp(g_store[i].k, k) == 0) {
      g_store[i].used = 1;
      strncpy(g_store[i].k, k, 63u);
      strncpy(g_store[i].v, v, 127u);
      return;
    }
  }
}

static int h_fetch(void *ctx, const char *method, const char *url,
                   const char *ct, const char *rbody, size_t rblen,
                   char **out_body, size_t *out_len, int *out_status) {
  static char mock[] = "{\"engine\":\"CapyOS\",\"ok\":true}";
  (void)ctx; (void)method; (void)ct; (void)rbody; (void)rblen;
  if (strcmp(url, "/api/data") == 0) {
    *out_body = mock;
    *out_len = strlen(mock);
    *out_status = 200;
    return 0;
  }
  return -1;
}

static size_t h_query(void *ctx, const struct capy_dom_doc *doc, size_t scope,
                      const char *sel, size_t slen, size_t *out, size_t max_out) {
  (void)ctx;
  return capy_style_query_all(doc, scope, sel, slen, out, max_out);
}

static int h_rect(void *ctx, size_t dom_node, int32_t *x, int32_t *y,
                  int32_t *w, int32_t *h) {
  (void)ctx; (void)dom_node;
  *x = 12; *y = 24; *w = 180; *h = 44;
  return 1;
}

static struct capy_style_sheet g_style_sheet;
static struct capy_style_tree g_style_tree;

static int h_computed_style(void *ctx, size_t dom_node,
                            j2_style_emit_fn emit, void *emit_ctx) {
  struct capy_dom_doc *doc = (struct capy_dom_doc *)ctx;
  if (!doc || dom_node >= doc->node_count) return 0;
  if (capy_style_compute(doc, &g_style_sheet, &g_style_tree) != 0) return 0;
  capy_style_emit_computed(&g_style_tree.styles[dom_node], emit, emit_ctx);
  return 1;
}

static struct capy_dom_doc g_dom;
static struct j2_vm g_vm;

static void test_script_budget(struct capy_test_ctx *tc, struct j2_hooks *hk,
                               size_t padding, int fits) {
  const char *prefix = "<script>document.getElementById('out').textContent='partial';/*";
  const char *suffix = "*/document.getElementById('out').textContent='done';</script>"
                       "<p id=out>visible</p><template><script>"
                       "document.getElementById('out').textContent='inert';"
                       "</script></template>";
  size_t len = strlen(prefix) + padding + strlen(suffix), i;
  char *html = calloc(len + 1u, 1u);
  char text[32];
  CAPY_TEST_CHECK(tc, html != NULL);
  if (!html) return;
  memcpy(html, prefix, strlen(prefix));
  memset(html + strlen(prefix), 'x', padding);
  memcpy(html + strlen(prefix) + padding, suffix, strlen(suffix));
  CAPY_TEST_CHECK(tc, capy_html_parse_mode(html, len, &g_dom, 1) == CAPY_DOM_OK);
  free(html);
  CAPY_TEST_CHECK(tc, g_dom.truncated == !fits);
  if (!fits) {
    for (i = 0; i < g_dom.warnings.count; i++)
      if (g_dom.warnings.codes[i] == CAPY_DOM_WARN_STRING_BUDGET) break;
    CAPY_TEST_CHECK(tc, i < g_dom.warnings.count);
  }
  CAPY_TEST_CHECK(tc, j2_init(&g_vm, &g_dom, "https://test.invalid/", hk) == 0);
  (void)j2_run_page_scripts(&g_vm);
  i = capy_dom_find_by_id(&g_dom, "out", 3u);
  CAPY_TEST_CHECK(tc, capy_dom_get_text(&g_dom, i, text, sizeof(text)) > 0 &&
                       strcmp(text, fits ? "done" : "visible") == 0);
  j2_destroy(&g_vm);
}

static void test_contenteditable_editing(struct capy_test_ctx *tc,
                                         struct j2_hooks *hk) {
  const char *html =
      "<div id='outer' contenteditable='true'>Hi"
      "<span id='inner'></span>"
      "<span id='ro' contenteditable='false'>RO</span></div>"
      "<p id='plain'>Plain</p>"
      "<script>"
      "let inputs = 0; let prevent = false;"
      "const outer = document.getElementById('outer');"
      "outer.addEventListener('input', () => { inputs++; });"
      "outer.addEventListener('keydown', (e) => { if (prevent) e.preventDefault(); });"
      "</script>";
  size_t outer, inner, ro, plain;
  char buf[64];
  const char *seq[] = {"c", "a", "p", "y", "4", "2", "Backspace", "3", "ç", "Backspace", "Escape"};
  size_t i;
  CAPY_TEST_CHECK(tc, capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK);
  CAPY_TEST_CHECK(tc, j2_init(&g_vm, &g_dom, "https://edit.invalid/", hk) == 0);
  (void)j2_run_page_scripts(&g_vm);
  outer = capy_dom_find_by_id(&g_dom, "outer", 5u);
  inner = capy_dom_find_by_id(&g_dom, "inner", 5u);
  ro = capy_dom_find_by_id(&g_dom, "ro", 2u);
  plain = capy_dom_find_by_id(&g_dom, "plain", 5u);
  CAPY_TEST_CHECK(tc, j2_edit_host(&g_vm, outer) == outer);
  CAPY_TEST_CHECK(tc, j2_edit_host(&g_vm, inner) == outer);
  CAPY_TEST_CHECK(tc, j2_edit_host(&g_vm, ro) == CAPY_DOM_NONE);
  CAPY_TEST_CHECK(tc, j2_edit_host(&g_vm, plain) == CAPY_DOM_NONE);
  (void)j2_dispatch_mouse(&g_vm, "click", 10, 10, 0, inner);
  CAPY_TEST_CHECK(tc, g_vm.active_edit_node == outer);
  for (i = 0u; i < sizeof(seq) / sizeof(seq[0]); ++i)
    (void)j2_dispatch_key(&g_vm, "keydown", seq[i], 0);
  capy_dom_get_text(&g_dom, outer, buf, sizeof(buf));
  CAPY_TEST_CHECK(tc, strcmp(buf, "Hicapy43RO") == 0);
  /* preventDefault blocks edits; re-entrancy guard blocks nested edit_text. */
  (void)j2_eval(&g_vm, "prevent = true;", 15u, NULL);
  (void)j2_dispatch_key(&g_vm, "keydown", "X", 88);
  capy_dom_get_text(&g_dom, outer, buf, sizeof(buf));
  CAPY_TEST_CHECK(tc, strcmp(buf, "Hicapy43RO") == 0);
  (void)j2_eval(&g_vm, "prevent = false; outer.addEventListener('input', () => { document.execCommand('insertText', false, '!'); });", 106u, NULL);
  (void)j2_dispatch_key(&g_vm, "keydown", "!", 49);
  capy_dom_get_text(&g_dom, outer, buf, sizeof(buf));
  CAPY_TEST_CHECK(tc, strcmp(buf, "Hicapy43!RO") == 0);
  /* Clicking non-editable node unfocuses editor host. */
  (void)j2_dispatch_mouse(&g_vm, "click", 5, 5, 0, plain);
  CAPY_TEST_CHECK(tc, g_vm.active_edit_node == CAPY_DOM_NONE);
  j2_destroy(&g_vm);
  CAPY_TEST_CHECK(tc, g_vm.gc_head == NULL && g_vm.gc_bytes == 0u);
}

int main(void) {
  struct capy_test_ctx tc = {0, 0};
  struct j2_hooks hk;
  const char *html_a =
      "<html><body>"
      "<div class=\"badge\">1</div><div class=\"badge\">2</div>"
      "<div class=\"badge\">3</div><div class=\"badge\">4</div>"
      "<ul id=\"results\"></ul>"
      "<div id=\"sum\"></div>"
      "<div id=\"fb\"></div>"
      "<div id=\"ed\" contenteditable=\"true\">Hi</div>"
      "<video id=\"vid\"></video>"
      "<canvas id=\"cv\" width=\"220\" height=\"90\"></canvas>"
      "<script>"
      "const makeAdder = (a) => (b) => a + b;"
      "const c1 = makeAdder(7)(5) === 12;"
      "class Animal { constructor(n) { this.n = n; } speak() { return this.n; } }"
      "class Capy extends Animal { speak() { return super.speak() + '!'; } }"
      "const c2 = new Capy('Capy').speak() === 'Capy!';"
      "let fin = false; let caught = ''; let unreach = false;"
      "try { throw new Error('boom'); unreach = true; } catch (e) { caught = e.message; } finally { fin = true; }"
      "const c3 = caught === 'boom' && fin && !unreach;"
      "const [x, ...rest] = [1, 2, 3];"
      "const obj = { a: { b: 42 } };"
      "const c4 = x === 1 && rest.length === 2 && (obj?.a?.b ?? 0) === 42 && (obj?.z?.b() ?? 99) === 99;"
      "const parsed = JSON.parse(JSON.stringify({ k: 'ok', n: 7 }));"
      "const c5 = parsed.n === 7 && /^capy-\\d+$/.test('capy-2026');"
      "const list = document.querySelectorAll('.badge');"
      "const c6 = list && list.length === 4;"
      "localStorage.setItem('capy_acid', 'ok');"
      "const c7 = localStorage.getItem('capy_acid') === 'ok';"
      "const cv = document.getElementById('cv');"
      "const ctx = cv.getContext('2d');"
      "ctx.fillStyle = '#14b8a6'; ctx.fillRect(10, 10, 40, 40);"
      "ctx.beginPath(); ctx.arc(100, 40, 12, 0, 6.283); ctx.fill();"
      "ctx.fillStyle = '#ffffff'; ctx.fillText('OK', 120, 40);"
      "const c8 = ctx.measureText('OK').width > 0;"
      "let c9 = false;"
      "async function loadApi() {"
      "  const r = await fetch('/api/data', { method: 'GET', headers: { 'Content-Type': 'application/json' } });"
      "  const j = await r.json();"
      "  c9 = j && j.engine === 'CapyOS' && r.url === '/api/data';"
      "  document.getElementById('fb').textContent = c9 ? 'FETCH_OK' : 'FETCH_FAIL';"
      "}"
      "loadApi();"
      "const m = new Map(); m.set('a', 99); const c10 = m.get('a') === 99;"
      "let cp = 0; new Promise((res) => res(42)).then((v) => { cp += v; });"
      "let finOk = false;"
      "Promise.resolve(7).finally(() => { finOk = true; }).then((v) => { cp += v; });"
      "const c11 = typeof Promise === 'function' && cp === 49 && finOk && Date.now() >= 0;"
      "</script>";
  const char *html_b =
      "<script>"
      "let sw = 0; switch (2) { case 1: sw = 1; break; case 2: sw = 2; case 3: sw += 10; break; default: sw = 99; }"
      "let dw = 0; do { dw++; } while (dw < 3);"
      "let fiSum = ''; for (let k in { a: 1, b: 2 }) { fiSum += k; }"
      "let foSum = 0; for (let v of [10, 20, 5]) { foSum += v; }"
      "let brk = 0; outer: for (let i = 0; i < 4; i++) { for (let j = 0; j < 4; j++) { brk++; if (j === 1) break outer; } }"
      "const c12 = sw === 12 && dw === 3 && foSum === 35 && brk === 2 && fiSum.includes('a');"
      "let acc = 10; const dp = {};"
      "Object.defineProperty(dp, 'v', { get: () => acc * 2, set: (n) => { acc = n; } });"
      "dp.v = 15;"
      "const fe = Object.fromEntries([['x', 5]]);"
      "const sym = Symbol('s');"
      "let qm = 0; queueMicrotask(() => { qm = 7; });"
      "const c13 = dp.v === 30 && fe.x === 5 && Object.is(NaN, NaN) && typeof sym === 'symbol';"
      "const ab = new ArrayBuffer(8); const dv = new DataView(ab); dv.setUint8(0, 65); dv.setInt32(4, 1234);"
      "const f32 = new Float32Array(2); f32[0] = 2.5;"
      "const te = new TextEncoder(); const td = new TextDecoder();"
      "const c14 = dv.getUint8(0) === 65 && dv.getInt32(4) === 1234 && f32[0] === 2.5 && td.decode(te.encode('Hi')) === 'Hi';"
      "const arrS = [3, 1, 2].sort((a, b) => a - b); const flatA = [1, [2, 3]].flat();"
      "const c15 = arrS[0] === 1 && flatA.length === 3 && 'a-b-c'.replaceAll('-', '_') === 'a_b_c' && '7'.padStart(3, '0') === '007';"
      "const u = new URL('https://example.local/p?foo=bar&n=9#h');"
      "const hdr = new Headers({ 'X-Test': 'ok' });"
      "const xhr = new XMLHttpRequest(); let xhrOk = false;"
      "xhr.open('GET', '/api/data'); xhr.onload = () => { xhrOk = xhr.status === 200; }; xhr.send();"
      "const c16 = u.searchParams.get('foo') === 'bar' && hdr.get('x-test') === 'ok' && xhrOk;"
      "let capLog = ''; const sumEl = document.getElementById('sum');"
      "document.body.addEventListener('evx', () => { capLog += 'C'; }, true);"
      "sumEl.addEventListener('evx', (e) => { capLog += e.detail; });"
      "sumEl.dispatchEvent(new CustomEvent('evx', { detail: 'T', bubbles: true }));"
      "const rc = sumEl.getBoundingClientRect();"
      "const ed = document.getElementById('ed'); ed.focus(); document.execCommand('insertText', false, '!');"
      "const rg = document.createRange(); rg.selectNodeContents(ed); window.getSelection().addRange(rg);"
      "navigator.clipboard.writeText('CLIP');"
      "const c17 = capLog === 'CT' && rc.width === 180 && ed.textContent === 'Hi!' && window.getSelection().toString() === 'Hi!';"
      "const vid = document.getElementById('vid');"
      "const ms = new MediaSource(); const sb = ms.addSourceBuffer('video/mp4');"
      "sb.appendBuffer(new Uint8Array([0, 0, 0, 24, 102, 116, 121, 112]));"
      "const blobUrl = URL.createObjectURL(ms);"
      "const dyn = document.createElement('script'); dyn.setAttribute('src', '/dyn.js'); document.body.appendChild(dyn);"
      "const c18 = vid.canPlayType('video/mp4') === 'probably' && MediaSource.isTypeSupported('video/mp4') && blobUrl === 'blob:capy-mse/0';"
      "const all = [c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13,c14,c15,c16,c17,c18].filter((v) => v).length;"
      "document.getElementById('sum').textContent = `${all}/18`;"
      "document.getElementById('results').innerHTML = '<li class=\"ok\">DONE</li>';"
      "console.log('SUMMARY', all, c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11,c12,c13,c14,c15,c16,c17,c18);"
      "</script><script type=\"module\">document.getElementById('sum').textContent = 'MOD_BAD';</script></body></html>";
  char html[8192];
  char buf[128], surl[128];
  size_t n, snode = CAPY_DOM_NONE;
  snprintf(html, sizeof(html), "%s%s", html_a, html_b);

  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free;
  hk.fetch = h_fetch; hk.storage_get = h_sget; hk.storage_set = h_sset;
  hk.query_all = h_query; hk.get_rect = h_rect;

  CAPY_TEST_CHECK(&tc, capy_html_parse(html, strlen(html), &g_dom) == CAPY_DOM_OK);
  CAPY_TEST_CHECK(&tc, j2_init(&g_vm, &g_dom, "https://acid.local/", &hk) == 0);
  (void)j2_run_page_scripts(&g_vm);

  {
    size_t sum_id = capy_dom_find_by_id(&g_dom, "sum", 3u);
    size_t fb_id = capy_dom_find_by_id(&g_dom, "fb", 2u);
    size_t res_id = capy_dom_find_by_id(&g_dom, "results", 7u);
    size_t cv_id = capy_dom_find_by_id(&g_dom, "cv", 2u);
    const struct capy_js_canvas *cv = j2_get_canvas(&g_vm, cv_id);
    const struct j2_mse_slot *ms = j2_get_mse_slot(&g_vm, "blob:capy-mse/0");
    n = capy_dom_get_text(&g_dom, sum_id, buf, sizeof(buf)); buf[n] = '\0';
    fprintf(stderr, "[test_js_v2] sum='%s' console='%s'\n", buf, g_vm.console_log);
    CAPY_TEST_CHECK(&tc, strcmp(buf, "18/18") == 0);
    n = capy_dom_get_text(&g_dom, fb_id, buf, sizeof(buf)); buf[n] = '\0';
    CAPY_TEST_CHECK(&tc, strcmp(buf, "FETCH_OK") == 0);
    n = capy_dom_get_text(&g_dom, res_id, buf, sizeof(buf)); buf[n] = '\0';
    CAPY_TEST_CHECK(&tc, strcmp(buf, "DONE") == 0);
    CAPY_TEST_CHECK(&tc, cv != NULL && cv->pixels[15 * cv->width + 15] == 0xFF14B8A6u);
    CAPY_TEST_CHECK(&tc, ms != NULL && ms->len == 8u);
    CAPY_TEST_CHECK(&tc, j2_take_pending_script(&g_vm, surl, sizeof(surl), &snode) == 1 &&
                             strcmp(surl, "/dyn.js") == 0);
    CAPY_TEST_CHECK(&tc, j2_take_media_dirty(&g_vm) == 1);
  }
  j2_destroy(&g_vm);
  CAPY_TEST_CHECK(&tc, g_vm.gc_head == NULL && g_vm.gc_bytes == 0u);
  test_script_budget(&tc, &hk, 131073u, 1);
  test_script_budget(&tc, &hk, 1048577u, 1);
  test_script_budget(&tc, &hk, CAPY_DOM_STRING_ARENA, 0);
  test_contenteditable_editing(&tc, &hk);
  {
    const char *dp_html = "<!doctype html><html><body><div id=\"out\"></div><script>"
                          "var dp = new DOMParser();"
                          "var d = dp.parseFromString('<title>T</title><p id=\"x\">Hello</p><scr'+'ipt>window.__dp_ran=1</scr'+'ipt>', 'text/html');"
                          "var el = d.querySelector('#x');"
                          "document.getElementById('out').textContent = (d.title === 'T' && el && el.textContent === 'Hello' && !window.__dp_ran) ? 'DP_OK' : 'DP_FAIL';"
                          "</script></body></html>";
    CAPY_TEST_CHECK(&tc, capy_html_parse_mode(dp_html, strlen(dp_html), &g_dom, 1) == CAPY_DOM_OK);
    CAPY_TEST_CHECK(&tc, j2_init(&g_vm, &g_dom, "https://acid.local/", &hk) == 0);
    (void)j2_run_page_scripts(&g_vm);
    {
      size_t out_id = capy_dom_find_by_id(&g_dom, "out", 3u);
      n = capy_dom_get_text(&g_dom, out_id, buf, sizeof(buf));
      buf[n] = '\0';
      CAPY_TEST_CHECK(&tc, strcmp(buf, "DP_OK") == 0);
    }
    j2_destroy(&g_vm);
    CAPY_TEST_CHECK(&tc, g_vm.gc_head == NULL && g_vm.gc_bytes == 0u);
  }
  {
    /* P15b / T08: live getComputedStyle reflects className + CSS var changes. */
    const char *cs_css =
        ":root { --ink-a: #0f766e; --ink-b: #dc2626; }"
        ".a { display: flex; color: var(--ink-a); font-size: 18px; }"
        ".b { display: grid; color: var(--ink-b); font-weight: bold; }";
    const char *cs_html =
        "<!doctype html><html><body><div id=\"box\" class=\"a\">X</div>"
        "<div id=\"out\"></div><script>"
        "var el = document.getElementById('box');"
        "var s1 = getComputedStyle(el);"
        "var c1 = s1.color; var d1 = s1.display; var f1 = s1.fontSize;"
        "el.className = 'b';"
        "var s2 = getComputedStyle(el);"
        "var ok = (d1 === 'flex' && f1 === '18px' && c1 === 'rgb(15, 118, 110)' &&"
        "          s2.display === 'grid' && s2.fontWeight === '700' &&"
        "          s2.color === 'rgb(220, 38, 38)');"
        "document.getElementById('out').textContent = ok ? 'CS_OK' : (d1 + '|' + c1 + '|' + s2.display + '|' + s2.color);"
        "</script></body></html>";
    struct j2_hooks chk = hk;
    chk.get_computed_style = h_computed_style;
    chk.user_ctx = &g_dom;
    capy_style_sheet_init(&g_style_sheet, 1280u, 720u, 0);
    CAPY_TEST_CHECK(&tc, capy_style_parse(&g_style_sheet, cs_css, strlen(cs_css)) == 1);
    CAPY_TEST_CHECK(&tc, capy_html_parse_mode(cs_html, strlen(cs_html), &g_dom, 1) == CAPY_DOM_OK);
    CAPY_TEST_CHECK(&tc, j2_init(&g_vm, &g_dom, "https://style.local/", &chk) == 0);
    (void)j2_run_page_scripts(&g_vm);
    {
      size_t out_id = capy_dom_find_by_id(&g_dom, "out", 3u);
      n = capy_dom_get_text(&g_dom, out_id, buf, sizeof(buf));
      buf[n] = '\0';
      fprintf(stderr, "[test_js_v2] computed_style='%s'\n", buf);
      CAPY_TEST_CHECK(&tc, strcmp(buf, "CS_OK") == 0);
    }
    j2_destroy(&g_vm);
    CAPY_TEST_CHECK(&tc, g_vm.gc_head == NULL && g_vm.gc_bytes == 0u);
  }
  /* P15b-2c: window.customElements + Shadow DOM open/closed encapsulation. */
  {
    const char *ce_html =
        "<!doctype html><html><body>"
        "<div id=\"h1\"><span slot=\"hdr\">Title</span><b>Body</b></div>"
        "<div id=\"h2\"></div><div id=\"out\"></div>"
        "<script>"
        "function MyCard() {}"
        "customElements.define('badtag', MyCard);"
        "customElements.define('capy-card', MyCard);"
        "customElements.define('capy-card', function Dup() {});"
        "var badDef = customElements.get('badtag');"
        "var goodDef = customElements.get('capy-card');"
        "var h1 = document.getElementById('h1');"
        "var sr1 = h1.attachShadow({ mode: 'open' });"
        "sr1.innerHTML = '<span class=\"priv\">Secret</span><slot name=\"hdr\"></slot><slot></slot>';"
        "var dupSr = h1.attachShadow({ mode: 'open' });"
        "var h2 = document.getElementById('h2');"
        "var sr2 = h2.attachShadow({ mode: 'closed' });"
        "var inner = sr1.querySelector('.priv');"
        "var leak = document.querySelector('.priv');"
        "var namedSlot = sr1.querySelector('slot[name=\"hdr\"]');"
        "var defSlot = sr1.querySelector('slot');"
        "var hdrNodes = namedSlot ? namedSlot.assignedElements() : [];"
        "var defNodes = sr1.querySelectorAll('slot')[1].assignedElements();"
        "var ok = (badDef === undefined && goodDef === MyCard &&"
        "          h1.shadowRoot === sr1 && sr1.mode === 'open' &&"
        "          dupSr === null && h2.shadowRoot === null &&"
        "          sr2.mode === 'closed' && inner !== null &&"
        "          inner.textContent === 'Secret' && leak === null &&"
        "          hdrNodes.length === 1 && hdrNodes[0].textContent === 'Title' &&"
        "          defNodes.length === 1 && defNodes[0].textContent === 'Body');"
        "document.getElementById('out').textContent = ok ? 'CE_OK' : 'CE_BAD';"
        "</script></body></html>";
    CAPY_TEST_CHECK(&tc, capy_html_parse_mode(ce_html, strlen(ce_html), &g_dom, 1) == CAPY_DOM_OK);
    CAPY_TEST_CHECK(&tc, j2_init(&g_vm, &g_dom, "https://ce.local/", &hk) == 0);
    (void)j2_run_page_scripts(&g_vm);
    {
      size_t out_id = capy_dom_find_by_id(&g_dom, "out", 3u);
      n = capy_dom_get_text(&g_dom, out_id, buf, sizeof(buf));
      buf[n] = '\0';
      fprintf(stderr, "[test_js_v2] ce_shadow='%s'\n", buf);
      CAPY_TEST_CHECK(&tc, strcmp(buf, "CE_OK") == 0);
    }
    j2_destroy(&g_vm);
    CAPY_TEST_CHECK(&tc, g_vm.gc_head == NULL && g_vm.gc_bytes == 0u);
  }
  /* Wave 16: built-in prototypes & Function.prototype.call/bind inside <script>. */
  {
    const char *p_html =
        "<!doctype html><html><body><div id=\"out\"></div><script>"
        "var s = [].slice.call(['x','y','z'], 1).join(',');"
        "var h = Object.prototype.hasOwnProperty.call({k:1}, 'k');"
        "var n = (1.1).toString.call(16, 16);"
        "var ok = (s === 'y,z' && h === true && n === '10' && typeof Function.prototype.bind === 'function');"
        "document.getElementById('out').textContent = ok ? 'PROTO_OK' : ('BAD:' + s + ':' + h + ':' + n);"
        "</script></body></html>";
    CAPY_TEST_CHECK(&tc, capy_html_parse_mode(p_html, strlen(p_html), &g_dom, 1) == CAPY_DOM_OK);
    CAPY_TEST_CHECK(&tc, j2_init(&g_vm, &g_dom, "https://proto.local/", &hk) == 0);
    (void)j2_run_page_scripts(&g_vm);
    {
      size_t out_id = capy_dom_find_by_id(&g_dom, "out", 3u);
      n = capy_dom_get_text(&g_dom, out_id, buf, sizeof(buf));
      buf[n] = '\0';
      CAPY_TEST_CHECK(&tc, strcmp(buf, "PROTO_OK") == 0);
    }
    j2_destroy(&g_vm);
    CAPY_TEST_CHECK(&tc, g_vm.gc_head == NULL && g_vm.gc_bytes == 0u);
  }
  return capy_test_report(&tc, "js_v2");
}
