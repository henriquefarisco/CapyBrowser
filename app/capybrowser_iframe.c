/*
 * Isolated live cross-origin <iframe> runtime & postMessage bridge.
 *
 * Each <iframe> with a valid http(s) src runs inside its own heap-allocated
 * DOM, stylesheet, layout display-list, and sandboxed CapyJS 2.0 VM (zero
 * shared JS globals, zero cookies sent on cross-origin sandboxed loads,
 * strict targetOrigin enforcement on postMessage both ways).
 */
#define _POSIX_C_SOURCE 200809L

#include "capybrowser_app.h"
#include "capybrowser_render.h"
#include "url_parse.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IF_MAX_SLOTS 4u
#define IF_MAX_HTML_BYTES (256u * 1024u)
#define IF_MAX_MSGS 8u
#define IF_MSG_MAX 2048u

struct capy_iframe_msg {
  size_t iframe_node;
  char origin[320];
  char json[IF_MSG_MAX];
  size_t json_len;
};

struct capy_iframe_slot {
  int used;
  int loaded;
  int allow_scripts;
  size_t dom_node;
  char src[CAPY_APP_URL_MAX];
  char origin[320];
  struct capy_dom_doc *dom;
  struct capy_style_sheet *sheet;
  struct capy_style_tree *styles;
  struct capy_dl_px *dl;
  struct j2_vm *vm;
  int32_t last_w;
  int32_t last_h;
  struct capy_tab *parent_tab;
};

struct capy_iframe_state {
  struct capy_iframe_slot slots[IF_MAX_SLOTS];
  struct capy_iframe_msg replies[IF_MAX_MSGS];
  size_t reply_head;
  size_t reply_tail;
  int syncing;
};

static void if_copy(char *dst, size_t cap, const char *src) {
  size_t i = 0u;
  if (!dst || cap == 0u) return;
  if (!src) { dst[0] = '\0'; return; }
  while (src[i] && i + 1u < cap) { dst[i] = src[i]; i++; }
  dst[i] = '\0';
}

static int if_eq_ci(const char *a, const char *b) {
  size_t i = 0u;
  if (!a || !b) return 0;
  while (a[i] && b[i]) {
    if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
    i++;
  }
  return a[i] == b[i];
}

static void if_extract_origin(const char *url, char *out, size_t cap) {
  struct capy_url u;
  out[0] = '\0';
  if (!url || cap == 0u) return;
  if (capy_url_parse(url, NULL, &u, NULL) == CAPY_URL_OK) {
    if ((strcmp(u.scheme, "https") == 0 && u.port != 443u && u.port != 0u) ||
        (strcmp(u.scheme, "http") == 0 && u.port != 80u && u.port != 0u))
      snprintf(out, cap, "%s://%s:%u", u.scheme, u.host, (unsigned)u.port);
    else
      snprintf(out, cap, "%s://%s", u.scheme, u.host);
  }
}

static int if_origin_allowed(const char *target_origin, const char *dest_origin,
                             const char *sender_origin) {
  if (!target_origin || !target_origin[0]) return 0;
  if (strcmp(target_origin, "*") == 0) return 1;
  if (strcmp(target_origin, "/") == 0)
    return sender_origin && dest_origin && if_eq_ci(sender_origin, dest_origin);
  if (if_eq_ci(target_origin, "null")) return 0;
  return dest_origin && if_eq_ci(target_origin, dest_origin);
}

static int if_sandbox_allows_scripts(const struct capy_dom_doc *dom,
                                     const struct capy_dom_node *nd) {
  size_t off = 0u, len = 0u;
  char buf[256];
  size_t n;
  if (!capy_dom_find_attr(dom, nd, "sandbox", &off, &len)) return 1;
  if (len == 0u) return 0;
  n = len < sizeof(buf) - 1u ? len : sizeof(buf) - 1u;
  memcpy(buf, capy_dom_string(dom, off), n);
  buf[n] = '\0';
  for (size_t i = 0u; i < n; ++i) buf[i] = (char)tolower((unsigned char)buf[i]);
  return strstr(buf, "allow-scripts") != NULL;
}

static void if_slot_free(struct capy_iframe_slot *s) {
  if (!s) return;
  if (s->vm) { j2_destroy(s->vm); free(s->vm); s->vm = NULL; }
  free(s->dl); s->dl = NULL;
  free(s->styles); s->styles = NULL;
  free(s->sheet); s->sheet = NULL;
  free(s->dom); s->dom = NULL;
  memset(s, 0, sizeof(*s));
}

void capy_iframe_free_all(struct capy_tab *tab) {
  struct capy_iframe_state *st;
  size_t i;
  if (!tab || !tab->iframes) return;
  st = tab->iframes;
  for (i = 0u; i < IF_MAX_SLOTS; ++i) if_slot_free(&st->slots[i]);
  free(st);
  tab->iframes = NULL;
}

static struct capy_iframe_state *if_ensure_state(struct capy_tab *tab) {
  if (!tab->iframes)
    tab->iframes = (struct capy_iframe_state *)calloc(1u, sizeof(*tab->iframes));
  return tab->iframes;
}

static void *if_alloc(void *ctx, size_t sz) { (void)ctx; return malloc(sz); }
static void if_free(void *ctx, void *p, size_t sz) { (void)ctx; (void)sz; free(p); }

static uint32_t if_measure_text(const char *text, size_t len,
                                uint32_t font_size, int bold, void *ctx) {
  struct capy_platform *plat = (struct capy_platform *)ctx;
  return capy_plat_font_measure_px(plat, text, len, font_size, bold, 0);
}

static void if_relayout_slot(struct capy_iframe_slot *s, int32_t w, int32_t h) {
  if (!s || !s->dom || !s->sheet || !s->styles || !s->dl || !s->parent_tab)
    return;
  if (w < 40) w = 300;
  if (h < 24) h = 60;
  s->last_w = w;
  s->last_h = h;
  (void)capy_style_compute(s->dom, s->sheet, s->styles);
  (void)capy_layout_px_ex(s->dom, s->styles, s->src, w, h, if_measure_text,
                          s->parent_tab->app ? s->parent_tab->app->plat : NULL,
                          NULL, NULL, s->dl);
}

static int if_child_post_to_parent(void *ctx, size_t target_id,
                                   const char *target_origin,
                                   const char *msg_json, size_t msg_len) {
  struct capy_iframe_slot *s = (struct capy_iframe_slot *)ctx;
  struct capy_iframe_state *st;
  size_t next;
  (void)target_id;
  if (!s || !s->parent_tab || !s->parent_tab->iframes || !msg_json) return -1;
  if (!if_origin_allowed(target_origin, s->parent_tab->origin, s->origin))
    return -1;
  if (msg_len >= IF_MSG_MAX) msg_len = IF_MSG_MAX - 1u;
  st = s->parent_tab->iframes;
  next = (st->reply_tail + 1u) % IF_MAX_MSGS;
  if (next == st->reply_head) return -1;
  st->replies[st->reply_tail].iframe_node = s->dom_node;
  if_copy(st->replies[st->reply_tail].origin,
          sizeof(st->replies[0].origin), s->origin);
  memcpy(st->replies[st->reply_tail].json, msg_json, msg_len);
  st->replies[st->reply_tail].json[msg_len] = '\0';
  st->replies[st->reply_tail].json_len = msg_len;
  st->reply_tail = next;
  return 0;
}

static void if_collect_inline_styles(struct capy_iframe_slot *s) {
  size_t i;
  for (i = 0u; i < s->dom->node_count; ++i) {
    const struct capy_dom_node *nd = &s->dom->nodes[i];
    if (nd->type == CAPY_DOM_ELEMENT && if_eq_ci(nd->name, "style")) {
      size_t ch;
      for (ch = nd->first_child; ch != CAPY_DOM_NONE; ch = s->dom->nodes[ch].next_sibling) {
        const struct capy_dom_node *tn = &s->dom->nodes[ch];
        if (tn->type == CAPY_DOM_TEXT && tn->text_len > 0u)
          (void)capy_style_parse(s->sheet,
                                 capy_dom_string(s->dom, tn->text_off),
                                 tn->text_len);
      }
    }
  }
}

static void if_run_child_scripts(struct capy_iframe_slot *s) {
  size_t i;
  if (!s->allow_scripts || !s->vm) return;
  for (i = 0u; i < s->dom->node_count; ++i) {
    const struct capy_dom_node *nd = &s->dom->nodes[i];
    size_t soff = 0u, slen = 0u;
    if (nd->type != CAPY_DOM_ELEMENT || !if_eq_ci(nd->name, "script")) continue;
    if (capy_dom_find_attr(s->dom, nd, "src", &soff, &slen) && slen > 0u) continue;
    for (size_t ch = nd->first_child; ch != CAPY_DOM_NONE;
         ch = s->dom->nodes[ch].next_sibling) {
      const struct capy_dom_node *tn = &s->dom->nodes[ch];
      if (tn->type == CAPY_DOM_TEXT && tn->text_len > 0u) {
        struct j2_val out;
        s->vm->steps = 0u;
        s->vm->flow = 0;
        s->vm->has_error = 0;
        (void)j2_eval(s->vm, capy_dom_string(s->dom, tn->text_off),
                      tn->text_len, &out);
        j2_drain_microtasks(s->vm);
      }
    }
  }
}

static void if_load_slot(struct capy_app *app, struct capy_tab *tab,
                         struct capy_iframe_slot *s, size_t dom_node,
                         const char *resolved_url, int allow_scripts) {
  struct capy_http_request req;
  struct capy_http_response resp;
  struct j2_hooks hooks;
  const char *html = "";
  size_t html_len = 0u;
  int rc;

  if_slot_free(s);
  s->used = 1;
  s->dom_node = dom_node;
  s->allow_scripts = allow_scripts;
  s->parent_tab = tab;
  if_copy(s->src, sizeof(s->src), resolved_url);
  if_extract_origin(resolved_url, s->origin, sizeof(s->origin));

  s->dom = (struct capy_dom_doc *)calloc(1u, sizeof(*s->dom));
  s->sheet = (struct capy_style_sheet *)calloc(1u, sizeof(*s->sheet));
  s->styles = (struct capy_style_tree *)calloc(1u, sizeof(*s->styles));
  s->dl = (struct capy_dl_px *)calloc(1u, sizeof(*s->dl));
  s->vm = (struct j2_vm *)calloc(1u, sizeof(*s->vm));
  if (!s->dom || !s->sheet || !s->styles || !s->dl || !s->vm) {
    if_slot_free(s);
    return;
  }

  memset(&req, 0, sizeof(req));
  req.method = "GET";
  req.url = resolved_url;
  req.follow_redirects = 1;
  req.timeout_ms = 5000u;
  req.max_body_bytes = IF_MAX_HTML_BYTES;
  req.ephemeral = 1; /* No parent cookies leaked to cross-origin sandboxed iframe. */
  memset(&resp, 0, sizeof(resp));
  rc = capy_plat_http_fetch(app->plat, &req, &resp);
  if (rc == 0 && resp.status_code >= 200 && resp.status_code < 300 && resp.body) {
    html = (const char *)resp.body;
    html_len = resp.body_len;
  } else {
    html = "<!doctype html><html><body style='font-family:sans-serif;font-size:12px;"
           "color:#64748b;padding:8px;'>iframe unavailable</body></html>";
    html_len = strlen(html);
  }
  (void)capy_html_parse_mode(html, html_len, s->dom, allow_scripts);
  capy_plat_http_response_free(&resp);

  capy_style_sheet_init(s->sheet, 360u, 60u, 0);
  if_collect_inline_styles(s);
  memset(&hooks, 0, sizeof(hooks));
  hooks.alloc = if_alloc;
  hooks.free = if_free;
  hooks.iframe_post_message = if_child_post_to_parent;
  hooks.user_ctx = s;
  if (j2_init(s->vm, s->dom, s->src, &hooks) == 0) {
    capy_rt_populate_location(s->vm, s->src);
    s->vm->now_ms = capy_plat_now_ms();
    s->vm->max_steps = 200000u;
    j2_set_stylesheet(s->vm, s->sheet, s->styles);
    if_run_child_scripts(s);
  }
  if_relayout_slot(s, 360, 60);
  s->loaded = 1;
  if (tab->vm) {
    (void)j2_dispatch_iframe_load(tab->vm, dom_node);
    j2_drain_microtasks(tab->vm);
  }
}

void capy_iframe_drain_replies(struct capy_tab *tab) {
  struct capy_iframe_state *st;
  if (!tab || !tab->iframes || !tab->vm) return;
  st = tab->iframes;
  while (st->reply_head != st->reply_tail) {
    struct capy_iframe_msg msg = st->replies[st->reply_head];
    st->reply_head = (st->reply_head + 1u) % IF_MAX_MSGS;
    (void)j2_dispatch_message_event(tab->vm, msg.iframe_node, msg.origin,
                                    msg.json, msg.json_len);
    j2_drain_microtasks(tab->vm);
  }
}

int capy_iframe_post_message_cb(void *ctx, size_t iframe_node_id,
                                const char *target_origin,
                                const char *msg_json, size_t msg_len) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  struct capy_iframe_state *st;
  size_t i;
  if (!tab || !tab->iframes || !msg_json) return -1;
  st = tab->iframes;
  for (i = 0u; i < IF_MAX_SLOTS; ++i) {
    struct capy_iframe_slot *s = &st->slots[i];
    if (!s->used || !s->loaded || s->dom_node != iframe_node_id || !s->vm)
      continue;
    if (!if_origin_allowed(target_origin, s->origin, tab->origin))
      return -1;
    /* Pass non-CAPY_DOM_NONE source id so ev.source.postMessage replies to parent. */
    (void)j2_dispatch_message_event(s->vm, s->dom_node, tab->origin,
                                    msg_json, msg_len);
    j2_drain_microtasks(s->vm);
    if (s->vm->dom_dirty || s->vm->style_dirty) {
      if_relayout_slot(s, s->last_w ? s->last_w : 360, s->last_h ? s->last_h : 60);
      s->vm->dom_dirty = 0;
      s->vm->style_dirty = 0;
      if (tab->vm) tab->vm->dom_dirty = 1;
    }
    return 0;
  }
  return -1;
}

void capy_iframe_sync(struct capy_app *app, struct capy_tab *tab) {
  struct capy_iframe_state *st;
  size_t i;
  if (!app || !tab || !tab->dom) return;
  st = if_ensure_state(tab);
  if (!st || st->syncing) return;
  st->syncing = 1;
  for (i = 0u; i < tab->dom->node_count; ++i) {
    const struct capy_dom_node *nd = &tab->dom->nodes[i];
    size_t off = 0u, len = 0u, k, free_idx = IF_MAX_SLOTS;
    char raw_src[CAPY_APP_URL_MAX], resolved[CAPY_APP_URL_MAX];
    struct capy_url u;
    int already = 0;
    if (nd->type != CAPY_DOM_ELEMENT || !if_eq_ci(nd->name, "iframe")) continue;
    if (capy_dom_in_template(tab->dom, i)) continue;
    if (!capy_dom_find_attr(tab->dom, nd, "src", &off, &len) || len == 0u)
      continue;
    {
      size_t n = len < sizeof(raw_src) - 1u ? len : sizeof(raw_src) - 1u;
      memcpy(raw_src, capy_dom_string(tab->dom, off), n);
      raw_src[n] = '\0';
    }
    if (capy_url_parse(raw_src, tab->url[0] ? tab->url : NULL, &u, NULL) != CAPY_URL_OK)
      continue;
    if (strcmp(u.scheme, "http") != 0 && strcmp(u.scheme, "https") != 0)
      continue;
    if (capy_url_serialize(&u, resolved, sizeof(resolved)) <= 0) continue;

    for (k = 0u; k < IF_MAX_SLOTS; ++k) {
      if (st->slots[k].used && st->slots[k].dom_node == i) {
        if (strcmp(st->slots[k].src, resolved) == 0) {
          already = 1;
        } else {
          free_idx = k;
        }
        break;
      }
      if (!st->slots[k].used && free_idx == IF_MAX_SLOTS) free_idx = k;
    }
    if (already || free_idx >= IF_MAX_SLOTS) continue;
    if_load_slot(app, tab, &st->slots[free_idx], i, resolved,
                 if_sandbox_allows_scripts(tab->dom, nd));
  }
  capy_iframe_drain_replies(tab);
  st->syncing = 0;
}

int capy_iframe_resolve_render(void *ctx, size_t dom_node,
                               uint32_t *out, uint32_t ow, uint32_t oh,
                               int32_t x, int32_t y, int32_t w, int32_t h,
                               int32_t cx0, int32_t cy0,
                               int32_t cx1, int32_t cy1) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  struct capy_iframe_state *st;
  size_t i;
  if (!tab || !tab->iframes || !out || w <= 4 || h <= 4) return 0;
  st = tab->iframes;
  for (i = 0u; i < IF_MAX_SLOTS; ++i) {
    struct capy_iframe_slot *s = &st->slots[i];
    uint32_t *tmp;
    int32_t iw = w - 4, ih = h - 4, ry, rx;
    struct capy_render_opts ro;
    if (!s->used || !s->loaded || s->dom_node != dom_node || !s->dl) continue;
    if (iw != s->last_w || ih != s->last_h) if_relayout_slot(s, iw, ih);
    tmp = (uint32_t *)malloc((size_t)iw * (size_t)ih * sizeof(uint32_t));
    if (!tmp) return 0;
    memset(&ro, 0, sizeof(ro));
    ro.plat = tab->app ? tab->app->plat : NULL;
    (void)capy_render_dl_px(s->dom, s->dl, tmp, (uint32_t)iw, (uint32_t)ih, 0, &ro);
    for (ry = 0; ry < ih; ++ry) {
      int32_t oy = y + 2 + ry;
      if (oy < cy0 || oy >= cy1 || oy < 0 || oy >= (int32_t)oh) continue;
      for (rx = 0; rx < iw; ++rx) {
        int32_t ox = x + 2 + rx;
        if (ox < cx0 || ox >= cx1 || ox < 0 || ox >= (int32_t)ow) continue;
        out[(size_t)oy * ow + (uint32_t)ox] = tmp[(size_t)ry * (uint32_t)iw + (uint32_t)rx];
      }
    }
    free(tmp);
    return 1;
  }
  return 0;
}
