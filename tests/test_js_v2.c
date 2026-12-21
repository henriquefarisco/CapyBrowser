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

static struct capy_dom_doc g_dom;
static struct j2_vm g_vm;

int main(void) {
  struct capy_test_ctx tc = {0, 0};
  struct j2_hooks hk;
  const char *html =
      "<html><body>"
      "<div class=\"badge\">1</div><div class=\"badge\">2</div>"
      "<div class=\"badge\">3</div><div class=\"badge\">4</div>"
      "<ul id=\"results\"></ul>"
      "<div id=\"sum\"></div>"
      "<div id=\"fb\"></div>"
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
      "const c4 = x === 1 && rest.length === 2 && (obj?.a?.b ?? 0) === 42 && (obj?.z?.b ?? 99) === 99;"
      "const parsed = JSON.parse(JSON.stringify({ k: 'ok', n: 7 }));"
      "const c5 = parsed.n === 7 && /^capy-\\d+$/.test('capy-2026');"
      "const list = document.querySelectorAll('.badge');"
      "const c6 = list && list.length === 4;"
      "localStorage.setItem('capy_acid', 'ok');"
      "const c7 = localStorage.getItem('capy_acid') === 'ok';"
      "const cv = document.getElementById('cv');"
      "const ctx = cv.getContext('2d');"
      "ctx.fillStyle = '#14b8a6'; ctx.fillRect(10, 10, 40, 40);"
      "const c8 = true;"
      "let c9 = false;"
      "async function loadApi() {"
      "  const r = await fetch('/api/data');"
      "  const j = await r.json();"
      "  c9 = j && j.engine === 'CapyOS';"
      "  document.getElementById('fb').textContent = c9 ? 'FETCH_OK' : 'FETCH_FAIL';"
      "}"
      "loadApi();"
      "const m = new Map(); m.set('a', 99); const c10 = m.get('a') === 99;"
      "let cp = 0; new Promise((res) => res(42)).then((v) => { cp += v; });"
      "Promise.resolve(7).then((v) => { cp += v; });"
      "const c11 = typeof Promise === 'function' && cp === 49 && typeof Date === 'function' && Date.now() >= 0;"
      "const all = [c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11].filter((v) => v).length;"
      "document.getElementById('sum').textContent = `${all}/11`;"
      "document.getElementById('results').innerHTML = '<li class=\"ok\">DONE</li>';"
      "console.log('C', c1,c2,c3,c4,c5,c6,c7,c8,c9,c10,c11);"
      "console.log('SUMMARY', all);"
      "</script></body></html>";
  char buf[128];
  size_t n;

  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc; hk.free = h_free;
  hk.fetch = h_fetch; hk.storage_get = h_sget; hk.storage_set = h_sset;
  hk.query_all = h_query;

  CAPY_TEST_CHECK(&tc, capy_html_parse(html, strlen(html), &g_dom) == CAPY_DOM_OK);
  CAPY_TEST_CHECK(&tc, j2_init(&g_vm, &g_dom, "https://acid.local/", &hk) == 0);
  (void)j2_run_page_scripts(&g_vm);

  {
    size_t sum_id = capy_dom_find_by_id(&g_dom, "sum", 3u);
    size_t fb_id = capy_dom_find_by_id(&g_dom, "fb", 2u);
    size_t res_id = capy_dom_find_by_id(&g_dom, "results", 7u);
    size_t cv_id = capy_dom_find_by_id(&g_dom, "cv", 2u);
    const struct capy_js_canvas *cv = j2_get_canvas(&g_vm, cv_id);
    n = capy_dom_get_text(&g_dom, sum_id, buf, sizeof(buf)); buf[n] = '\0';
    fprintf(stderr, "[test_js_v2] sum='%s' console='%s'\n", buf, g_vm.console_log);
    CAPY_TEST_CHECK(&tc, strcmp(buf, "11/11") == 0);
    n = capy_dom_get_text(&g_dom, fb_id, buf, sizeof(buf)); buf[n] = '\0';
    CAPY_TEST_CHECK(&tc, strcmp(buf, "FETCH_OK") == 0);
    n = capy_dom_get_text(&g_dom, res_id, buf, sizeof(buf)); buf[n] = '\0';
    CAPY_TEST_CHECK(&tc, strcmp(buf, "DONE") == 0);
    CAPY_TEST_CHECK(&tc, cv != NULL && cv->pixels[15 * cv->width + 15] == 0xFF14B8A6u);
  }
  j2_destroy(&g_vm);
  return capy_test_report(&tc, "js_v2");
}
