/*
 * tests/test_p15_p17_js2.c — P15b-2g & P17b host ASan/UBSan test:
 * - `new Worker(url)` with isolated heap, structured-clone JSON postMessage,
 *   DataCloneError, infinite-loop step guard, and terminate().
 * - Dynamic `import()` + `<script type="module">` single-eval sharing.
 * - Live `getComputedStyle(el[, pseudo])` via attached style_sheet/tree after
 *   className / classList / attribute / style mutations.
 * - Cooperative yield interval, total_steps accumulation, j2_request_abort().
 * - P17b UTF-16 DOM offsets, Range/Selection across nodes, Shift+Arrow,
 *   cancelable beforeinput/input, and undo/redo stack.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "capy_js2.h"
#include "css_style.h"
#include "dom.h"

static struct capy_dom_doc g_dom;
static struct capy_style_sheet g_sheet;
static struct capy_style_tree g_tree;
static struct j2_vm g_vm;
static int g_failures = 0;
static int g_yield_hits = 0;
static int g_abort_after = 0;

#define CHECK(cond, msg)                                                      \
  do {                                                                        \
    if (!(cond)) {                                                            \
      fprintf(stderr, "FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__);       \
      g_failures++;                                                           \
    }                                                                         \
  } while (0)

static void *h_alloc(void *ctx, size_t sz) { (void)ctx; return calloc(1u, sz ? sz : 1u); }
static void h_free(void *ctx, void *p, size_t sz) { (void)ctx; (void)sz; free(p); }

static void h_yield(void *ctx) {
  (void)ctx;
  g_yield_hits++;
  if (g_abort_after > 0 && g_yield_hits >= g_abort_after) {
    j2_request_abort(&g_vm);
  }
}

static int mock_fetch(void *ctx, const char *url, const char **out_src, size_t *out_len) {
  static const char wk_echo[] =
      "self.onmessage = function(e) {"
      "  if (typeof e.data === 'object' && e.data) {"
      "    e.data.n = e.data.n + 1;"
      "    postMessage({ ok: true, n: e.data.n, dom: typeof document });"
      "  } else { postMessage('str:' + e.data); }"
      "};";
  static const char wk_spin[] = "while (true) {}";
  static const char mod_shared[] =
      "window.__mruns = (window.__mruns || 0) + 1;"
      "export const VAL = 41;";
  static const char mod_dyn[] =
      "import { VAL } from './shared.js';"
      "export const ANS = VAL + 1;";
  (void)ctx;
  if (strcmp(url, "https://app.local/wk.js") == 0) {
    *out_src = wk_echo; *out_len = sizeof(wk_echo) - 1u; return 0;
  }
  if (strcmp(url, "https://app.local/spin.js") == 0) {
    *out_src = wk_spin; *out_len = sizeof(wk_spin) - 1u; return 0;
  }
  if (strcmp(url, "https://app.local/shared.js") == 0) {
    *out_src = mod_shared; *out_len = sizeof(mod_shared) - 1u; return 0;
  }
  if (strcmp(url, "https://app.local/dyn.js") == 0) {
    *out_src = mod_dyn; *out_len = sizeof(mod_dyn) - 1u; return 0;
  }
  return -1;
}

int main(void) {
  struct j2_hooks hk;
  char buf[256];
  size_t n;

  memset(&hk, 0, sizeof(hk));
  hk.alloc = h_alloc;
  hk.free = h_free;
  hk.yield = h_yield;
  hk.mod_fetch = mock_fetch;
  hk.worker_fetch = mock_fetch;

  /* 1. new Worker() + dynamic import() + auto <script type="module">. */
  {
    const char *html =
        "<div id='out'></div><div id='wk'></div><div id='mod'></div>"
        "<script type='module'>"
        "import { VAL } from './shared.js';"
        "window.__staticVal = VAL;"
        "</script>"
        "<script>"
        "var obj = { n: 9 };"
        "var w = new Worker('./wk.js');"
        "var wRes = '';"
        "w.onmessage = function(e) {"
        "  if (e.data && e.data.ok) { wRes = e.data.n + ':' + e.data.dom + ':' + obj.n; }"
        "};"
        "w.postMessage(obj);"
        "var clonedErr = false;"
        "try { w.postMessage(function(){}); } catch (e) { clonedErr = true; }"
        "var spinOk = false;"
        "try { var ws = new Worker('./spin.js'); spinOk = ws.terminated === true; } catch (e) { spinOk = true; }"
        "async function go() {"
        "  var m = await import('./dyn.js');"
        "  var m2 = await import('./shared.js');"
        "  document.getElementById('mod').textContent = m.ANS + ':' + m2.VAL + ':' + window.__mruns;"
        "}"
        "go();"
        "setTimeout(function() { w.terminate(); document.getElementById('wk').textContent = wRes + ':' + clonedErr + ':' + spinOk; }, 0);"
        "</script>";
    CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "parse p15");
    CHECK(j2_init(&g_vm, &g_dom, "https://app.local/index.html", &hk) == 0, "init p15");
    CHECK(j2_run_page_scripts(&g_vm) == 0, "run p15");
    (void)j2_tick(&g_vm, 10u);
    n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "wk", 2u), buf, sizeof(buf));
    buf[n] = '\0';
    fprintf(stderr, "[test_p15_p17_js2] wk='%s'\n", buf);
    CHECK(strcmp(buf, "10:undefined:9:true:true") == 0,
          "Worker structured-clone + mutation isolation + DataCloneError + spin guard");
    n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "mod", 3u), buf, sizeof(buf));
    buf[n] = '\0';
    fprintf(stderr, "[test_p15_p17_js2] mod='%s'\n", buf);
    CHECK(strcmp(buf, "42:41:1") == 0,
          "static module + dynamic import() share single-eval module instance");
    j2_destroy(&g_vm);
    CHECK(g_vm.gc_head == NULL && g_vm.gc_bytes == 0u, "zero GC leaks p15");
  }

  /* 2. Live getComputedStyle(el[, pseudo]) via j2_set_stylesheet + classList boundary fix. */
  {
    const char *css =
        ".card-big { display: flex; color: #010203; }"
        ".card { display: grid; color: #aa0000; }"
        ".card::before { content: \"TAG\"; display: block; }"
        "[data-on='1'] { opacity: 0.5; }";
    const char *html =
        "<div id='x' class='card-big'>X</div><div id='o'></div>"
        "<script>"
        "var el = document.getElementById('x');"
        "var d1 = getComputedStyle(el).display;"
        "el.classList.add('card');"
        "var s2 = getComputedStyle(el);"
        "var pre = getComputedStyle(el, '::before').content;"
        "el.setAttribute('data-on', '1');"
        "var op = getComputedStyle(el).opacity;"
        "document.getElementById('o').textContent = d1 + '|' + s2.display + '|' + pre + '|' + op;"
        "</script>";
    CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "parse cs");
    capy_style_sheet_init(&g_sheet, 1280u, 720u, 0);
    CHECK(capy_style_parse(&g_sheet, css, strlen(css)) == 1, "parse css");
    CHECK(j2_init(&g_vm, &g_dom, "https://cs.local/", &hk) == 0, "init cs");
    j2_set_stylesheet(&g_vm, &g_sheet, &g_tree);
    CHECK(j2_run_page_scripts(&g_vm) == 0, "run cs");
    n = capy_dom_get_text(&g_dom, capy_dom_find_by_id(&g_dom, "o", 1u), buf, sizeof(buf));
    buf[n] = '\0';
    fprintf(stderr, "[test_p15_p17_js2] cs='%s' recomputes=%llu\n",
            buf, (unsigned long long)g_vm.style_recompute_count);
    CHECK(strcmp(buf, "flex|grid|TAG|0.5") == 0,
          "live getComputedStyle + classList exact token + ::before + attr mutation");
    CHECK(g_vm.style_recompute_count >= 3u, "recomputed on style tree mutations");
    j2_destroy(&g_vm);
    CHECK(g_vm.gc_head == NULL && g_vm.gc_bytes == 0u, "zero GC leaks cs");
  }

  /* 3. Cooperative yield & abort accounting. */
  {
    struct j2_val rv;
    g_yield_hits = 0;
    g_abort_after = 3;
    CHECK(j2_init(&g_vm, NULL, "https://y.local/", &hk) == 0, "init yield");
    g_vm.yield_interval = 64u;
    g_vm.max_steps = 100000u;
    CHECK(j2_eval(&g_vm, "var k = 0; while (true) { k++; }", 32u, &rv) != 0,
          "yield abort stops infinite loop");
    CHECK(g_yield_hits >= 3 && g_vm.yield_count >= 3u && g_vm.total_steps >= 192u,
          "yield_count and total_steps accounted");
    j2_destroy(&g_vm);
    CHECK(g_vm.gc_head == NULL && g_vm.gc_bytes == 0u, "zero GC leaks yield");
    g_abort_after = 0;
  }

  /* 4. P17b editing: UTF-16 offsets, cross-node Range/Selection, cancelable beforeinput, undo/redo. */
  {
    const char *html =
        "<div id='ed' contenteditable='true'><span id='s1'>a\xC3\xA7\xF0\x9F\x98\x80</span>"
        "<b id='s2'>XY</b></div>"
        "<script>"
        "var ed = document.getElementById('ed');"
        "var s1 = document.getElementById('s1');"
        "var s2 = document.getElementById('s2');"
        "var rg = document.createRange();"
        "rg.setStart(s1, 1); rg.setEnd(s2, 1);"
        "var sel = window.getSelection(); sel.removeAllRanges(); sel.addRange(rg);"
        "var log = []; var block = false;"
        "ed.addEventListener('beforeinput', function(e) {"
        "  log.push('B:' + e.inputType + ':' + e.cancelable);"
        "  if (block) e.preventDefault();"
        "});"
        "ed.addEventListener('input', function(e) { log.push('I:' + e.inputType); });"
        "</script>";
    size_t ed, s1, s2;
    struct j2_val v;
    CHECK(capy_html_parse_mode(html, strlen(html), &g_dom, 1) == CAPY_DOM_OK, "parse edit");
    CHECK(j2_init(&g_vm, &g_dom, "https://ed.local/", &hk) == 0, "init edit");
    CHECK(j2_run_page_scripts(&g_vm) == 0, "run edit");
    CHECK(j2_utf16_len("a\xC3\xA7\xF0\x9F\x98\x80", 7u) == 4u,
          "UTF-16 length: ASCII(1)+BMP(1)+emoji(2)=4");
    CHECK(j2_utf16_to_utf8_off("a\xC3\xA7\xF0\x9F\x98\x80", 7u, 2u) == 3u,
          "UTF-16 offset 2 -> UTF-8 byte 3");
    CHECK(strcmp(g_vm.selection_text, "\xC3\xA7\xF0\x9F\x98\x80X") == 0,
          "cross-node Range/Selection reads ç😀X");
    CHECK(j2_eval(&g_vm, "window.getSelection().anchorOffset === 1 && window.getSelection().focusOffset === 1",
                  strlen("window.getSelection().anchorOffset === 1 && window.getSelection().focusOffset === 1"), &v) == 0 &&
          j2_to_bool(v), "Selection anchorOffset/focusOffset in UTF-16");

    ed = capy_dom_find_by_id(&g_dom, "ed", 2u);
    s1 = capy_dom_find_by_id(&g_dom, "s1", 2u);
    s2 = capy_dom_find_by_id(&g_dom, "s2", 2u);
    (void)s1;
    j2_edit_focus(&g_vm, s2);
    CHECK(j2_edit_text(&g_vm, "Z", 1u, 0) == 1, "insert Z");
    capy_dom_get_text(&g_dom, s2, buf, sizeof(buf));
    CHECK(strcmp(buf, "XYZ") == 0, "inserted Z at end (matches test_js_v2.c:244)");
    CHECK(j2_edit_undo(&g_vm) == 1, "undo Z");
    capy_dom_get_text(&g_dom, s2, buf, sizeof(buf));
    CHECK(strcmp(buf, "XY") == 0, "undo restored XY");
    CHECK(j2_edit_redo(&g_vm) == 1, "redo Z");
    capy_dom_get_text(&g_dom, s2, buf, sizeof(buf));
    CHECK(strcmp(buf, "XYZ") == 0, "redo restored XYZ");
    /* Cancelable beforeinput blocks mutation. */
    (void)j2_eval(&g_vm, "block = true;", 13u, &v);
    CHECK(j2_edit_text(&g_vm, "!", 1u, 0) == 0, "beforeinput preventDefault cancels edit");
    capy_dom_get_text(&g_dom, s2, buf, sizeof(buf));
    CHECK(strcmp(buf, "XYZ") == 0, "DOM unchanged when beforeinput prevented");
    CHECK(j2_edit_undo(&g_vm) == 0, "undo also canceled when beforeinput prevented");
    (void)j2_eval(&g_vm, "block = false;", 14u, &v);
    /* Shift+ArrowLeft across leaf boundary selects Z then Y then X then emoji. */
    g_vm.sel_has_range = 0;
    CHECK(j2_edit_shift_arrow(&g_vm, 0) == 1 &&
          j2_edit_shift_arrow(&g_vm, 0) == 1 &&
          j2_edit_shift_arrow(&g_vm, 0) == 1 &&
          j2_edit_shift_arrow(&g_vm, 0) == 1 &&
          j2_edit_shift_arrow(&g_vm, 0) == 1, "Shift+ArrowLeft crosses leaf boundary");
    CHECK(strcmp(g_vm.selection_text, "\xF0\x9F\x98\x80XYZ") == 0,
          "cross-leaf Shift+ArrowLeft selection text");
    (void)ed;
    CHECK(j2_eval(&g_vm, "log.join(',').includes('B:insertText:true,I:insertText')", 56u, &v) == 0 &&
          j2_to_bool(v), "beforeinput/input fired with cancelable=true");
    {
      const char *us = "var u = new URLSearchParams('?sec=http%3A%2F%2F127.0.0.1%3A8080&msg=a+b&bad=%ZZ'); u.get('sec') + '|' + u.get('msg') + '|' + u.get('bad');";
      CHECK(j2_eval(&g_vm, us, strlen(us), &v) == 0 && v.kind == J2_STR &&
            strcmp(((struct j2_str *)v.u.ptr)->data, "http://127.0.0.1:8080|a b|%ZZ") == 0,
            "URLSearchParams decodes %XX and +");
    }
    j2_destroy(&g_vm);
    CHECK(g_vm.gc_head == NULL && g_vm.gc_bytes == 0u, "zero GC leaks edit");
  }

  printf("[test_p15_p17_js2] failures=%d\n", g_failures);
  return g_failures ? 1 : 0;
}
