/* Tests for CapyJS sandboxed JavaScript engine and DOM bridge ABI v1. */

#include "capy_js.h"
#include "capy_test.h"
#include "page_render.h"

#include <stdio.h>
#include <string.h>

static struct capy_dom_doc g_doc;
static struct capy_page g_page;

static void check(struct capy_test_ctx *ctx, const char *name, int ok) {
  ctx->checks++;
  if (!ok) {
    ctx->failures++;
    fprintf(stderr, "[FAIL] %s\n", name);
  }
}

static int dl_contains_text(const struct capy_dl *dl, const char *needle) {
  size_t i;
  size_t nlen = strlen(needle);
  for (i = 0; i < dl->node_count; i++) {
    const struct capy_dl_node *n = &dl->nodes[i];
    if (n->kind == CAPY_DL_TEXT && n->text_len == nlen &&
        memcmp(dl->strings + n->text_off, needle, nlen) == 0) {
      return 1;
    }
  }
  return 0;
}

static void test_dom_mutation_and_page_pipeline(struct capy_test_ctx *ctx) {
  static const char html[] =
      "<!doctype html><html><head><title>Before</title></head>"
      "<body><h1 id=\"heading\">Old Heading</h1>"
      "<p id=\"msg\">Old Message</p>"
      "<a id=\"nav\" href=\"https://capy.example/\">Home</a>"
      "<script>"
      "function suffix(n) { return n > 0 ? \" #\" + n : \"\"; }"
      "document.title = \"After JS\";"
      "let h = document.getElementById(\"heading\");"
      "h.textContent = \"Hello CapyJS\" + suffix(12);"
      "var p = document.getElementById(\"msg\");"
      "p.textContent = h.tagName + \": updated\";"
      "p.setAttribute(\"class\", \"ready\");"
      "p.setAttribute(\"data-stage\", \"etapa12\");"
      "var link = document.getElementById(\"nav\");"
      "link.setAttribute(\"href\", \"https://capy.example/next\");"
      "console.log(\"dom\", p.getAttribute(\"data-stage\"));"
      "</script></body></html>";
  struct capy_js_policy policy;
  char title[64];
  size_t title_len;
  size_t p_idx;
  size_t attr_off = 0, attr_len = 0;
  int rc;

  capy_js_policy_init_default(&policy);
  rc = capy_page_render_with_js(html, sizeof(html) - 1u, NULL, 0u,
                                "https://capy.example/", 80, &policy, &g_page);
  check(ctx, "page_render_with_js ok", rc == CAPY_PAGE_OK);
  check(ctx, "js status ok", g_page.js.status == CAPY_JS_OK);
  check(ctx, "js scripts executed == 1", g_page.js.scripts_executed == 1u);
  check(ctx, "js dom_mutations == 6", g_page.js.dom_mutations == 6u);
  check(ctx, "script_present cleared when js active", !g_page.script_present);

  title_len = capy_dom_get_title(&g_page.dom, title, sizeof(title));
  check(ctx, "document.title mutated",
        title_len == 8u && strcmp(title, "After JS") == 0);
  check(ctx, "display list shows mutated h1",
        dl_contains_text(&g_page.display_list, "Hello CapyJS #12"));
  check(ctx, "display list shows mutated p",
        dl_contains_text(&g_page.display_list, "H1: updated"));
  check(ctx, "console log captured",
        strcmp(g_page.js.console_log, "dom etapa12\n") == 0);

  p_idx = capy_dom_find_by_id(&g_page.dom, "msg", 3u);
  check(ctx, "msg node found", p_idx != CAPY_DOM_NONE);
  check(ctx, "class attr set",
        p_idx != CAPY_DOM_NONE &&
            capy_dom_find_attr(&g_page.dom, &g_page.dom.nodes[p_idx], "class",
                               &attr_off, &attr_len) &&
            attr_len == 5u &&
            memcmp(g_page.dom.strings + attr_off, "ready", 5u) == 0);

  /* Legacy static entry point must NEVER execute script. */
  rc = capy_page_render(html, sizeof(html) - 1u, NULL, 0u,
                        "https://capy.example/", 80, &g_page);
  check(ctx, "legacy capy_page_render ok", rc == CAPY_PAGE_OK);
  title_len = capy_dom_get_title(&g_page.dom, title, sizeof(title));
  check(ctx, "legacy capy_page_render keeps static title",
        title_len == 6u && strcmp(title, "Before") == 0);
  check(ctx, "legacy capy_page_render flags script_present",
        g_page.script_present == 1);
}

static void test_control_flow_and_budgets(struct capy_test_ctx *ctx) {
  static const char html[] = "<!doctype html><html><body><p id=\"o\">0</p></body></html>";
  struct capy_js_policy policy;
  struct capy_js_report rep;
  char out[64];
  size_t out_len;
  int rc;

  capy_html_parse(html, sizeof(html) - 1u, &g_doc);
  capy_js_policy_init_default(&policy);

  /* Valid for/while/break/continue/const */
  {
    static const char s[] =
        "const base = 10;"
        "let acc = 0;"
        "for (let i = 0; i < 6; i++) {"
        "  if (i == 2) continue;"
        "  if (i == 5) break;"
        "  acc += i;"
        "}"
        "document.getElementById(\"o\").textContent = \"sum=\" + (base + acc);";
    rc = capy_js_eval(&g_doc, s, sizeof(s) - 1u, &policy, &rep);
    check(ctx, "control flow script ok", rc == CAPY_JS_OK);
    out_len = capy_dom_get_text(&g_doc, capy_dom_find_by_id(&g_doc, "o", 1u),
                                out, sizeof(out));
    check(ctx, "loop/break/continue sum == 18",
          out_len == 6u && strcmp(out, "sum=18") == 0);
  }

  /* Infinite while loop stopped by step budget */
  {
    static const char inf[] = "let x = 0; while (true) { x = x + 1; }";
    policy.budget.max_steps = 250u;
    rc = capy_js_eval(&g_doc, inf, sizeof(inf) - 1u, &policy, &rep);
    check(ctx, "infinite while hits step budget",
          rc == CAPY_JS_ERR_BUDGET_STEPS && rep.steps_used == 250u);
  }

  /* Infinite for(;;) stopped by step budget */
  {
    static const char inf_for[] = "for (;;) { }";
    policy.budget.max_steps = 120u;
    rc = capy_js_eval(&g_doc, inf_for, sizeof(inf_for) - 1u, &policy, &rep);
    check(ctx, "infinite for hits step budget",
          rc == CAPY_JS_ERR_BUDGET_STEPS && rep.steps_used == 120u);
  }

  /* Deep recursion stopped by call depth budget */
  {
    static const char rec[] = "function f(n) { return f(n + 1); } f(0);";
    capy_js_policy_init_default(&policy);
    policy.budget.max_call_depth = 8u;
    rc = capy_js_eval(&g_doc, rec, sizeof(rec) - 1u, &policy, &rep);
    check(ctx, "recursion hits depth budget",
          rc == CAPY_JS_ERR_BUDGET_DEPTH && rep.max_depth_reached == 8u);
  }

  /* String memory-bomb stopped by memory budget */
  {
    static const char mem_bomb[] =
        "let s = \"aaaa\"; while (true) { s = s + s; }";
    capy_js_policy_init_default(&policy);
    policy.budget.max_string_bytes = 256u;
    rc = capy_js_eval(&g_doc, mem_bomb, sizeof(mem_bomb) - 1u, &policy, &rep);
    check(ctx, "string bomb hits memory budget",
          rc == CAPY_JS_ERR_BUDGET_MEMORY && rep.string_bytes_used <= 256u);
  }

  /* DOM mutation budget */
  {
    static const char mut_bomb[] =
        "for (let i = 0; i < 10; i++) { document.title = \"T\" + i; }";
    capy_js_policy_init_default(&policy);
    policy.budget.max_dom_mutations = 3u;
    rc = capy_js_eval(&g_doc, mut_bomb, sizeof(mut_bomb) - 1u, &policy, &rep);
    check(ctx, "mutation cap stops cleanly",
          rc == CAPY_JS_ERR_BUDGET_MUTATIONS && rep.dom_mutations == 3u);
  }
}

static void test_hostile_sandbox_and_capabilities(struct capy_test_ctx *ctx) {
  static const char html[] =
      "<!doctype html><html><head><title>SafeTitle</title></head>"
      "<body><a id=\"lnk\" href=\"https://capy.example/\">Stay</a>"
      "</body></html>";
  static const char *const hostile[] = {
      "eval(\"1+1\");",
      "Function(\"return 1\")();",
      "syscall(1);",
      "process.exit(1);",
      "fetch(\"https://evil.example/\");",
      "window.location = \"http://evil.example/\";",
      "globalThis;",
      "document.cookie;",
      "var l = document.getElementById(\"lnk\"); l.__proto__;",
      "var l = document.getElementById(\"lnk\"); l.constructor;",
      "var l = document.getElementById(\"lnk\"); l.innerHTML = \"<b>x</b>\";",
      "var l = document.getElementById(\"lnk\"); l.setAttribute(\"onclick\", \"bad()\");",
      "var l = document.getElementById(\"lnk\"); l.setAttribute(\"href\", \"javascript:alert(1)\");",
      "var l = document.getElementById(\"lnk\"); l.setAttribute(\"src\", \"data:text/html,hi\");",
      "var l = document.getElementById(\"lnk\"); l.setAttribute(\"href\", \"file:///etc/passwd\");",
      "document.write(\"pwned\");",
  };
  struct capy_js_policy policy;
  struct capy_js_report rep;
  char title[64];
  size_t i;

  capy_html_parse(html, sizeof(html) - 1u, &g_doc);
  capy_js_policy_init_default(&policy);

  for (i = 0; i < sizeof(hostile) / sizeof(hostile[0]); i++) {
    int rc = capy_js_eval(&g_doc, hostile[i], strlen(hostile[i]), &policy, &rep);
    check(ctx, "hostile script blocked by sandbox",
          rc == CAPY_JS_ERR_SANDBOX && rep.sandbox_violations >= 1u &&
              rep.dom_mutations == 0u);
  }
  check(ctx, "title unchanged after hostile scripts",
        capy_dom_get_title(&g_doc, title, sizeof(title)) == 9u &&
            strcmp(title, "SafeTitle") == 0);

  /* Capability gating: read-only blocks write */
  {
    static const char write_title[] = "document.title = \"Mutated\";";
    policy.capabilities = CAPY_JS_CAP_READ_TITLE | CAPY_JS_CAP_GET_BY_ID;
    check(ctx, "read-only policy denies write title",
          capy_js_eval(&g_doc, write_title, sizeof(write_title) - 1u, &policy,
                       &rep) == CAPY_JS_ERR_CAPABILITY &&
              rep.capability_denials == 1u);
  }

  /* Write-only capability works without read capability */
  {
    static const char write_only[] = "document.title = \"WriteOnly\";";
    policy.capabilities = CAPY_JS_CAP_WRITE_TITLE;
    check(ctx, "write-only title allowed",
          capy_js_eval(&g_doc, write_only, sizeof(write_only) - 1u, &policy,
                       &rep) == CAPY_JS_OK &&
              capy_dom_get_title(&g_doc, title, sizeof(title)) == 9u &&
              strcmp(title, "WriteOnly") == 0);
  }

  /* ABI version mismatch fails closed */
  capy_js_policy_init_default(&policy);
  policy.bridge_abi_version = 99u;
  check(ctx, "abi mismatch fails closed in page pipeline",
        capy_page_render_with_js(html, sizeof(html) - 1u, NULL, 0u,
                                 "https://capy.example/", 80, &policy,
                                 &g_page) == CAPY_PAGE_ERR_JS_ABI &&
            g_page.js.status == CAPY_JS_ERR_ABI_MISMATCH);

  /* External script src never executes */
  {
    static const char ext_html[] =
        "<!doctype html><html><head><title>ExtSafe</title></head><body>"
        "<script src=\"https://evil.example/a.js\">document.title=\"PWN\";</script>"
        "</body></html>";
    capy_js_policy_init_default(&policy);
    check(ctx, "external script src skipped fail-closed",
          capy_page_render_with_js(ext_html, sizeof(ext_html) - 1u, NULL, 0u,
                                   "https://capy.example/", 80, &policy,
                                   &g_page) == CAPY_PAGE_OK &&
              g_page.js.scripts_found == 1u &&
              g_page.js.scripts_executed == 0u &&
              capy_dom_get_title(&g_page.dom, title, sizeof(title)) == 7u &&
              strcmp(title, "ExtSafe") == 0);
  }
}

static void test_rich_dom_video_css_and_data_uri(struct capy_test_ctx *ctx) {
  static const char html[] =
      "<!doctype html><html><head><title>Media</title></head><body>"
      "<div id=\"root\" class=\"card hero\">"
      "<img id=\"thumb\" width=\"64\" height=\"64\" alt=\"Logo\" "
      "src=\"data:image/gif;base64,R0lGODlh\">"
      "<video id=\"clip\" controls poster=\"/poster.png\">"
      "<source src=\"/demo.mjpg\">"
      "</video>"
      "</div>"
      "<script>"
      "var root = document.querySelector(\".hero\");"
      "var badge = document.createElement(\"p\");"
      "badge.textContent = \"Ready\";"
      "badge.className = \"pill\";"
      "root.appendChild(badge);"
      "var s = \"capyos\";"
      "var vid = document.querySelector(\"video\");"
      "var pausedBefore = vid.paused;"
      "vid.play();"
      "var pausedMid = vid.paused;"
      "vid.pause();"
      "console.log(s.length, pausedBefore, pausedMid, vid.paused, badge.className);"
      "</script></body></html>";
  static const char css[] =
      ".card { background: url(/bg.png) no-repeat #223344; } "
      ".pill { color: white; }";
  struct capy_js_policy policy;
  size_t i;
  int found_video = 0;
  int found_image = 0;
  int found_rect = 0;
  int rc;

  capy_js_policy_init_default(&policy);
  rc = capy_page_render_with_js(html, sizeof(html) - 1u, css, sizeof(css) - 1u,
                                "https://capy.example/app/", 80, &policy,
                                &g_page);
  check(ctx, "rich media + dom page_render_with_js ok", rc == CAPY_PAGE_OK);
  check(ctx, "js execution ok on media page", g_page.js.status == CAPY_JS_OK);
  check(ctx, "media play & pause recorded",
        g_page.js.media_play_requests == 1u &&
            g_page.js.media_pause_requests == 1u);
  check(ctx, "console reflects string.length + video state + className",
        strcmp(g_page.js.console_log, "6 true false true pill\n") == 0);
  check(ctx, "appended element rendered in display list",
        dl_contains_text(&g_page.display_list, "Ready"));

  for (i = 0; i < g_page.display_list.node_count; i++) {
    const struct capy_dl_node *n = &g_page.display_list.nodes[i];
    if (n->kind == CAPY_DL_VIDEO) {
      found_video = 1;
      check(ctx, "video url resolved from child source",
            n->url_len == strlen("https://capy.example/demo.mjpg") &&
                memcmp(g_page.display_list.strings + n->url_off,
                       "https://capy.example/demo.mjpg", n->url_len) == 0);
      check(ctx, "video poster resolved",
            n->poster_len == strlen("https://capy.example/poster.png") &&
                memcmp(g_page.display_list.strings + n->poster_off,
                       "https://capy.example/poster.png", n->poster_len) == 0);
      check(ctx, "video controls flag + height preserved",
            (n->media_flags & CAPY_DL_MEDIA_CONTROLS) != 0u && n->height == 12L);
    } else if (n->kind == CAPY_DL_IMAGE) {
      found_image = 1;
      check(ctx, "data:image URI preserved verbatim + sized img height",
            n->url_len == strlen("data:image/gif;base64,R0lGODlh") &&
                memcmp(g_page.display_list.strings + n->url_off,
                       "data:image/gif;base64,R0lGODlh", n->url_len) == 0 &&
                n->height == 4L);
    } else if (n->kind == CAPY_DL_RECT && n->color_len == 7u &&
               memcmp(g_page.display_list.strings + n->color_off, "#223344",
                      7u) == 0) {
      found_rect = 1;
    }
  }
  check(ctx, "display list emitted video, data:image img, and background color",
        found_video && found_image && found_rect);

  /* Dangerous tags must still fail closed on createElement. */
  {
    struct capy_js_report rep;
    capy_html_parse("<!doctype html><html><body></body></html>", 41u, &g_doc);
    check(ctx, "createElement('script') blocked by sandbox",
          capy_js_eval(&g_doc, "document.createElement(\"script\");", 33u,
                       &policy, &rep) == CAPY_JS_ERR_SANDBOX &&
              rep.sandbox_violations >= 1u);
  }
}

int main(void) {
  struct capy_test_ctx ctx = {0, 0};
  test_dom_mutation_and_page_pipeline(&ctx);
  test_control_flow_and_budgets(&ctx);
  test_hostile_sandbox_and_capabilities(&ctx);
  test_rich_dom_video_css_and_data_uri(&ctx);
  return capy_test_report(&ctx, "test_js");
}
