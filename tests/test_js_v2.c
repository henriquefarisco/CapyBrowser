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

static struct capy_dom_doc g_dom;
static struct j2_vm g_vm;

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
      "</script></body></html>";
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
  return capy_test_report(&tc, "js_v2");
}
