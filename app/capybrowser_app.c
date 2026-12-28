/*
 * CapyBrowser portable desktop application shell: tabs, shortcuts, popovers,
 * bookmarks, history, internal capy:// pages, interactive event loop, and
 * automated --headless-png capture mode.
 */
#define _POSIX_C_SOURCE 200809L

#include "capybrowser_app.h"
#include "capybrowser_devtools.h"
#include "capybrowser_render.h"
#include "capybrowser_video.h"
#include "forms.h"
#include "url_parse.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void app_copy(char *dst, size_t cap, const char *src) {
  size_t i = 0u;
  if (!dst || cap == 0u) return;
  if (!src) { dst[0] = '\0'; return; }
  while (src[i] && i + 1u < cap) { dst[i] = src[i]; i++; }
  dst[i] = '\0';
}

static struct capy_tab *cur_tab(struct capy_app *app) {
  if (!app || app->tab_count == 0u) return NULL;
  if (app->active_tab >= app->tab_count) app->active_tab = app->tab_count - 1u;
  return app->tabs[app->active_tab];
}

static void sync_url_bar(struct capy_app *app) {
  struct capy_tab *t = cur_tab(app);
  if (!t || app->url_focused) return;
  app_copy(app->url_edit, sizeof(app->url_edit), t->url);
  app->url_edit_len = strlen(app->url_edit);
  app->url_cursor = app->url_edit_len;
}

static int is_bookmarked(const struct capy_app *app, const char *url) {
  size_t i;
  if (!url || !url[0]) return 0;
  for (i = 0u; i < app->bookmark_count; ++i)
    if (strcmp(app->bookmarks[i].url, url) == 0) return 1;
  return 0;
}

static void toggle_bookmark(struct capy_app *app) {
  struct capy_tab *t = cur_tab(app);
  size_t i;
  if (!t || !t->url[0]) return;
  for (i = 0u; i < app->bookmark_count; ++i) {
    if (strcmp(app->bookmarks[i].url, t->url) == 0) {
      for (; i + 1u < app->bookmark_count; ++i)
        app->bookmarks[i] = app->bookmarks[i + 1u];
      app->bookmark_count--;
      app->dirty = 1;
      return;
    }
  }
  if (app->bookmark_count < CAPY_APP_MAX_BOOKMARKS) {
    struct capy_bookmark *b = &app->bookmarks[app->bookmark_count++];
    app_copy(b->title, sizeof(b->title), t->title[0] ? t->title : t->url);
    app_copy(b->url, sizeof(b->url), t->url);
    app->dirty = 1;
  }
}

static void record_history(struct capy_app *app, const char *title, const char *url,
                           int is_private) {
  size_t i;
  if (is_private || !url || !url[0] || strncmp(url, "capy://", 7u) == 0) return;
  if (app->history_count >= CAPY_APP_MAX_GLOBAL_HIST) {
    for (i = 1u; i < CAPY_APP_MAX_GLOBAL_HIST; ++i)
      app->history[i - 1u] = app->history[i];
    app->history_count = CAPY_APP_MAX_GLOBAL_HIST - 1u;
  }
  app_copy(app->history[app->history_count].title,
           sizeof(app->history[0].title), title && title[0] ? title : url);
  app_copy(app->history[app->history_count].url,
           sizeof(app->history[0].url), url);
  app->history_count++;
}

static int load_internal_page(struct capy_app *app, struct capy_tab *tab,
                              const char *url) {
  char html[8192];
  size_t pos = 0u, i;
  const char *bg = (app->theme == CAPY_THEME_DARK) ? "#0f172a" : "#f8fafc";
  const char *card = (app->theme == CAPY_THEME_DARK) ? "#1e293b" : "#ffffff";
  const char *fg = (app->theme == CAPY_THEME_DARK) ? "#f1f5f9" : "#0f172a";
  const char *bd = (app->theme == CAPY_THEME_DARK) ? "#334155" : "#e2e8f0";
  const char *mu = (app->theme == CAPY_THEME_DARK) ? "#94a3b8" : "#64748b";
  if (strcmp(url, "capy://bookmarks") == 0) {
    pos += (size_t)snprintf(html + pos, sizeof(html) - pos,
        "<!doctype html><html><head><title>Bookmarks</title><style>"
        "body{font-family:sans-serif;background:%s;color:%s;padding:36px;}"
        ".card{max-width:720px;margin:0 auto;background:%s;border:1px solid %s;"
        "border-radius:12px;padding:24px;}a{color:#2563eb;text-decoration:none;}"
        "li{margin:10px 0;}</style></head><body><div class='card'><h1>Bookmarks</h1><ul>",
        bg, fg, card, bd);
    for (i = 0u; i < app->bookmark_count && pos + 300u < sizeof(html); ++i)
      pos += (size_t)snprintf(html + pos, sizeof(html) - pos,
          "<li><a href='%s'>%s</a> <span style='color:%s'>%s</span></li>",
          app->bookmarks[i].url, app->bookmarks[i].title, mu, app->bookmarks[i].url);
    pos += (size_t)snprintf(html + pos, sizeof(html) - pos,
        "%s</ul></div></body></html>", app->bookmark_count ? "" : "<li>No bookmarks yet.</li>");
  } else if (strcmp(url, "capy://history") == 0) {
    pos += (size_t)snprintf(html + pos, sizeof(html) - pos,
        "<!doctype html><html><head><title>History</title><style>"
        "body{font-family:sans-serif;background:%s;color:%s;padding:36px;}"
        ".card{max-width:720px;margin:0 auto;background:%s;border:1px solid %s;"
        "border-radius:12px;padding:24px;}a{color:#2563eb;text-decoration:none;}"
        "li{margin:10px 0;}</style></head><body><div class='card'><h1>History</h1><ul>",
        bg, fg, card, bd);
    for (i = app->history_count; i > 0u && pos + 300u < sizeof(html); --i)
      pos += (size_t)snprintf(html + pos, sizeof(html) - pos,
          "<li><a href='%s'>%s</a></li>",
          app->history[i - 1u].url, app->history[i - 1u].title);
    pos += (size_t)snprintf(html + pos, sizeof(html) - pos,
        "%s</ul></div></body></html>", app->history_count ? "" : "<li>No history yet.</li>");
  } else {
    snprintf(html, sizeof(html),
        "<!doctype html><html><head><title>New Tab</title><style>"
        "body{font-family:sans-serif;background:%s;color:%s;padding:64px 24px;text-align:center;}"
        ".wrap{max-width:620px;margin:0 auto;background:%s;border:1px solid %s;"
        "border-radius:16px;padding:36px;}"
        "h1{margin:0 0 8px;font-size:28px;color:#0f766e;}p{color:%s;font-size:14px;}"
        ".links{display:flex;gap:12px;justify-content:center;margin-top:20px;flex-wrap:wrap;}"
        ".pill{padding:8px 16px;border-radius:20px;border:1px solid %s;color:%s;text-decoration:none;font-size:13px;}"
        "</style></head><body><div class='wrap'><h1>CapyBrowser</h1>"
        "<p>Portable C11 web engine with TLS 1.3, HTTP/2, Brotli &amp; CapyCodecs.</p>"
        "<div class='links'>"
        "<a class='pill' href='https://example.com/'>example.com</a>"
        "<a class='pill' href='capy://bookmarks'>Bookmarks</a>"
        "<a class='pill' href='capy://history'>History</a>"
        "</div></div></body></html>",
        bg, fg, card, bd, mu, bd, fg);
    pos = strlen(html);
  }
  tab->is_https = 0;
  tab->cert_verified = 0;
  return capy_rt_load_html(app, tab, url, html, pos);
}

int capy_app_navigate(struct capy_app *app, struct capy_tab *tab,
                      const char *raw_url, int push_hist) {
  char norm[CAPY_APP_URL_MAX];
  int rc;
  if (!app || !tab || !raw_url || !raw_url[0]) return -1;
  if (strncmp(raw_url, "capy://", 7u) == 0) {
    app_copy(norm, sizeof(norm), raw_url);
  } else if (!strstr(raw_url, "://")) {
    snprintf(norm, sizeof(norm), "https://%s", raw_url);
  } else {
    app_copy(norm, sizeof(norm), raw_url);
  }
  if (strncmp(norm, "capy://", 7u) == 0) {
    rc = load_internal_page(app, tab, norm);
  } else {
    rc = capy_rt_load_url(app, tab, norm);
  }
  if (push_hist && tab->hist_pos < (int)CAPY_APP_MAX_HISTORY - 1) {
    tab->hist_pos++;
    tab->hist_len = tab->hist_pos + 1;
    app_copy(tab->hist[tab->hist_pos], sizeof(tab->hist[0]), tab->url);
  }
  record_history(app, tab->title, tab->url, tab->is_private);
  app->url_focused = 0;
  app->popover = CAPY_POP_NONE;
  sync_url_bar(app);
  if (app->plat) capy_plat_window_set_title(app->plat, tab->title);
  app->dirty = 1;
  return rc;
}

int capy_app_new_tab(struct capy_app *app, const char *url, int is_private) {
  struct capy_tab *t;
  if (!app || app->tab_count >= CAPY_APP_MAX_TABS) return -1;
  t = (struct capy_tab *)calloc(1u, sizeof(*t));
  if (!t) return -1;
  t->active = 1;
  t->is_private = is_private;
  t->zoom_pct = 100u;
  t->hist_pos = -1;
  t->focused_input_node = CAPY_DOM_NONE;
  t->app = app;
  app->tabs[app->tab_count] = t;
  app->active_tab = app->tab_count;
  app->tab_count++;
  (void)capy_app_navigate(app, t, (url && url[0]) ? url : "capy://newtab", 1);
  return 0;
}

void capy_app_close_tab(struct capy_app *app, size_t idx) {
  size_t i;
  if (!app || idx >= app->tab_count) return;
  if (app->tab_count == 1u) {
    app->running = 0;
    return;
  }
  capy_rt_free_tab_data(app->tabs[idx]);
  free(app->tabs[idx]);
  for (i = idx; i + 1u < app->tab_count; ++i)
    app->tabs[i] = app->tabs[i + 1u];
  app->tabs[--app->tab_count] = NULL;
  if (app->active_tab >= app->tab_count) app->active_tab = app->tab_count - 1u;
  sync_url_bar(app);
  app->dirty = 1;
}

void capy_app_go_back(struct capy_app *app) {
  struct capy_tab *t = cur_tab(app);
  if (!t || t->hist_pos <= 0) return;
  t->hist_pos--;
  (void)capy_app_navigate(app, t, t->hist[t->hist_pos], 0);
}

void capy_app_go_forward(struct capy_app *app) {
  struct capy_tab *t = cur_tab(app);
  if (!t || t->hist_pos + 1 >= t->hist_len) return;
  t->hist_pos++;
  (void)capy_app_navigate(app, t, t->hist[t->hist_pos], 0);
}

void capy_app_reload(struct capy_app *app) {
  struct capy_tab *t = cur_tab(app);
  if (!t || !t->url[0]) return;
  (void)capy_app_navigate(app, t, t->url, 0);
}

struct capy_app *capy_app_create(struct capy_platform *plat,
                                 int32_t width, int32_t height,
                                 enum capy_theme_mode theme) {
  struct capy_app *app = (struct capy_app *)calloc(1u, sizeof(*app));
  if (!app) return NULL;
  app->plat = plat;
  app->theme = theme;
  app->win_w = width > 320 ? width : 1280;
  app->win_h = height > 240 ? height : 720;
  app->running = 1;
  app->dirty = 1;
  return app;
}

void capy_app_destroy(struct capy_app *app) {
  size_t i;
  if (!app) return;
  for (i = 0u; i < app->tab_count; ++i) {
    capy_rt_free_tab_data(app->tabs[i]);
    free(app->tabs[i]);
  }
  free(app->fb);
  free(app);
}

static void fill_chrome_state(struct capy_app *app, struct capy_chrome_state *cs) {
  struct capy_tab *t = cur_tab(app);
  size_t i;
  static struct capy_chrome_dl_item dl_view[8];
  memset(cs, 0, sizeof(*cs));
  cs->theme = app->theme;
  cs->win_w = app->win_w;
  cs->win_h = app->win_h;
  cs->mouse_x = app->mouse_x;
  cs->mouse_y = app->mouse_y;
  cs->tab_count = app->tab_count;
  cs->active_tab = app->active_tab;
  for (i = 0u; i < app->tab_count; ++i) {
    cs->tabs[i].title = app->tabs[i]->title;
    cs->tabs[i].url = app->tabs[i]->url;
    cs->tabs[i].loading = app->tabs[i]->loading;
    cs->tabs[i].is_https = app->tabs[i]->is_https;
    cs->tabs[i].is_private = app->tabs[i]->is_private;
  }
  if (t) {
    cs->can_back = t->hist_pos > 0;
    cs->can_forward = t->hist_pos + 1 < t->hist_len;
    cs->loading = t->loading;
    cs->is_https = t->is_https;
    cs->cert_verified = t->cert_verified;
    cs->is_bookmarked = is_bookmarked(app, t->url);
    cs->is_private = t->is_private;
    cs->blocked_count = t->blocked_count;
    cs->zoom_pct = t->zoom_pct ? t->zoom_pct : 100u;
    cs->tls_version = t->tls_version;
    cs->tls_cipher = t->tls_cipher;
    cs->alpn_proto = t->alpn_proto;
    cs->cert_subject = t->cert_subject;
    cs->cert_issuer = t->cert_issuer;
    cs->show_banner = t->show_status;
    cs->banner_is_error = t->status_is_error;
    cs->banner_text = t->status_text;
    cs->content_height = t->dl ? t->dl->content_height : 0;
    cs->scroll_y = t->scroll_y;
  }
  cs->block_third_party = app->block_third_party;
  cs->url_text = app->url_edit;
  cs->url_len = app->url_edit_len;
  cs->url_focused = app->url_focused;
  cs->url_cursor = app->url_cursor;
  cs->show_find = app->show_find;
  cs->find_text = app->find_text;
  cs->find_len = app->find_len;
  cs->find_active = app->find_active;
  cs->find_total = app->find_total;
  cs->popover = app->popover;
  cs->dl_count = app->download_count > 8u ? 8u : app->download_count;
  for (i = 0u; i < cs->dl_count; ++i) {
    dl_view[i].filename = app->downloads[app->download_count - 1u - i].filename;
    dl_view[i].status = app->downloads[app->download_count - 1u - i].status;
    dl_view[i].bytes = app->downloads[app->download_count - 1u - i].bytes;
  }
  cs->dl_items = dl_view;
}

static int32_t content_top_h(const struct capy_app *app,
                             const struct capy_chrome_state *cs) {
  return (app && app->content_only) ? 0 : capy_chrome_top_height(cs);
}

static int32_t content_bot_h(const struct capy_app *app) {
  return (app && !app->content_only && app->show_devtools) ? CAPY_DEVTOOLS_H : 0;
}

void capy_app_render(struct capy_app *app) {
  struct capy_chrome_state cs;
  struct capy_tab *t = cur_tab(app);
  size_t need;
  int32_t top, bot, vh;
  if (!app || app->win_w <= 0 || app->win_h <= 0) return;
  need = (size_t)app->win_w * (size_t)app->win_h;
  if (need > app->fb_cap) {
    uint32_t *nf = (uint32_t *)realloc(app->fb, need * sizeof(uint32_t));
    if (!nf) return;
    app->fb = nf;
    app->fb_cap = need;
  }
  fill_chrome_state(app, &cs);
  top = content_top_h(app, &cs);
  bot = content_bot_h(app);
  vh = app->win_h - top - bot;
  if (t && t->dl && vh > 0) {
    struct capy_render_opts ro;
    memset(&ro, 0, sizeof(ro));
    ro.plat = app->plat;
    ro.resolve_image = capy_rt_resolve_image;
    ro.image_ctx = t;
    ro.resolve_canvas = capy_rt_resolve_canvas;
    ro.canvas_ctx = t;
    ro.resolve_iframe = capy_iframe_resolve_render;
    ro.iframe_ctx = t;
    ro.resolve_video = capy_video_resolve_render;
    ro.video_ctx = t;
    ro.focused_input_node = t->focused_input_node;
    ro.focused_input_text = t->input_buf;
    ro.focused_input_len = t->input_len;
    ro.focused_input_cursor = t->input_cursor;
    ro.find_query = (!app->content_only && app->show_find) ? app->find_text : NULL;
    ro.find_len = (!app->content_only && app->show_find) ? app->find_len : 0u;
    ro.find_active_idx = app->find_active;
    ro.out_find_total = &app->find_total;
    ro.out_find_active_y = &app->find_active_y;
    (void)capy_render_dl_px(t->dom, t->dl,
                            app->fb + (size_t)top * (size_t)app->win_w,
                            (uint32_t)app->win_w, (uint32_t)vh,
                            t->scroll_y, &ro);
    cs.find_total = app->find_total;
  }
  if (!app->content_only) {
    capy_chrome_paint(app->plat, app->fb, (uint32_t)app->win_w,
                      (uint32_t)app->win_h, &cs);
    if (app->show_devtools) {
      capy_dt_paint(app->plat, app->fb, (uint32_t)app->win_w,
                    (uint32_t)app->win_h, app->win_h - CAPY_DEVTOOLS_H,
                    app->theme, (enum capy_devtools_tab)app->devtools_tab,
                    t, app->mouse_x, app->mouse_y);
    }
  }
  app->dirty = 0;
}

static void clamp_scroll(struct capy_app *app, struct capy_tab *t) {
  struct capy_chrome_state cs;
  int32_t vh, max_s;
  fill_chrome_state(app, &cs);
  vh = app->win_h - content_top_h(app, &cs) - content_bot_h(app);
  max_s = (t && t->dl && t->dl->content_height > vh) ? (t->dl->content_height - vh) : 0;
  if (t->scroll_y < 0) t->scroll_y = 0;
  if (t->scroll_y > max_s) t->scroll_y = max_s;
}

static void adjust_zoom(struct capy_app *app, int delta, int reset) {
  struct capy_tab *t = cur_tab(app);
  int32_t vh = app->win_h - CAPY_CHROME_TABBAR_H - CAPY_CHROME_TOOLBAR_H;
  if (!t) return;
  if (reset) t->zoom_pct = 100u;
  else {
    int z = (int)(t->zoom_pct ? t->zoom_pct : 100u) + delta;
    if (z < 50) z = 50;
    if (z > 200) z = 200;
    t->zoom_pct = (uint32_t)z;
  }
  (void)capy_rt_relayout(app, t, app->win_w, vh);
  app->dirty = 1;
}

static void submit_form_from_control(struct capy_app *app, struct capy_tab *t,
                                     size_t ctrl_node) {
  struct capy_dom_form_info fi;
  struct capy_form_field fields[CAPY_DOM_FORM_MAX_FIELDS];
  struct capy_form_request freq;
  size_t i;
  if (!t->dom || !capy_dom_collect_form_fields(t->dom, ctrl_node, ctrl_node, &fi))
    return;
  for (i = 0u; i < fi.field_count; ++i) {
    fields[i].name = fi.fields[i].name;
    fields[i].value = (fi.fields[i].dom_node == t->focused_input_node)
                          ? t->input_buf : fi.fields[i].value;
  }
  if (capy_form_submit(fi.is_post ? CAPY_FORM_POST : CAPY_FORM_GET,
                       fi.action[0] ? fi.action : t->url, t->url,
                       fields, fi.field_count, &freq) == CAPY_FORM_OK &&
      !fi.is_post) {
    (void)capy_app_navigate(app, t, freq.url, 1);
  }
}

void capy_app_handle_event(struct capy_app *app, const struct capy_plat_event *ev) {
  struct capy_tab *t = cur_tab(app);
  struct capy_chrome_state cs;
  if (!app || !ev) return;

  switch (ev->kind) {
  case CAPY_EV_QUIT:
    app->running = 0;
    break;
  case CAPY_EV_RESIZE:
    if (ev->width >= 320 && ev->height >= 240) {
      app->win_w = ev->width;
      app->win_h = ev->height;
      if (t) (void)capy_rt_relayout(app, t, app->win_w,
                                    app->win_h - CAPY_CHROME_TABBAR_H - CAPY_CHROME_TOOLBAR_H);
      app->dirty = 1;
    }
    break;
  case CAPY_EV_MOUSE_MOVE:
    app->mouse_x = ev->x;
    app->mouse_y = ev->y;
    if (app->dragging_scroll && t) {
      int32_t track_h, thumb_h;
      fill_chrome_state(app, &cs);
      if (capy_chrome_scrollbar_rect(&cs, NULL, &track_h, NULL, &thumb_h) &&
          track_h > thumb_h) {
        int32_t dy = ev->y - app->drag_start_y;
        int32_t max_s = t->dl->content_height - track_h;
        t->scroll_y = app->drag_start_scroll +
                      (int32_t)(((int64_t)dy * max_s) / (track_h - thumb_h));
        clamp_scroll(app, t);
      }
    }
    app->dirty = 1;
    break;
  case CAPY_EV_MOUSE_UP:
    app->dragging_scroll = 0;
    break;
  case CAPY_EV_WHEEL:
    if (t) {
      t->scroll_y += ev->wheel_dy;
      clamp_scroll(app, t);
      app->dirty = 1;
    }
    break;
  case CAPY_EV_MOUSE_DOWN: {
    struct capy_chrome_action act;
    int32_t top;
    if (!app->content_only && app->show_devtools) {
      int dh = capy_dt_hit_test(app->win_w, app->win_h - CAPY_DEVTOOLS_H, ev->x, ev->y);
      if (dh > 0) {
        if (dh >= 1 && dh <= 3) app->devtools_tab = dh - 1;
        else if (dh == 4) app->show_devtools = 0;
        else if (dh == 6) capy_dt_clear(t, (enum capy_devtools_tab)app->devtools_tab);
        app->dirty = 1;
        break;
      }
    }
    fill_chrome_state(app, &cs);
    act = capy_chrome_hit_test(&cs, ev->x, ev->y);
    top = capy_chrome_top_height(&cs);
    if (act.kind != CAPY_ACT_TLS_POPOVER && act.kind != CAPY_ACT_PRIVACY_POPOVER &&
        act.kind != CAPY_ACT_DOWNLOADS_POPOVER && act.kind != CAPY_ACT_MENU_POPOVER &&
        app->popover != CAPY_POP_NONE && act.kind == CAPY_ACT_CONTENT_AREA)
      app->popover = CAPY_POP_NONE;
    switch (act.kind) {
    case CAPY_ACT_TAB_SELECT:
      app->active_tab = (size_t)act.index; app->url_focused = 0; sync_url_bar(app); break;
    case CAPY_ACT_TAB_CLOSE:
      capy_app_close_tab(app, (size_t)act.index); break;
    case CAPY_ACT_TAB_NEW:
      (void)capy_app_new_tab(app, "capy://newtab", 0); break;
    case CAPY_ACT_NEW_PRIVATE_TAB:
      (void)capy_app_new_tab(app, "capy://newtab", 1); break;
    case CAPY_ACT_BACK: capy_app_go_back(app); break;
    case CAPY_ACT_FORWARD: capy_app_go_forward(app); break;
    case CAPY_ACT_RELOAD: capy_app_reload(app); break;
    case CAPY_ACT_URL_BAR:
      app->url_focused = 1; app->url_cursor = app->url_edit_len; app->popover = CAPY_POP_NONE; break;
    case CAPY_ACT_TLS_POPOVER:
      app->popover = (app->popover == CAPY_POP_TLS) ? CAPY_POP_NONE : CAPY_POP_TLS; break;
    case CAPY_ACT_PRIVACY_POPOVER:
      app->popover = (app->popover == CAPY_POP_PRIVACY) ? CAPY_POP_NONE : CAPY_POP_PRIVACY; break;
    case CAPY_ACT_DOWNLOADS_POPOVER:
      app->popover = (app->popover == CAPY_POP_DOWNLOADS) ? CAPY_POP_NONE : CAPY_POP_DOWNLOADS; break;
    case CAPY_ACT_MENU_POPOVER:
      app->popover = (app->popover == CAPY_POP_MENU) ? CAPY_POP_NONE : CAPY_POP_MENU; break;
    case CAPY_ACT_BOOKMARK_TOGGLE: toggle_bookmark(app); break;
    case CAPY_ACT_BANNER_CLOSE: if (t) t->show_status = 0; break;
    case CAPY_ACT_FIND_CLOSE: app->show_find = 0; break;
    case CAPY_ACT_FIND_PREV:
      if (app->find_total > 0) {
        app->find_active = (app->find_active + app->find_total - 1) % app->find_total;
        if (t) { t->scroll_y = app->find_active_y - 80; clamp_scroll(app, t); }
      }
      break;
    case CAPY_ACT_FIND_NEXT:
      if (app->find_total > 0) {
        app->find_active = (app->find_active + 1) % app->find_total;
        if (t) { t->scroll_y = app->find_active_y - 80; clamp_scroll(app, t); }
      }
      break;
    case CAPY_ACT_TOGGLE_PRIVATE:
      if (t) t->is_private = !t->is_private;
      app->popover = CAPY_POP_NONE; break;
    case CAPY_ACT_TOGGLE_BLOCK_3P:
      app->block_third_party = !app->block_third_party;
      app->popover = CAPY_POP_NONE; break;
    case CAPY_ACT_TOGGLE_THEME:
      app->theme = (app->theme == CAPY_THEME_DARK) ? CAPY_THEME_LIGHT : CAPY_THEME_DARK;
      app->popover = CAPY_POP_NONE; break;
    case CAPY_ACT_ZOOM_IN: adjust_zoom(app, 10, 0); break;
    case CAPY_ACT_ZOOM_OUT: adjust_zoom(app, -10, 0); break;
    case CAPY_ACT_ZOOM_RESET: adjust_zoom(app, 0, 1); break;
    case CAPY_ACT_OPEN_FIND: app->show_find = 1; app->url_focused = 0; app->popover = CAPY_POP_NONE; break;
    case CAPY_ACT_OPEN_BOOKMARKS:
      if (t) (void)capy_app_navigate(app, t, "capy://bookmarks", 1);
      break;
    case CAPY_ACT_OPEN_HISTORY:
      if (t) (void)capy_app_navigate(app, t, "capy://history", 1);
      break;
    case CAPY_ACT_SCROLLBAR_THUMB:
      app->dragging_scroll = 1;
      app->drag_start_y = ev->y;
      app->drag_start_scroll = t ? t->scroll_y : 0;
      break;
    case CAPY_ACT_CONTENT_AREA:
      app->url_focused = 0;
      if (t && t->dl && ev->y >= top) {
        int32_t py = ev->y - top;
        const struct capy_dl_px_node *ctrl = capy_render_hit_control(t->dl, ev->x, py, t->scroll_y);
        if (ctrl && ctrl->kind == CAPY_DL_PX_INPUT) {
          t->focused_input_node = ctrl->dom_node;
          t->input_len = 0u; t->input_buf[0] = '\0'; t->input_cursor = 0u;
        } else if (ctrl && ctrl->kind == CAPY_DL_PX_BUTTON) {
          submit_form_from_control(app, t, ctrl->dom_node);
        } else if (ctrl && ctrl->kind == CAPY_DL_PX_VIDEO) {
          (void)capy_video_handle_click(app, t, ctrl->dom_node,
                                        ev->x - ctrl->x,
                                        py - (ctrl->is_fixed ? ctrl->y : (ctrl->y - t->scroll_y)),
                                        ctrl->w, ctrl->h);
        } else {
          const struct capy_dl_px_node *lnk = capy_render_hit_link(t->dl, ev->x, py, t->scroll_y);
          t->focused_input_node = CAPY_DOM_NONE;
          if (lnk && lnk->url_len > 0u) {
            char href[CAPY_APP_URL_MAX];
            size_t n = lnk->url_len < sizeof(href) - 1u ? lnk->url_len : sizeof(href) - 1u;
            memcpy(href, t->dl->strings + lnk->url_off, n); href[n] = '\0';
            (void)capy_app_navigate(app, t, href, 1);
          } else if (t->vm) {
            size_t hit = capy_dl_px_hit_test(t->dl, t->scroll_y, ev->x, py);
            if (hit != CAPY_DOM_NONE)
              (void)j2_dispatch_mouse(t->vm, "click", ev->x, py, (int)ev->button, hit);
          }
        }
      }
      break;
    default: break;
    }
    app->dirty = 1;
    break;
  }
  case CAPY_EV_KEY_DOWN:
    if (ev->mods & CAPY_MOD_CTRL) {
      if (ev->key == 't') { (void)capy_app_new_tab(app, "capy://newtab", 0); return; }
      if (ev->key == 'w') { capy_app_close_tab(app, app->active_tab); return; }
      if (ev->key == 'l') { app->url_focused = 1; app->url_cursor = app->url_edit_len; app->dirty = 1; return; }
      if (ev->key == 'f') { app->show_find = !app->show_find; app->url_focused = 0; app->dirty = 1; return; }
      if (ev->key == 'r') { capy_app_reload(app); return; }
      if (ev->key == 'd') { toggle_bookmark(app); return; }
      if (ev->key == '=' || ev->key == '+') { adjust_zoom(app, 10, 0); return; }
      if (ev->key == '-') { adjust_zoom(app, -10, 0); return; }
      if (ev->key == '0') { adjust_zoom(app, 0, 1); return; }
      if (ev->key == 'i' && (ev->mods & CAPY_MOD_SHIFT)) {
        app->show_devtools = !app->show_devtools; app->dirty = 1; return;
      }
      if (ev->key == 'j' && (ev->mods & CAPY_MOD_SHIFT)) {
        if (app->show_devtools && app->devtools_tab == CAPY_DT_CONSOLE)
          app->show_devtools = 0;
        else { app->show_devtools = 1; app->devtools_tab = CAPY_DT_CONSOLE; }
        app->dirty = 1; return;
      }
      if (ev->key >= '1' && ev->key <= '8') {
        size_t idx = (size_t)(ev->key - '1');
        if (idx < app->tab_count) {
          app->active_tab = idx; app->url_focused = 0;
          sync_url_bar(app); app->dirty = 1;
        }
        return;
      }
      if (ev->key == '9' && app->tab_count > 0u) {
        app->active_tab = app->tab_count - 1u; app->url_focused = 0;
        sync_url_bar(app); app->dirty = 1; return;
      }
      if (ev->key == CAPY_KEY_TAB && app->tab_count > 1u) {
        if (ev->mods & CAPY_MOD_SHIFT)
          app->active_tab = (app->active_tab + app->tab_count - 1u) % app->tab_count;
        else
          app->active_tab = (app->active_tab + 1u) % app->tab_count;
        sync_url_bar(app); app->dirty = 1; return;
      }
    }
    if (ev->mods & CAPY_MOD_ALT) {
      if (ev->key == CAPY_KEY_LEFT) { capy_app_go_back(app); return; }
      if (ev->key == CAPY_KEY_RIGHT) { capy_app_go_forward(app); return; }
    }
    if (ev->key == CAPY_KEY_F5) { capy_app_reload(app); return; }
    if (ev->key == CAPY_KEY_F12) {
      app->show_devtools = !app->show_devtools; app->dirty = 1; return;
    }
    if (ev->key == CAPY_KEY_ESCAPE) {
      app->popover = CAPY_POP_NONE; app->url_focused = 0; app->show_find = 0;
      sync_url_bar(app); app->dirty = 1; return;
    }
    if (app->url_focused) {
      if (ev->key == CAPY_KEY_BACKSPACE && app->url_edit_len > 0u) {
        app->url_edit[--app->url_edit_len] = '\0'; app->url_cursor = app->url_edit_len;
      } else if (ev->key == CAPY_KEY_ENTER && t) {
        (void)capy_app_navigate(app, t, app->url_edit, 1);
      }
      app->dirty = 1;
    } else if (app->show_find) {
      if (ev->key == CAPY_KEY_BACKSPACE && app->find_len > 0u) {
        app->find_text[--app->find_len] = '\0'; app->find_active = 0;
      } else if (ev->key == CAPY_KEY_ENTER && app->find_total > 0) {
        app->find_active = (app->find_active + 1) % app->find_total;
        if (t) { t->scroll_y = app->find_active_y - 80; clamp_scroll(app, t); }
      }
      app->dirty = 1;
    } else if (t && t->focused_input_node != CAPY_DOM_NONE) {
      if (ev->key == CAPY_KEY_BACKSPACE && t->input_len > 0u) {
        t->input_buf[--t->input_len] = '\0'; t->input_cursor = t->input_len;
      } else if (ev->key == CAPY_KEY_ENTER) {
        submit_form_from_control(app, t, t->focused_input_node);
      }
      app->dirty = 1;
    } else if (t) {
      if (ev->key == CAPY_KEY_PAGE_DOWN) { t->scroll_y += app->win_h - 140; clamp_scroll(app, t); }
      else if (ev->key == CAPY_KEY_PAGE_UP) { t->scroll_y -= app->win_h - 140; clamp_scroll(app, t); }
      else if (ev->key == CAPY_KEY_DOWN) { t->scroll_y += 48; clamp_scroll(app, t); }
      else if (ev->key == CAPY_KEY_UP) { t->scroll_y -= 48; clamp_scroll(app, t); }
      else if (ev->key == CAPY_KEY_HOME) { t->scroll_y = 0; }
      else if (ev->key == CAPY_KEY_END) { t->scroll_y = 10000000; clamp_scroll(app, t); }
      app->dirty = 1;
    }
    break;
  case CAPY_EV_TEXT:
    if (app->url_focused && app->url_edit_len + ev->text_len < sizeof(app->url_edit)) {
      memcpy(app->url_edit + app->url_edit_len, ev->text, ev->text_len);
      app->url_edit_len += ev->text_len; app->url_edit[app->url_edit_len] = '\0';
      app->url_cursor = app->url_edit_len; app->dirty = 1;
    } else if (app->show_find && app->find_len + ev->text_len < sizeof(app->find_text)) {
      memcpy(app->find_text + app->find_len, ev->text, ev->text_len);
      app->find_len += ev->text_len; app->find_text[app->find_len] = '\0';
      app->find_active = 0; app->dirty = 1;
    } else if (t && t->focused_input_node != CAPY_DOM_NONE &&
               t->input_len + ev->text_len < sizeof(t->input_buf)) {
      memcpy(t->input_buf + t->input_len, ev->text, ev->text_len);
      t->input_len += ev->text_len; t->input_buf[t->input_len] = '\0';
      t->input_cursor = t->input_len; app->dirty = 1;
    }
    break;
  default:
    break;
  }
}

int capy_app_tick(struct capy_app *app, uint64_t now_ms) {
  struct capy_tab *t = cur_tab(app);
  if (!t) return 0;
  if (capy_rt_tick(app, t, now_ms)) app->dirty = 1;
  return app->dirty;
}

int capy_app_run_interactive(struct capy_app *app, const char *initial_url) {
  if (!app || !app->plat) return -1;
  if (capy_plat_window_open(app->plat, "CapyBrowser", app->win_w, app->win_h) != 0)
    return -1;
  (void)capy_plat_font_init(app->plat);
  (void)capy_app_new_tab(app, initial_url ? initial_url : "capy://newtab", 0);
  while (app->running) {
    struct capy_plat_event ev;
    while (capy_plat_poll_event(app->plat, &ev)) {
      capy_app_handle_event(app, &ev);
    }
    (void)capy_app_tick(app, capy_plat_now_ms());
    if (app->dirty) {
      capy_app_render(app);
      (void)capy_plat_window_present(app->plat, app->fb, app->win_w, app->win_h,
                                     app->win_w);
    }
    if (capy_plat_wait_event(app->plat, 16u, &ev)) {
      capy_app_handle_event(app, &ev);
    }
  }
  capy_plat_window_close(app->plat);
  return 0;
}

static int headless_capture(struct capy_app *app, const char *url,
                            const char *out_png, uint32_t wait_ms,
                            int content_only, int open_devtools) {
  uint64_t start, now;
  if (!app || !app->plat || !url || !out_png) return -1;
  app->headless = 1;
  app->content_only = content_only;
  app->show_devtools = open_devtools ? 1 : 0;
  app->devtools_tab = 2; /* Network tab shows live requests clearly */
  (void)capy_plat_font_init(app->plat);
  if (open_devtools) (void)capy_app_new_tab(app, "capy://newtab", 0);
  (void)capy_app_new_tab(app, url, 0);
  start = capy_plat_now_ms();
  do {
    now = capy_plat_now_ms();
    (void)capy_app_tick(app, now);
    if (now - start >= wait_ms) break;
    {
      struct timespec ts = {0, 16000000L};
      (void)nanosleep(&ts, NULL);
    }
  } while (1);
  capy_app_render(app);
  if (!app->fb) return -1;
  return capy_plat_write_png(out_png, app->fb,
                             (uint32_t)app->win_w, (uint32_t)app->win_h);
}

int capy_app_headless_png(struct capy_app *app, const char *url,
                          const char *out_png, uint32_t wait_ms) {
  return headless_capture(app, url, out_png, wait_ms, 0, 0);
}

int capy_app_headless_content_png(struct capy_app *app, const char *url,
                                  const char *out_png, uint32_t wait_ms) {
  return headless_capture(app, url, out_png, wait_ms, 1, 0);
}

int capy_app_headless_devtools_png(struct capy_app *app, const char *url,
                                   const char *out_png, uint32_t wait_ms) {
  return headless_capture(app, url, out_png, wait_ms, 0, 1);
}
