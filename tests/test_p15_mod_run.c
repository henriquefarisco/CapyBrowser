/* P15b-2b: Tests ES <script type="module"> discovery, relative import/export,
 * diamond single-eval, cycle safety, scope isolation, CSP, and missing dep. */
#include "capy_js2_mod_run.h"
#include "dom.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;
#define CHECK(cond, msg)                                                      \
  do {                                                                        \
    if (!(cond)) {                                                            \
      fprintf(stderr, "FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__);       \
      g_failures++;                                                           \
    }                                                                         \
  } while (0)

static void *h_alloc(void *ctx, size_t sz) { (void)ctx; return malloc(sz); }
static void h_free(void *ctx, void *p, size_t sz) { (void)ctx; (void)sz; free(p); }

struct mod_file { const char *url; const char *body; };
static const struct mod_file k_files[] = {
    {"https://app.local/dir/shared.js",
     "window.__sharedRuns = (window.__sharedRuns || 0) + 1;\n"
     "export const BASE = 10;\n"
     "export default function mul(x) { return x * 2; }\n"},
    {"https://app.local/dir/a.js",
     "import mul, { BASE } from './shared.js';\n"
     "export const VA = mul(BASE);\n"},
    {"https://app.local/lib/b.js",
     "import * as sh from '../dir/shared.js';\n"
     "export const VB = sh.BASE + 5;\n"},
    {"https://app.local/dir/cyc_x.js",
     "import { yTag } from './cyc_y.js';\n"
     "export function xTag() { return 'X'; }\n"
     "window.__cyc = (window.__cyc || '') + xTag() + (typeof yTag);\n"},
    {"https://app.local/dir/cyc_y.js",
     "import { xTag } from './cyc_x.js';\n"
     "export function yTag() { return 'Y'; }\n"
     "window.__cyc = (window.__cyc || '') + yTag() + (typeof xTag);\n"},
    {"https://app.local/dir/broken.js",
     "import { nope } from './does_not_exist.js';\n"
     "window.__brokenRan = true;\n"
     "document.getElementById('bad').textContent = 'BROKEN';\n"},
};

static int mock_fetch(void *ctx, const char *url,
                      const char **out_src, size_t *out_len) {
  (void)ctx;
  for (size_t i = 0u; i < sizeof(k_files) / sizeof(k_files[0]); ++i) {
    if (strcmp(k_files[i].url, url) == 0) {
      *out_src = k_files[i].body;
      *out_len = strlen(k_files[i].body);
      return 0;
    }
  }
  return -1;
}

static int deny_inline(void *ctx) { (void)ctx; return 0; }

static struct capy_dom_doc g_dom;
static struct j2_vm g_vm;
static struct capy_mod_graph g_graph;

int main(void) {
  struct j2_hooks hk;
  char buf[128];
  size_t n;
  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc;
  hk.free = h_free;

  /* 1. Diamond + default + named + namespace + scope isolation + cycles. */
  {
    const char *html =
        "<!doctype html><html><body>"
        "<p id='out'></p><p id='bad'>SAFE</p>"
        "<script type='module'>"
        "import { VA } from './a.js';"
        "import { VB } from '../lib/b.js';"
        "import './cyc_x.js';"
        "const modSecret = 99;"
        "document.getElementById('out').textContent ="
        "  VA + ',' + VB + ',runs=' + window.__sharedRuns +"
        "  ',leak=' + (typeof window.modSecret) + ',cyc=' + window.__cyc;"
        "</script>"
        "<script type='module' src='./broken.js'></script>"
        "<template><script type='module'>"
        "document.getElementById('bad').textContent='TPL';"
        "</script></template>"
        "</body></html>";
    CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "parse html");
    CHECK(j2_init(&g_vm, &g_dom, "https://app.local/dir/index.html", &hk) == 0, "vm init");
    CHECK(j2_run_inline_scripts(&g_vm) == 0, "classic skips modules");
    n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "out", 3u), buf, sizeof(buf));
    buf[n] = '\0';
    CHECK(buf[0] == '\0', "classic did not run module");
    CHECK(j2_run_page_modules(&g_vm, "https://app.local/dir/index.html",
                              mock_fetch, NULL, NULL, &g_graph) == 1,
          "one valid entry module evaluated (broken skipped)");
    n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "out", 3u), buf, sizeof(buf));
    buf[n] = '\0';
    fprintf(stderr, "[test_p15_mod_run] out='%s'\n", buf);
    CHECK(strcmp(buf, "20,15,runs=1,leak=undefined,cyc=YundefinedXfunction") == 0,
          "diamond single-eval, relative resolution, scope isolation, cycle safe");
    n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "bad", 3u), buf, sizeof(buf));
    buf[n] = '\0';
    CHECK(strcmp(buf, "SAFE") == 0, "missing import + template module did not execute");
    CHECK(capy_mod_eval_count(&g_graph, "https://app.local/dir/shared.js") == 1u,
          "shared.js evaluated exactly once");
    j2_destroy(&g_vm);
    CHECK(g_vm.gc_head == NULL && g_vm.gc_bytes == 0u, "zero JS GC leaks");
  }

  /* 2. Inline CSP denial blocks inline module execution. */
  {
    const char *html =
        "<html><body><p id='csp'>OK</p>"
        "<script type='module'>document.getElementById('csp').textContent='FAIL';</script>"
        "</body></html>";
    CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "parse csp html");
    CHECK(j2_init(&g_vm, &g_dom, "https://app.local/dir/csp.html", &hk) == 0, "vm init csp");
    CHECK(j2_run_page_modules(&g_vm, "https://app.local/dir/csp.html",
                              mock_fetch, deny_inline, NULL, &g_graph) == 0,
          "CSP blocks inline module");
    n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "csp", 3u), buf, sizeof(buf));
    buf[n] = '\0';
    CHECK(strcmp(buf, "OK") == 0, "CSP preserved text");
    j2_destroy(&g_vm);
    CHECK(g_vm.gc_head == NULL && g_vm.gc_bytes == 0u, "zero JS GC leaks csp");
  }

  fprintf(stderr, "[test_p15_mod_run] failures=%d\n", g_failures);
  return g_failures ? 1 : 0;
}
