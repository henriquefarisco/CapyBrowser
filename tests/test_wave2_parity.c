/*
 * tests/test_wave2_parity.c — Wave 2 E02/E05/E06/E07/E08 parity regressions:
 * - E06: fetch() init.headers forwarding, Response.headers case-insensitive
 *   lookup, AbortController/AbortSignal/DOMException ("AbortError"), setTimeout
 *   abort before body consumption, and legacy hooks.fetch fallback.
 * - E07: Cyclic ES modules (mod_a <-> mod_b + mod_shared single init),
 *   class CapyBadge extends HTMLElement + persistent open/closed shadowRoot,
 *   Worker, requestAnimationFrame, URLSearchParams.
 * - E08: performance.now() monotonic ms from vm->now_ms + Promise.all.
 * - E02: inline ::before generated content and table row cell height equalization.
 * - E05: MediaSource/SourceBuffer/URL.createObjectURL/revokeObjectURL/
 *   canPlayType additive host hooks + sourceopen/updateend events.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "capy_js2.h"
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

static void *h_alloc(void *ctx, size_t sz) { (void)ctx; return calloc(1u, sz ? sz : 1u); }
static void h_free(void *ctx, void *p, size_t sz) { (void)ctx; (void)sz; free(p); }

static char g_last_req_hdrs[512];
static char g_range_req_hdrs[512];
static int g_fetch_ex_calls = 0;
static int g_legacy_fetch_calls = 0;
static int g_abort_seen_in_hook = 0;

static int mock_fetch_ex(void *ctx, const struct j2_fetch_req *req,
                         struct j2_fetch_resp *resp) {
  static char body_part[] = "0123";
  static char body_full[] = "01234567";
  (void)ctx;
  g_fetch_ex_calls++;
  g_last_req_hdrs[0] = '\0';
  if (req->headers_raw) {
    size_t n = strlen(req->headers_raw);
    if (n >= sizeof(g_last_req_hdrs)) n = sizeof(g_last_req_hdrs) - 1u;
    memcpy(g_last_req_hdrs, req->headers_raw, n);
    g_last_req_hdrs[n] = '\0';
  }
  if (req->is_aborted && req->is_aborted(req->sig_ctx)) {
    g_abort_seen_in_hook = 1;
    resp->aborted = 1;
    return 0;
  }
  if (strstr(req->url, "mode=slow")) {
    resp->status = 200;
    resp->body = body_full;
    resp->body_len = 8u;
    resp->headers_raw = "ETag: \"slow\"\r\n";
    return 0;
  }
  if (strstr(req->url, "mode=abort-mid")) {
    resp->aborted = 1;
    return 0;
  }
  if (req->headers_raw && strstr(req->headers_raw, "Range: bytes=0-3")) {
    strncpy(g_range_req_hdrs, req->headers_raw, sizeof(g_range_req_hdrs) - 1u);
    g_range_req_hdrs[sizeof(g_range_req_hdrs) - 1u] = '\0';
    resp->status = 206;
    resp->body = body_part;
    resp->body_len = 4u;
    resp->headers_raw = "ETag: \"v1\"\r\nContent-Range: bytes 0-3/8\r\n";
    return 0;
  }
  resp->status = 200;
  resp->body = body_full;
  resp->body_len = 8u;
  resp->headers_raw = "ETag: \"v1\"\r\n";
  return 0;
}

static int mock_fetch_legacy(void *ctx, const char *method, const char *url,
                             const char *ct, const char *rbody, size_t rblen,
                             char **out_body, size_t *out_len, int *out_status) {
  static char body[] = "legacy-ok";
  (void)ctx; (void)method; (void)url; (void)ct; (void)rbody; (void)rblen;
  g_legacy_fetch_calls++;
  *out_body = body;
  *out_len = sizeof(body) - 1u;
  *out_status = 200;
  return 0;
}

static void test_e06_fetch_abort(void) {
  struct j2_hooks hk;
  char buf[256];
  size_t n;
  const char *html =
      "<div id='out'></div><div id='ab'></div><div id='leg'></div>"
      "<script>"
      "async function run() {"
      "  const r = await fetch('/dl/file', { headers: { Range: 'bytes=0-3', 'If-Range': '\"v1\"' } });"
      "  const ab = await r.arrayBuffer();"
      "  const ok = (r.status === 206 && ab.byteLength === 4 &&"
      "    r.headers.get('etag') === '\"v1\"' &&"
      "    r.headers.get('Content-Range') === 'bytes 0-3/8' &&"
      "    r.headers.has('ETAG'));"
      "  let evFired = 0;"
      "  const ac1 = new AbortController();"
      "  ac1.signal.addEventListener('abort', () => { evFired++; }, { once: true });"
      "  ac1.abort(); ac1.abort();"
      "  let preAb = false;"
      "  try { await fetch('/dl/file', { signal: ac1.signal }); } catch (e) { preAb = (e && e.name === 'AbortError'); }"
      "  let midAb = false;"
      "  try { await fetch('/dl/file?mode=abort-mid'); } catch (e) { midAb = (e && e.name === 'AbortError'); }"
      "  document.getElementById('out').textContent = ok + ':' + preAb + ':' + midAb + ':' + evFired + ':' + ac1.signal.aborted;"
      "}"
      "run();"
      "const ac2 = new AbortController();"
      "let slowResp = null;"
      "fetch('/dl/file?mode=slow', { signal: ac2.signal }).then((r) => { slowResp = r; });"
      "setTimeout(async () => {"
      "  ac2.abort();"
      "  let a1 = false, a2 = false, a3 = false;"
      "  try { await slowResp.arrayBuffer(); } catch (e) { a1 = (e && e.name === 'AbortError'); }"
      "  try { await slowResp.text(); } catch (e) { a2 = (e && e.name === 'AbortError'); }"
      "  try { await slowResp.json(); } catch (e) { a3 = (e && e.name === 'AbortError'); }"
      "  const de = new DOMException('boom', 'CustomErr');"
      "  document.getElementById('ab').textContent = a1 + ':' + a2 + ':' + a3 + ':' + (de.name === 'CustomErr' && de.message === 'boom');"
      "}, 100);"
      "</script>";

  g_fetch_ex_calls = 0;
  g_abort_seen_in_hook = 0;
  g_range_req_hdrs[0] = '\0';
  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free; hk.fetch_ex = mock_fetch_ex;
  CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "e06 parse");
  CHECK(j2_init(&g_vm, &g_dom, "https://app.local/download.html", &hk) == 0, "e06 init");
  CHECK(j2_run_page_scripts(&g_vm) == 0, "e06 run");
  CHECK(j2_tick(&g_vm, 120u) >= 0, "e06 tick");
  CHECK(g_fetch_ex_calls >= 3, "e06 fetch_ex called");
  CHECK(strstr(g_range_req_hdrs, "Range: bytes=0-3") != NULL &&
        strstr(g_range_req_hdrs, "If-Range: \"v1\"") != NULL, "e06 init.headers forwarded");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "out", 3u), buf, sizeof(buf));
  buf[n] = '\0';
  CHECK(strcmp(buf, "true:true:true:1:true") == 0, "e06 headers + pre/mid abort");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "ab", 2u), buf, sizeof(buf));
  buf[n] = '\0';
  CHECK(strcmp(buf, "true:true:true:true") == 0, "e06 delayed abort rejects body reads");
  j2_destroy(&g_vm);

  /* Legacy hooks.fetch fallback */
  g_legacy_fetch_calls = 0;
  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free; hk.fetch = mock_fetch_legacy;
  {
    const char *lhtml = "<div id='leg'></div><script>fetch('/x').then(r=>r.text()).then(t=>{document.getElementById('leg').textContent=t;});</script>";
    CHECK(capy_html_parse_mode(lhtml, strlen(lhtml), &g_dom, 1) == CAPY_DOM_OK, "e06 leg parse");
    CHECK(j2_init(&g_vm, &g_dom, "https://app.local/", &hk) == 0, "e06 leg init");
    CHECK(j2_run_page_scripts(&g_vm) == 0, "e06 leg run");
    CHECK(g_legacy_fetch_calls == 1, "e06 legacy hook called");
    n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "leg", 3u), buf, sizeof(buf));
    buf[n] = '\0';
    CHECK(strcmp(buf, "legacy-ok") == 0, "e06 legacy body");
    j2_destroy(&g_vm);
  }
}

static int mock_e07_fetch(void *ctx, const char *url, const char **out_src, size_t *out_len) {
  static const char mod_shared[] =
      "window.__sharedInitCount = (window.__sharedInitCount || 0) + 1;"
      "export const SHARED_ID = 'shared-v1';"
      "export function incShared() {"
      "  window.__sharedCallCount = (window.__sharedCallCount || 0) + 1;"
      "  return window.__sharedCallCount;"
      "}";
  static const char mod_a[] =
      "import { SHARED_ID, incShared } from './mod_shared.js';"
      "import { getB } from './mod_b.js';"
      "export function getA() { return 'A(' + SHARED_ID + ',' + incShared() + ')'; }"
      "export function pairFromA() { return getA() + '+' + getB(); }";
  static const char mod_b[] =
      "import { incShared } from './mod_shared.js';"
      "import { getA } from './mod_a.js';"
      "export function getB() { return 'B(' + incShared() + ')'; }"
      "export function checkCycle() { return getA() + '|' + getB(); }";
  static const char worker_js[] =
      "self.onmessage = function (ev) {"
      "  const n = (ev.data && ev.data.n) || 100;"
      "  let s = 0;"
      "  for (let i = 1; i <= n; i++) s += i;"
      "  self.postMessage({ ok: true, n, sum: s });"
      "};";
  (void)ctx;
  if (strcmp(url, "https://app.local/mod_shared.js") == 0) { *out_src = mod_shared; *out_len = sizeof(mod_shared) - 1u; return 0; }
  if (strcmp(url, "https://app.local/mod_a.js") == 0) { *out_src = mod_a; *out_len = sizeof(mod_a) - 1u; return 0; }
  if (strcmp(url, "https://app.local/mod_b.js") == 0) { *out_src = mod_b; *out_len = sizeof(mod_b) - 1u; return 0; }
  if (strcmp(url, "https://app.local/worker.js") == 0) { *out_src = worker_js; *out_len = sizeof(worker_js) - 1u; return 0; }
  return -1;
}

static void test_e07_cyclic_ce_worker_e08(void) {
  struct j2_hooks hk;
  char buf[256];
  size_t n;
  const char *html =
      "<capy-badge id='ce-badge'><span slot='label'>SlotProjectedOK</span></capy-badge>"
      "<capy-closed id='ce-closed'></capy-closed>"
      "<div id='out'></div><div id='wk'></div><div id='raf'></div><div id='e08'></div>"
      "<script type='module'>"
      "import { pairFromA } from './mod_a.js';"
      "import { checkCycle } from './mod_b.js';"
      "class CapyBadge extends HTMLElement {"
      "  constructor() {"
      "    super();"
      "    const sr = this.attachShadow({ mode: 'open' });"
      "    sr.innerHTML = '<div>CE: <slot name=\"label\">default</slot></div>';"
      "  }"
      "}"
      "class CapyClosed extends HTMLElement {"
      "  constructor() { super(); this.attachShadow({ mode: 'closed' }); }"
      "}"
      "customElements.define('capy-badge', CapyBadge);"
      "customElements.define('capy-closed', CapyClosed);"
      "const hasSlot = !!document.getElementById('ce-badge').shadowRoot.querySelector('slot');"
      "const closedNull = (document.getElementById('ce-closed').shadowRoot === null);"
      "const sec = new URLSearchParams('?sec=http://sec.local').get('sec');"
      "requestAnimationFrame(() => { document.getElementById('raf').textContent = 'RAF_OK'; });"
      "const w = new Worker('/worker.js');"
      "w.onerror = (e) => { document.getElementById('wk').textContent = 'ERR:' + e.message; };"
      "w.onmessage = (ev) => {"
      "  document.getElementById('wk').textContent = ev.data.sum + ':' + ev.data.n + ':' + ev.data.ok;"
      "  w.terminate();"
      "};"
      "w.postMessage({ n: 100 });"
      "document.getElementById('out').textContent ="
      "  pairFromA() + ';' + checkCycle() + ';' + window.__sharedInitCount + ';' +"
      "  (!!customElements.get('capy-badge')) + ';' + hasSlot + ';' + closedNull + ';' + sec;"
      "</script>"
      "<script>"
      "window.__t0 = performance.now();"
      "setTimeout(() => {"
      "  const t1 = performance.now();"
      "  Promise.all([Promise.resolve(1), Promise.resolve(2)]).then((xs) => {"
      "    document.getElementById('e08').textContent = window.__t0 + ':' + t1 + ':' + (t1 > window.__t0) + ':' + xs[0] + ',' + xs[1];"
      "  });"
      "}, 50);"
      "</script>";

  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free;
  hk.mod_fetch = mock_e07_fetch;
  hk.worker_fetch = mock_e07_fetch;
  CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "e07 parse");
  CHECK(j2_init(&g_vm, &g_dom, "https://app.local/app_game.html", &hk) == 0, "e07 init");
  CHECK(j2_tick(&g_vm, 10u) >= 0, "e07 pre-tick");
  CHECK(j2_run_page_scripts(&g_vm) == 0, "e07 run");
  CHECK(j2_tick(&g_vm, 75u) >= 0, "e07 tick");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "out", 3u), buf, sizeof(buf));
  buf[n] = '\0';
  fprintf(stderr, "[test_wave2_parity] e07 out='%s'\n", buf);
  CHECK(strcmp(buf, "A(shared-v1,1)+B(2);A(shared-v1,3)|B(4);1;true;true;true;http://sec.local") == 0,
        "e07 cyclic modules + CE shadowRoot + USP");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "wk", 2u), buf, sizeof(buf));
  buf[n] = '\0';
  fprintf(stderr, "[test_wave2_parity] e07 wk='%s'\n", buf);
  CHECK(strcmp(buf, "5050:100:true") == 0, "e07 worker");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "raf", 3u), buf, sizeof(buf));
  buf[n] = '\0';
  CHECK(strcmp(buf, "RAF_OK") == 0, "e07 rAF");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "e08", 3u), buf, sizeof(buf));
  buf[n] = '\0';
  fprintf(stderr, "[test_wave2_parity] e08='%s'\n", buf);
  CHECK(strcmp(buf, "10:75:true:1,2") == 0, "e08 performance.now + Promise.all");
  j2_destroy(&g_vm);
}

static void test_e02_inline_before_and_table_row_h(void) {
  const char *css =
      "body { margin: 0; font-size: 12px; }"
      ".before-tag::before { content: '[BEFORE] '; color: #0369a1; font-weight: 700; }"
      "table { width: 240px; border-collapse: collapse; }"
      "td { border: 1px solid #cbd5e1; padding: 3px 6px; }";
  const char *html =
      "<p><span class='before-tag'>ok</span></p>"
      "<table><tbody><tr>"
      "<td id='c1'>A</td>"
      "<td id='c2'>OK:C-&gt;M leak=undefined wrapped extra</td>"
      "</tr></tbody></table>";
  size_t c1, c2, i;
  int found_before = 0;
  int32_t h1 = -1, h2 = -1, c2_rect_bot = -1, c2_text_bot = -1;

  memset(&g_sheet, 0, sizeof(g_sheet));
  memset(&g_tree, 0, sizeof(g_tree));
  memset(&g_dl, 0, sizeof(g_dl));
  CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "e02 parse");
  CHECK(capy_style_parse(&g_sheet, css, strlen(css)) == 1, "e02 css parse");
  CHECK(capy_style_compute(&g_dom, &g_sheet, &g_tree) == 0, "e02 css compute");
  CHECK(capy_layout_px_ex(&g_dom, &g_tree, "https://app.local/", 320, 480,
                          NULL, NULL, NULL, NULL, &g_dl) == 0, "e02 layout");
  c1 = capy_dom_find_by_id(&g_dom, "c1", 2u);
  c2 = capy_dom_find_by_id(&g_dom, "c2", 2u);
  for (i = 0u; i < g_dl.node_count; ++i) {
    const struct capy_dl_px_node *dn = &g_dl.nodes[i];
    if (dn->kind == CAPY_DL_PX_TEXT && dn->text_len >= 8u &&
        memcmp(g_dl.strings + dn->text_off, "[BEFORE]", 8u) == 0) {
      found_before = 1;
    }
    if (dn->kind == CAPY_DL_PX_RECT && dn->dom_node == c1) h1 = dn->h;
    if (dn->kind == CAPY_DL_PX_RECT && dn->dom_node == c2) {
      h2 = dn->h;
      c2_rect_bot = dn->y + dn->h;
    }
    if (dn->kind == CAPY_DL_PX_TEXT && dn->dom_node != CAPY_DOM_NONE &&
        g_dom.nodes[dn->dom_node].parent == c2) {
      if (dn->y + dn->h > c2_text_bot) c2_text_bot = dn->y + dn->h;
    }
  }
  CHECK(found_before == 1, "e02 inline ::before emitted");
  CHECK(h1 > 0 && h2 > 0 && h1 == h2, "e02 table sibling cells equalized");
  CHECK(c2_text_bot > 0 && c2_text_bot <= c2_rect_bot, "e02 wrapped td text fits inside cell rect");
}

static struct {
  int can_play_calls;
  int create_calls;
  int is_supp_calls;
  int add_buf_calls;
  int append_calls;
  size_t append_len;
  uint8_t append_bytes[8];
  int end_calls;
  int revoke_calls;
  char revoked_url[64];
} g_mse;

static const char *mock_can_play(void *ctx, const char *mime) {
  (void)ctx;
  g_mse.can_play_calls++;
  return strstr(mime, "mp4") ? "probably" : "";
}
static int mock_mse_create(void *ctx, uint32_t *out_id, char *out_url, size_t cap) {
  (void)ctx;
  g_mse.create_calls++;
  *out_id = 7u;
  if (cap > 16u) strcpy(out_url, "blob:host-mse/7");
  return 0;
}
static int mock_mse_is_supp(void *ctx, const char *mime) {
  (void)ctx;
  g_mse.is_supp_calls++;
  return strstr(mime, "avc1") != NULL;
}
static int mock_mse_add_buf(void *ctx, uint32_t src_id, const char *mime, int *out_sb_idx) {
  (void)ctx;
  g_mse.add_buf_calls++;
  if (src_id != 7u || !strstr(mime, "mp4")) return -1;
  *out_sb_idx = 2;
  return 0;
}
static int mock_mse_append(void *ctx, uint32_t src_id, int sb_idx,
                           const uint8_t *data, size_t len) {
  (void)ctx;
  if (src_id != 7u || sb_idx != 2 || !data) return -1;
  g_mse.append_calls++;
  g_mse.append_len = len;
  if (len <= sizeof(g_mse.append_bytes)) memcpy(g_mse.append_bytes, data, len);
  return 0;
}
static int mock_mse_end(void *ctx, uint32_t src_id) {
  (void)ctx;
  if (src_id != 7u) return -1;
  g_mse.end_calls++;
  return 0;
}
static int mock_mse_revoke(void *ctx, const char *url) {
  (void)ctx;
  g_mse.revoke_calls++;
  if (url) strncpy(g_mse.revoked_url, url, sizeof(g_mse.revoked_url) - 1u);
  return 0;
}

static void test_e05_mse_hooks(void) {
  struct j2_hooks hk;
  char buf[256];
  size_t n;
  const char *html =
      "<video id='v'></video><div id='out'></div>"
      "<script>"
      "const vp = document.getElementById('v');"
      "const mime = 'video/mp4; codecs=\"avc1.42E01E\"';"
      "const cp = vp.canPlayType('video/mp4');"
      "const sup = MediaSource.isTypeSupported(mime);"
      "const ms = new MediaSource();"
      "const u = URL.createObjectURL(ms);"
      "ms.addEventListener('sourceopen', async () => {"
      "  const sb = ms.addSourceBuffer(mime);"
      "  await new Promise((res, rej) => {"
      "    sb.addEventListener('updateend', res, { once: true });"
      "    sb.addEventListener('error', rej, { once: true });"
      "    sb.appendBuffer(new Uint8Array([1, 2, 3, 4]));"
      "  });"
      "  ms.endOfStream();"
      "  URL.revokeObjectURL(u);"
      "  document.getElementById('out').textContent = cp + ':' + sup + ':' + u + ':' + sb.updating + ':' + ms.readyState;"
      "}, { once: true });"
      "</script>";

  memset(&g_mse, 0, sizeof(g_mse));
  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free;
  hk.media_can_play = mock_can_play;
  hk.mse_create = mock_mse_create;
  hk.mse_is_supported = mock_mse_is_supp;
  hk.mse_add_buf = mock_mse_add_buf;
  hk.mse_append = mock_mse_append;
  hk.mse_end = mock_mse_end;
  hk.mse_revoke = mock_mse_revoke;
  CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "e05 parse");
  CHECK(j2_init(&g_vm, &g_dom, "https://app.local/video.html", &hk) == 0, "e05 init");
  CHECK(j2_run_page_scripts(&g_vm) == 0, "e05 run");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "out", 3u), buf, sizeof(buf));
  buf[n] = '\0';
  CHECK(strcmp(buf, "probably:true:blob:host-mse/7:false:ended") == 0, "e05 mse flow");
  CHECK(g_mse.can_play_calls == 1 && g_mse.is_supp_calls == 1 &&
        g_mse.create_calls == 1 && g_mse.add_buf_calls == 1 &&
        g_mse.append_calls == 1 && g_mse.append_len == 4u &&
        g_mse.append_bytes[0] == 1u && g_mse.append_bytes[3] == 4u &&
        g_mse.end_calls == 1 && g_mse.revoke_calls == 1 &&
        strcmp(g_mse.revoked_url, "blob:host-mse/7") == 0, "e05 all hooks invoked");
  j2_destroy(&g_vm);
}

static int g_sha_calls = 0;
static size_t g_sha_last_len = 0u;
static int mock_sha256(void *ctx, const uint8_t *data, size_t len, uint8_t out[32]) {
  size_t i;
  (void)ctx;
  g_sha_calls++;
  g_sha_last_len = len;
  for (i = 0u; i < 32u; ++i)
    out[i] = (uint8_t)((len + i + (data && len ? data[0] : 0u)) & 0xFFu);
  return 0;
}

static int g_media_err_code = 0;
static int mock_media_state(void *ctx, uint32_t node_id, const char *src,
                            struct j2_media_state *out) {
  (void)ctx; (void)node_id;
  if (!src || strstr(src, "clip.mp4") == NULL) return -1;
  out->ready_state = 4;
  out->current_time = 3.5;
  out->duration = 12.0;
  out->video_width = 320;
  out->video_height = 180;
  out->error_code = g_media_err_code;
  out->has_buffered = 1;
  out->buffered_start = 0.0;
  out->buffered_end = 6.25;
  return 0;
}

static int g_poll_fired = 0;
static int mock_fetch_poll(void *ctx, const struct j2_fetch_req *req,
                           struct j2_fetch_resp *resp) {
  (void)ctx;
  if (req->url && strstr(req->url, "mode=poll-abort")) {
    g_poll_fired = j2_pump_timers_abort(&g_vm, 200u);
    if (req->is_aborted && req->is_aborted(req->sig_ctx)) {
      resp->aborted = 1;
      return 0;
    }
  }
  resp->status = 200;
  resp->body = "ok";
  resp->body_len = 2u;
  return 0;
}

static void test_wave3_hooks(void) {
  struct j2_hooks hk;
  char buf[256];
  size_t n, noff = 0u, nlen = 0u, sc;
  const char *html =
      "<video id='vp' src='/clip.mp4'></video>"
      "<script id='ns' nonce='abc123'></script>"
      "<div id='out'></div><div id='str'></div><div id='vid'></div><div id='abp'></div>"
      "<script>"
      "document.getElementById('str').textContent ="
      "  String(42) + ':' + String(null) + ':' + String(true) + ':' + String.fromCharCode(65);"
      "const vp = document.getElementById('vp');"
      "document.getElementById('vid').textContent ="
      "  vp.readyState + ':' + vp.currentTime + ':' + vp.duration + ':' +"
      "  vp.videoWidth + 'x' + vp.videoHeight + ':' + (vp.error === null) + ':' +"
      "  vp.buffered.length + ':' + vp.buffered.start(0) + ':' + vp.buffered.end(0);"
      "async function run() {"
      "  const u8 = new Uint8Array([10, 20, 30]);"
      "  const d1 = new Uint8Array(await crypto.subtle.digest('SHA-256', u8));"
      "  const ab = new Uint8Array([10, 20, 30]).buffer;"
      "  const d2 = new Uint8Array(await crypto.subtle.digest({ name: 'sha-256' }, ab));"
      "  let md5Err = '';"
      "  try { await crypto.subtle.digest('MD5', u8); } catch (e) { md5Err = e.name; }"
      "  document.getElementById('out').textContent ="
      "    d1.byteLength + ':' + d1[0] + ':' + d2[31] + ':' + md5Err;"
      "  const ac = new AbortController();"
      "  let reentErr = '';"
      "  setTimeout(() => {"
      "    ac.abort();"
      "    fetch('/inner').catch((e) => { reentErr = e.name; });"
      "  }, 180);"
      "  let aborted = false;"
      "  try { await fetch('/dl?mode=poll-abort', { signal: ac.signal }); } catch (e) { aborted = (e && e.name === 'AbortError'); }"
      "  document.getElementById('abp').textContent = aborted + ':' + ac.signal.aborted;"
      "}"
      "run();"
      "</script>";

  g_sha_calls = 0; g_sha_last_len = 0u; g_media_err_code = 0; g_poll_fired = 0;
  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free;
  hk.sha256 = mock_sha256;
  hk.media_get_state = mock_media_state;
  hk.fetch_ex = mock_fetch_poll;
  CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "w3 parse");
  sc = capy_dom_find_by_id(&g_dom, "ns", 2u);
  CHECK(sc != CAPY_DOM_NONE && capy_dom_find_attr(&g_dom, &g_dom.nodes[sc], "nonce", &noff, &nlen) &&
        nlen == 6u && memcmp(g_dom.strings + noff, "abc123", 6u) == 0, "w3 dom preserves script nonce");
  CHECK(j2_init(&g_vm, &g_dom, "https://app.local/", &hk) == 0, "w3 init");
  CHECK(j2_run_page_scripts(&g_vm) == 0, "w3 run");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "str", 3u), buf, sizeof(buf));
  buf[n] = '\0';
  CHECK(strcmp(buf, "42:null:true:A") == 0, "w3 callable String + fromCharCode");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "vid", 3u), buf, sizeof(buf));
  buf[n] = '\0';
  fprintf(stderr, "[w3] vid='%s' err='%s'\n", buf, g_vm.last_error);
  CHECK(strcmp(buf, "4:3.5:12:320x180:true:1:0:6.25") == 0, "w3 video DOM state");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "out", 3u), buf, sizeof(buf));
  buf[n] = '\0';
  fprintf(stderr, "[w3] out='%s' sha_calls=%d last_len=%lu\n", buf, g_sha_calls, (unsigned long)g_sha_last_len);
  CHECK(g_sha_calls == 2 && g_sha_last_len == 3u && strcmp(buf, "32:13:44:NotSupportedError") == 0,
        "w3 crypto.subtle.digest SHA-256 + reject MD5");
  n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "abp", 3u), buf, sizeof(buf));
  buf[n] = '\0';
  fprintf(stderr, "[w3] abp='%s' poll_fired=%d\n", buf, g_poll_fired);
  CHECK(g_poll_fired == 1 && strcmp(buf, "true:true") == 0, "w3 j2_pump_timers_abort");
  j2_destroy(&g_vm);

  /* crypto.subtle.digest rejects with NotSupportedError when hooks.sha256 == NULL; video error.code */
  g_media_err_code = 2;
  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free; hk.media_get_state = mock_media_state;
  {
    const char *h2 =
        "<video id='vp' src='/clip.mp4'></video><div id='o'></div>"
        "<script>(async()=>{let e='';try{await crypto.subtle.digest('SHA-256',new Uint8Array([1]));}catch(x){e=x.name;}"
        "document.getElementById('o').textContent=e+':'+document.getElementById('vp').error.code;})();</script>";
    CHECK(capy_html_parse_mode(h2, strlen(h2), &g_dom, 1) == CAPY_DOM_OK, "w3b parse");
    CHECK(j2_init(&g_vm, &g_dom, "https://app.local/", &hk) == 0, "w3b init");
    CHECK(j2_run_page_scripts(&g_vm) == 0, "w3b run");
    n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "o", 1u), buf, sizeof(buf));
    buf[n] = '\0';
    CHECK(strcmp(buf, "NotSupportedError:2") == 0, "w3b no sha256 hook + video error.code");
    j2_destroy(&g_vm);
  }

  /* Wave 4: exact E06 download.html SHA-256 hex snippet (Array.from(Uint8Array) + Number.toString(16) + padStart) */
  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free; hk.sha256 = mock_sha256;
  {
    const char *h4 =
        "<div id='hx'></div><div id='fx'></div>"
        "<script>(async()=>{const dig=await crypto.subtle.digest('SHA-256',new Uint8Array([97,98,99]));"
        "const hex=Array.from(new Uint8Array(dig)).map((b)=>b.toString(16).padStart(2,'0')).join('');"
        "document.getElementById('hx').textContent=hex;"
        "document.getElementById('fx').textContent=(3.14159).toFixed(2)+':'+Array.from(new Uint8Array([1,15]),(x)=>x.toString(16).padStart(2,'0')).join('');})();</script>";
    CHECK(capy_html_parse_mode(h4, strlen(h4), &g_dom, 1) == CAPY_DOM_OK, "w4 parse");
    CHECK(j2_init(&g_vm, &g_dom, "https://app.local/", &hk) == 0, "w4 init");
    CHECK(j2_run_page_scripts(&g_vm) == 0, "w4 run");
    n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "hx", 2u), buf, sizeof(buf));
    buf[n] = '\0';
    fprintf(stderr, "[w4] hex='%s'\n", buf);
    CHECK(strlen(buf) == 64u && strcmp(buf, "6465666768696a6b6c6d6e6f707172737475767778797a7b7c7d7e7f80818283") == 0,
          "w4 Array.from(Uint8Array)+toString(16)+padStart 64-hex");
    n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "fx", 2u), buf, sizeof(buf));
    buf[n] = '\0';
    CHECK(strcmp(buf, "3.14:010f") == 0, "w4 toFixed + Array.from mapFn");
    j2_destroy(&g_vm);
  }
}

int main(void) {
  test_e06_fetch_abort();
  test_e07_cyclic_ce_worker_e08();
  test_e02_inline_before_and_table_row_h();
  test_e05_mse_hooks();
  test_wave3_hooks();
  printf("[test_wave2_parity] failures=%d\n", g_failures);
  return g_failures ? 1 : 0;
}
