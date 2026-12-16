/*
 * Tests for interactive web features: meta-refresh, form collection & submit,
 * interactive layout/display-list nodes (input/button/canvas/hr/download),
 * CapyJS language upgrades (floats/arrays/objects/arrows/Math/switch/do-while),
 * persistent live Canvas 2D game runtime, controlled redirects, and sandbox /
 * anti-fingerprinting enforcement.
 */

#include "capy_js.h"
#include "capy_test.h"
#include "display_list.h"
#include "dom.h"
#include "forms.h"
#include "page_render.h"

#include <stdio.h>
#include <string.h>

static struct capy_dom_doc g_doc;
static struct capy_page g_page;
static struct capy_js_runtime g_rt;
static struct capy_dom_form_info g_form;

static void check(struct capy_test_ctx *ctx, const char *name, int ok) {
  ctx->checks++;
  if (!ok) {
    ctx->failures++;
    fprintf(stderr, "[FAIL] %s\n", name);
  }
}

static void test_meta_refresh(struct capy_test_ctx *ctx) {
  unsigned int delay = 99u;
  char url[256];

  /* Basic 0;url=... */
  {
    static const char h[] =
        "<html><head><meta http-equiv=\"refresh\" "
        "content=\"0;url=https://www.google.com/search?q=capy\"></head></html>";
    capy_html_parse(h, sizeof(h) - 1u, &g_doc);
    check(ctx, "meta refresh basic parsed",
          capy_dom_find_meta_refresh(&g_doc, &delay, url, sizeof(url)) == 1 &&
              delay == 0u &&
              strcmp(url, "https://www.google.com/search?q=capy") == 0);
  }

  /* Case-insensitive, quoted, entities, relative URL */
  {
    static const char h[] =
        "<html><head><META HTTP-EQUIV=\" Refresh \" "
        "CONTENT=\" 5 ; URL=' /next?a=1&amp;b=2 '\"></head></html>";
    capy_html_parse(h, sizeof(h) - 1u, &g_doc);
    check(ctx, "meta refresh case-insensitive quoted relative",
          capy_dom_find_meta_refresh(&g_doc, &delay, url, sizeof(url)) == 1 &&
              delay == 5u && strcmp(url, "/next?a=1&b=2") == 0);
  }

  /* Comma separator + bare URL without url= prefix */
  {
    static const char h[] =
        "<html><head><meta http-equiv=\"refresh\" content=\"2.5, /go\"></head></html>";
    capy_html_parse(h, sizeof(h) - 1u, &g_doc);
    check(ctx, "meta refresh comma + fractional + no url=",
          capy_dom_find_meta_refresh(&g_doc, &delay, url, sizeof(url)) == 1 &&
              delay == 2u && strcmp(url, "/go") == 0);
  }

  /* Self-refresh without URL returns 0 */
  {
    static const char h[] =
        "<html><head><meta http-equiv=\"refresh\" content=\"10\"></head></html>";
    capy_html_parse(h, sizeof(h) - 1u, &g_doc);
    check(ctx, "meta self-refresh without url ignored",
          capy_dom_find_meta_refresh(&g_doc, &delay, url, sizeof(url)) == 0);
  }

  /* Dangerous schemes blocked */
  {
    static const char *const bad[] = {
        "<meta http-equiv=\"refresh\" content=\"0;url=javascript:alert(1)\">",
        "<meta http-equiv=\"refresh\" content=\"0;url=file:///etc/passwd\">",
        "<meta http-equiv=\"refresh\" content=\"0;url=data:text/html,hi\">",
        "<meta http-equiv=\"refresh\" content=\"0;url=vbscript:bad\">",
        "<meta http-equiv=\"refresh\" content=\"0;url=blob:https://x/1\">"};
    size_t i;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
      capy_html_parse(bad[i], strlen(bad[i]), &g_doc);
      check(ctx, "meta refresh dangerous scheme rejected",
            capy_dom_find_meta_refresh(&g_doc, &delay, url, sizeof(url)) == 0);
    }
  }

  /* Too-small output buffer fails closed */
  {
    static const char h[] =
        "<meta http-equiv=\"refresh\" content=\"0;url=https://example.com/long\">";
    char tiny[8];
    capy_html_parse(h, sizeof(h) - 1u, &g_doc);
    check(ctx, "meta refresh small cap fails closed",
          capy_dom_find_meta_refresh(&g_doc, &delay, tiny, sizeof(tiny)) == 0 &&
              tiny[0] == '\0');
  }
}

static void test_forms_and_interactive_displaylist(struct capy_test_ctx *ctx) {
  static const char google_html[] =
      "<!doctype html><html><body>"
      "<form id=\"sf\" action=\"/search\" method=\"GET\">"
      "<input id=\"qbox\" type=\"search\" name=\"q\" placeholder=\"Pesquisar\" value=\"CapyOS\">"
      "<input type=\"hidden\" name=\"hl\" value=\"pt-BR\">"
      "<input type=\"checkbox\" name=\"safe\" checked>"
      "<input type=\"checkbox\" name=\"off\" value=\"1\">"
      "<input type=\"submit\" name=\"btnK\" value=\"Pesquisa Google\">"
      "<button id=\"btn\" type=\"submit\">Go</button>"
      "</form>"
      "<form id=\"pf\" action=\"/login\" method=\"POST\">"
      "<input id=\"pw\" type=\"password\" name=\"pw\" value=\"s3cr3t\">"
      "<textarea id=\"bio\" name=\"bio\" rows=\"3\" cols=\"30\">Hello bio</textarea>"
      "<select name=\"lang\"><option value=\"en\">EN</option>"
      "<option value=\"pt\" selected>PT</option></select>"
      "<input type=\"text\" name=\"ign\" value=\"x\" disabled>"
      "</form>"
      "<canvas id=\"cv\" width=\"320\" height=\"200\">no canvas</canvas>"
      "<hr>"
      "<a id=\"dl\" href=\"/pkg.bin\" download=\"capy.bin\">Download</a>"
      "</body></html>";
  struct capy_form_field ff[CAPY_DOM_FORM_MAX_FIELDS];
  struct capy_form_request req;
  size_t q_idx, btn_idx, pw_idx, i;
  int seen_search = 0, seen_hidden = 0, seen_cb = 0, seen_pw = 0, seen_ta = 0;
  int seen_btn_sub = 0, seen_btn_tag = 0, seen_canvas = 0, seen_hr = 0, seen_dl = 0;

  check(ctx, "interactive page_render ok",
        capy_page_render(google_html, sizeof(google_html) - 1u, NULL, 0u,
                         "https://www.google.com/", 80, &g_page) == CAPY_PAGE_OK);

  /* Display list verification */
  for (i = 0; i < g_page.display_list.node_count; i++) {
    const struct capy_dl_node *n = &g_page.display_list.nodes[i];
    if (n->kind == CAPY_DL_INPUT) {
      if (n->media_flags & CAPY_DL_INPUT_SEARCH) {
        seen_search = 1;
        check(ctx, "search input label/value/action",
              n->label_len == 9u &&
                  memcmp(g_page.display_list.strings + n->label_off, "Pesquisar", 9u) == 0 &&
                  n->text_len == 6u &&
                  memcmp(g_page.display_list.strings + n->text_off, "CapyOS", 6u) == 0 &&
                  n->url_len == strlen("https://www.google.com/search") &&
                  memcmp(g_page.display_list.strings + n->url_off,
                         "https://www.google.com/search", n->url_len) == 0);
      } else if (n->media_flags & CAPY_DL_INPUT_HIDDEN) {
        seen_hidden = 1;
        check(ctx, "hidden input takes 0 height", n->height == 0L);
      } else if ((n->media_flags & CAPY_DL_INPUT_CHECKBOX) &&
                 (n->media_flags & CAPY_DL_INPUT_CHECKED)) {
        seen_cb = 1;
      } else if (n->media_flags & CAPY_DL_INPUT_PASSWORD) {
        seen_pw = 1;
        check(ctx, "password input carries POST flag",
              (n->media_flags & CAPY_DL_NODE_FLAG_POST) != 0u);
      } else if (n->media_flags & CAPY_DL_INPUT_TEXTAREA) {
        seen_ta = 1;
        check(ctx, "textarea carries value text and height",
              n->text_len == 9u &&
                  memcmp(g_page.display_list.strings + n->text_off, "Hello bio", 9u) == 0 &&
                  n->height == 3L);
      }
    } else if (n->kind == CAPY_DL_BUTTON) {
      if (n->text_len == strlen("Pesquisa Google") &&
          memcmp(g_page.display_list.strings + n->text_off, "Pesquisa Google",
                 n->text_len) == 0) {
        seen_btn_sub = 1;
        check(ctx, "submit input button has submit flag + action",
              (n->media_flags & CAPY_DL_NODE_FLAG_SUBMIT) != 0u && n->url_len > 0);
      } else if (n->text_len == 2u &&
                 memcmp(g_page.display_list.strings + n->text_off, "Go", 2u) == 0) {
        seen_btn_tag = 1;
      }
    } else if (n->kind == CAPY_DL_CANVAS) {
      seen_canvas = 1;
      check(ctx, "canvas 320x200 -> 40x13 cells + id",
            n->width == 40L && n->height == 13L && n->label_len == 2u &&
                memcmp(g_page.display_list.strings + n->label_off, "cv", 2u) == 0);
    } else if (n->kind == CAPY_DL_HR) {
      seen_hr = 1;
      check(ctx, "hr height == 1", n->height == 1L);
    } else if (n->kind == CAPY_DL_LINK &&
               (n->media_flags & CAPY_DL_NODE_FLAG_DOWNLOAD)) {
      seen_dl = 1;
      check(ctx, "download link label preserved",
            n->label_len == 8u &&
                memcmp(g_page.display_list.strings + n->label_off, "capy.bin", 8u) == 0);
    }
  }
  check(ctx, "all interactive DL node kinds emitted",
        seen_search && seen_hidden && seen_cb && seen_pw && seen_ta &&
            seen_btn_sub && seen_btn_tag && seen_canvas && seen_hr && seen_dl);

  /* Form collection -> capy_form_submit (GET) */
  q_idx = capy_dom_find_by_id(&g_page.dom, "qbox", 4u);
  btn_idx = capy_dom_find_by_id(&g_page.dom, "btn", 3u);
  check(ctx, "collect GET form fields from input",
        capy_dom_collect_form_fields(&g_page.dom, q_idx, btn_idx, &g_form) == 1 &&
            g_form.is_post == 0 && strcmp(g_form.action, "/search") == 0 &&
            g_form.field_count == 3u);
  for (i = 0; i < g_form.field_count; i++) {
    ff[i].name = g_form.fields[i].name;
    ff[i].value = g_form.fields[i].value;
  }
  check(ctx, "GET capy_form_submit builds Google search URL",
        capy_form_submit(CAPY_FORM_GET, g_form.action, "https://www.google.com/",
                         ff, g_form.field_count, &req) == CAPY_FORM_OK &&
            strcmp(req.url,
                   "https://www.google.com/search?q=CapyOS&hl=pt-BR&safe=on") == 0);

  /* Form collection -> capy_form_submit (POST) */
  pw_idx = capy_dom_find_by_id(&g_page.dom, "pw", 2u);
  check(ctx, "collect POST form with textarea + select + skip disabled",
        capy_dom_collect_form_fields(&g_page.dom, pw_idx, CAPY_DOM_NONE, &g_form) == 1 &&
            g_form.is_post == 1 && g_form.field_count == 3u);
  for (i = 0; i < g_form.field_count; i++) {
    ff[i].name = g_form.fields[i].name;
    ff[i].value = g_form.fields[i].value;
  }
  check(ctx, "POST capy_form_submit encodes body",
        capy_form_submit(CAPY_FORM_POST, g_form.action, "https://www.google.com/",
                         ff, g_form.field_count, &req) == CAPY_FORM_OK &&
            strcmp(req.url, "https://www.google.com/login") == 0 &&
            strcmp(req.body, "pw=s3cr3t&bio=Hello+bio&lang=pt") == 0);
}

static void test_js_language_upgrades(struct capy_test_ctx *ctx) {
  static const char html[] = "<html><body><p id=\"out\"></p></body></html>";
  static const char script[] =
      "let f = 5 / 2; let g = 0.5 + 0.5;"
      "let arr = [10, 20, 30]; arr.push(40); let popped = arr.pop();"
      "let first = arr.shift(); arr.splice(1, 0, 25);"
      "let obj = {x: 3, y: 4}; obj['z'] = obj.x * obj.y;"
      "const add = (a, b) => a + b;"
      "const dbl = x => x * 2;"
      "const fn = function(v) { return v + 1; };"
      "let bits = ((5 & 3) | (1 << 3)) ^ 2; bits >>= 1;"
      "let m = 2; m *= 6; m /= 3; m %= 3;"
      "let dw = 0; do { dw++; } while (dw < 3);"
      "let sw = 0; switch (dw) { case 1: sw = 10; break; case 3: sw = 30; break; default: sw = 99; }"
      "let hyp = Math.round(Math.sqrt(Math.pow(3, 2) + Math.pow(4, 2)));"
      "let s0 = Math.round(Math.sin(Math.PI / 2) * 100);"
      "let c0 = Math.round(Math.cos(0) * 100);"
      "let pi = parseInt('0x10', 16); let pf = parseFloat('2.5');"
      "let rnd = Math.random();"
      "let okRnd = (rnd >= 0 && rnd < 1);"
      "document.getElementById('out').textContent = "
      "  f + '|' + g + '|' + popped + '|' + first + '|' + arr.join(',') + '|' + "
      "  obj.z + '|' + add(2,3) + '|' + dbl(4) + '|' + fn(6) + '|' + bits + '|' + "
      "  m + '|' + dw + '|' + sw + '|' + hyp + '|' + s0 + '|' + c0 + '|' + "
      "  pi + '|' + pf + '|' + okRnd;";
  struct capy_js_policy policy;
  struct capy_js_report rep;
  char out[256];

  capy_html_parse(html, sizeof(html) - 1u, &g_doc);
  capy_js_policy_init_default(&policy);
  check(ctx, "language upgrades script runs ok",
        capy_js_eval(&g_doc, script, sizeof(script) - 1u, &policy, &rep) ==
            CAPY_JS_OK);
  capy_dom_get_text(&g_doc, capy_dom_find_by_id(&g_doc, "out", 3u), out,
                    sizeof(out));
  check(ctx, "floats/arrays/objects/arrows/Math/switch/do-while exact output",
        strcmp(out, "2.5|1|40|10|20,25,30|12|5|8|7|5|1|3|30|5|100|100|16|2.5|true") ==
            0);
}

static void test_live_canvas_game_and_timers(struct capy_test_ctx *ctx) {
  static const char game_html[] =
      "<!doctype html><html><body>"
      "<canvas id=\"c\" width=\"160\" height=\"120\"></canvas>"
      "<p id=\"score\">0</p>"
      "<script>"
      "const cv = document.getElementById('c');"
      "const ctx = cv.getContext('2d');"
      "const scoreEl = document.getElementById('score');"
      "let snake = [{x: 2, y: 2}, {x: 1, y: 2}];"
      "let dx = 1, dy = 0, score = 0, clicks = 0, toFired = 0, ivCount = 0;"
      "window.addEventListener('keydown', (e) => {"
      "  e.preventDefault();"
      "  if (e.key === 'ArrowDown') { dx = 0; dy = 1; }"
      "  else if (e.key === 'ArrowRight') { dx = 1; dy = 0; }"
      "});"
      "cv.addEventListener('click', function(e) { clicks++; if (e.x > 0) score += 5; });"
      "let tid = setTimeout(() => { toFired = 1; }, 50);"
      "let iv = setInterval(() => { ivCount++; if (ivCount >= 3) clearInterval(iv); }, 30);"
      "function draw() {"
      "  ctx.fillStyle = '#102030';"
      "  ctx.fillRect(0, 0, 160, 120);"
      "  let head = {x: (snake[0].x + dx + 16) % 16, y: (snake[0].y + dy + 12) % 12};"
      "  snake.unshift(head); snake.pop();"
      "  score++;"
      "  ctx.fillStyle = '#00ff00';"
      "  for (let i = 0; i < snake.length; i++) {"
      "    ctx.fillRect(snake[i].x * 10, snake[i].y * 10, 10, 10);"
      "  }"
      "  ctx.fillStyle = 'red';"
      "  ctx.beginPath(); ctx.arc(100, 60, 8, 0, Math.PI * 2); ctx.fill();"
      "  ctx.save(); ctx.translate(4, 4); ctx.fillStyle = 'white';"
      "  ctx.fillText('S:' + score, 2, 12); ctx.restore();"
      "  scoreEl.textContent = 'S=' + score + ' C=' + clicks + ' T=' + toFired + ' I=' + ivCount + ' N=' + Date.now();"
      "  requestAnimationFrame(draw);"
      "}"
      "requestAnimationFrame(draw);"
      "</script></body></html>";
  struct capy_js_policy policy;
  struct capy_js_report rep;
  const struct capy_js_canvas *cv;
  size_t c_node, s_node;
  char score_txt[128];
  uint64_t t;
  int all_ticks_ok = 1;

  capy_html_parse(game_html, sizeof(game_html) - 1u, &g_doc);
  capy_js_policy_init_interactive(&policy);
  check(ctx, "runtime init ok",
        capy_js_runtime_init(&g_rt, &g_doc, &policy, "https://games.capy/") ==
            CAPY_JS_OK);
  check(ctx, "runtime run_scripts ok",
        capy_js_runtime_run_scripts(&g_rt, &rep) == CAPY_JS_OK &&
            rep.scripts_executed == 1u && rep.scripts_failed == 0u);

  c_node = capy_dom_find_by_id(&g_doc, "c", 1u);
  s_node = capy_dom_find_by_id(&g_doc, "score", 5u);

  /* Tick 1 (t=16ms): snake head moves (2,2)->(3,2) */
  check(ctx, "tick 1 ok", capy_js_runtime_tick(&g_rt, 16u, &rep) == CAPY_JS_OK);
  /* Keydown ArrowDown */
  check(ctx, "keydown ArrowDown ok",
        capy_js_runtime_dispatch_key(&g_rt, "keydown", "ArrowDown", 40, &rep) ==
            CAPY_JS_OK);
  /* Click on canvas */
  check(ctx, "mouse click on canvas ok",
        capy_js_runtime_dispatch_mouse(&g_rt, "click", 25, 25, 0, c_node, &rep) ==
            CAPY_JS_OK);
  /* Tick 2 (t=32ms): snake head moves (3,2)->(3,3) */
  check(ctx, "tick 2 ok", capy_js_runtime_tick(&g_rt, 32u, &rep) == CAPY_JS_OK);

  cv = capy_js_runtime_get_canvas(&g_rt, c_node);
  check(ctx, "canvas buffer present 160x120 & dirty",
        cv != NULL && cv->width == 160u && cv->height == 120u &&
            g_rt.canvas_dirty == 1 && g_rt.dom_dirty == 1);
  if (cv != NULL) {
    /* Background pixel at (150, 110) = #102030 */
    check(ctx, "canvas background color #102030",
          cv->pixels[110u * 160u + 150u] == 0xFF102030u);
    /* Snake head at grid (3,3) -> pixel (35, 35) = #00ff00 */
    check(ctx, "canvas snake head after ArrowDown = #00ff00",
          cv->pixels[35u * 160u + 35u] == 0xFF00FF00u);
    /* Red circle center at (100, 60) = #ff0000 */
    check(ctx, "canvas arc fill red circle at (100,60)",
          cv->pixels[60u * 160u + 100u] == 0xFFFF0000u);
  }

  /* Run 260 more frames (~4.2s) to prove GC prevents arena/object exhaustion */
  for (t = 48u; t <= 4208u; t += 16u) {
    if (capy_js_runtime_tick(&g_rt, t, &rep) != CAPY_JS_OK) {
      all_ticks_ok = 0;
      break;
    }
  }
  check(ctx, "260+ game frames complete cleanly under GC", all_ticks_ok);
  capy_dom_get_text(&g_doc, s_node, score_txt, sizeof(score_txt));
  /* 2 + 261 = 263 ticks + 5 click bonus = 268; clicks=1, toFired=1, ivCount=3 */
  check(ctx, "DOM score + timers + Date.now updated accurately",
        strcmp(score_txt, "S=268 C=1 T=1 I=3 N=4208") == 0);
}

static void test_redirects_and_anti_fingerprinting_sandbox(
    struct capy_test_ctx *ctx) {
  static const char html[] =
      "<html><body><canvas id=\"c\" width=\"64\" height=\"64\"></canvas>"
      "<p id=\"p\">x</p></body></html>";
  struct capy_js_policy policy;
  struct capy_js_report rep;
  char url[256];
  size_t i;

  capy_html_parse(html, sizeof(html) - 1u, &g_doc);
  capy_js_policy_init_interactive(&policy);
  check(ctx, "security runtime init ok",
        capy_js_runtime_init(&g_rt, &g_doc, &policy, "https://safe.example/") ==
            CAPY_JS_OK);

  /* Controlled safe redirect */
  check(ctx, "window.location.href safe relative redirect allowed",
        capy_js_runtime_eval(&g_rt, "window.location.href = '/results?q=1';",
                             37u, &rep) == CAPY_JS_OK &&
            g_rt.has_pending_redirect == 1);
  check(ctx, "take_redirect returns url and clears flag",
        capy_js_runtime_take_redirect(&g_rt, url, sizeof(url)) == 1 &&
            strcmp(url, "/results?q=1") == 0 &&
            capy_js_runtime_take_redirect(&g_rt, url, sizeof(url)) == 0);

  /* Dangerous redirects & anti-fingerprinting & sandbox escapes blocked */
  {
    static const char *const blocked[] = {
        "window.location.href = 'javascript:alert(1)';",
        "document.location = 'file:///etc/passwd';",
        "location.replace('data:text/html,<script>1</script>');",
        "document.getElementById('c').toDataURL();",
        "document.getElementById('c').getContext('2d').getImageData(0,0,8,8);",
        "eval('1+1');",
        "Function('return 1')();",
        "syscall(0);",
        "fetch('https://evil.example/');",
        "XMLHttpRequest;",
        "WebSocket;",
        "document.cookie;",
        "document.getElementById('p').__proto__;",
        "document.getElementById('p').constructor;",
        "document.getElementById('p').innerHTML = '<b>x</b>';"};
    for (i = 0; i < sizeof(blocked) / sizeof(blocked[0]); i++) {
      int rc = capy_js_runtime_eval(&g_rt, blocked[i], strlen(blocked[i]), &rep);
      check(ctx, "interactive runtime blocks escape/fingerprint/unsafe redirect",
            rc == CAPY_JS_ERR_SANDBOX && rep.sandbox_violations >= 1u &&
                g_rt.has_pending_redirect == 0);
    }
  }

  /* Runaway rAF loop capped by per-tick step budget */
  {
    static const char runaway[] =
        "requestAnimationFrame(() => { while (true) {} });";
    policy.budget.max_steps = 300u;
    capy_js_runtime_init(&g_rt, &g_doc, &policy, "https://safe.example/");
    capy_js_runtime_eval(&g_rt, runaway, sizeof(runaway) - 1u, &rep);
    check(ctx, "runaway rAF callback hits step budget",
          capy_js_runtime_tick(&g_rt, 16u, &rep) == CAPY_JS_ERR_BUDGET_STEPS &&
              rep.steps_used == 300u);
  }
}

int main(void) {
  struct capy_test_ctx ctx = {0, 0};
  test_meta_refresh(&ctx);
  test_forms_and_interactive_displaylist(&ctx);
  test_js_language_upgrades(&ctx);
  test_live_canvas_game_and_timers(&ctx);
  test_redirects_and_anti_fingerprinting_sandbox(&ctx);
  return capy_test_report(&ctx, "test_interactive");
}
