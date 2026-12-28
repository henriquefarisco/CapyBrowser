/*
 * Portable CapyBrowser desktop application shell (tabs, history, bookmarks,
 * downloads, cookie jar, JS2/CSS3/HTML5/CapyCodecs runtime, event loop,
 * and headless PNG capture mode).
 */
#ifndef CAPYBROWSER_APP_H
#define CAPYBROWSER_APP_H

#include <stddef.h>
#include <stdint.h>

#include "capy_js2.h"
#include "capy_js2_modules.h"
#include "capy_platform.h"
#include "capybrowser_chrome.h"
#include "css_style.h"
#include "dom.h"
#include "layout_px.h"

#define CAPY_APP_MAX_TABS 16u
#define CAPY_APP_MAX_HISTORY 32u
#define CAPY_APP_MAX_IMAGES 48u
#define CAPY_APP_MAX_BOOKMARKS 64u
#define CAPY_APP_MAX_GLOBAL_HIST 64u
#define CAPY_APP_MAX_DOWNLOADS 32u
#define CAPY_APP_MAX_COOKIES 64u
#define CAPY_APP_URL_MAX 2049u

struct capy_img_cache_entry {
  int used;
  char url[512];
  uint32_t *pixels;
  uint32_t width;
  uint32_t height;
};

struct capy_cookie {
  int used;
  char name[64];
  char value[256];
  char domain[128];
  char path[128];
  int secure;
  int http_only;
};

struct capy_bookmark {
  char title[128];
  char url[CAPY_APP_URL_MAX];
};

struct capy_dl_record {
  char filename[128];
  char url[CAPY_APP_URL_MAX];
  char status[32];
  size_t bytes;
};

struct capy_app;
struct capy_iframe_state;
struct capy_video_state;
struct capy_devtools_log;

struct capy_tab {
  int active;
  int is_private;
  int loading;
  char url[CAPY_APP_URL_MAX];
  char origin[320];
  char title[160];
  char status_text[160];
  int status_is_error;
  int show_status;

  /* TLS / transport info */
  int is_https;
  int cert_verified;
  int http_version_minor;
  char tls_version[24];
  char tls_cipher[64];
  char alpn_proto[16];
  char cert_subject[128];
  char cert_issuer[128];
  uint32_t blocked_count;

  /* Navigation stack */
  char hist[CAPY_APP_MAX_HISTORY][CAPY_APP_URL_MAX];
  int hist_len;
  int hist_pos;

  /* View state */
  int32_t scroll_y;
  uint32_t zoom_pct;
  size_t focused_input_node;
  char input_buf[512];
  size_t input_len;
  size_t input_cursor;

  /* Heap-allocated core engine arenas (never on stack) */
  struct capy_dom_doc *dom;
  struct capy_style_sheet *sheet;
  struct capy_style_tree *styles;
  struct capy_dl_px *dl;
  struct j2_vm *vm;
  struct capy_mod_graph *mod_graph;
  struct capy_http_response scratch_resp;
  char *ext_fetch_buf;

  /* Decoded image cache */
  struct capy_img_cache_entry images[CAPY_APP_MAX_IMAGES];
  size_t image_count;

  /* Isolated live cross-origin iframe runtime */
  struct capy_iframe_state *iframes;

  /* Multi-frame CapyCodecs video/MSE runtime */
  struct capy_video_state *video;

  /* DevTools error/network logs */
  struct capy_devtools_log *devtools;

  /* Back-pointer for JS2 hook callbacks */
  struct capy_app *app;
};

struct capy_app {
  struct capy_platform *plat;
  enum capy_theme_mode theme;
  int block_third_party;
  int headless;
  int content_only;
  int running;
  int dirty;

  int32_t win_w;
  int32_t win_h;
  int32_t mouse_x;
  int32_t mouse_y;
  int dragging_scroll;
  int32_t drag_start_y;
  int32_t drag_start_scroll;

  uint32_t *fb;
  size_t fb_cap;

  struct capy_tab *tabs[CAPY_APP_MAX_TABS];
  size_t tab_count;
  size_t active_tab;

  /* URL bar edit state */
  int url_focused;
  char url_edit[CAPY_APP_URL_MAX];
  size_t url_edit_len;
  size_t url_cursor;

  /* Find bar */
  int show_find;
  char find_text[128];
  size_t find_len;
  int find_active;
  int find_total;
  int32_t find_active_y;

  /* Bottom DevTools drawer (F12 / Ctrl+Shift+I) */
  int show_devtools;
  int devtools_tab;

  enum capy_popover_kind popover;

  struct capy_cookie cookies[CAPY_APP_MAX_COOKIES];
  struct capy_bookmark bookmarks[CAPY_APP_MAX_BOOKMARKS];
  size_t bookmark_count;
  struct capy_bookmark history[CAPY_APP_MAX_GLOBAL_HIST];
  size_t history_count;
  struct capy_dl_record downloads[CAPY_APP_MAX_DOWNLOADS];
  size_t download_count;
};

/* Lifecycle */
struct capy_app *capy_app_create(struct capy_platform *plat,
                                 int32_t width, int32_t height,
                                 enum capy_theme_mode theme);
void capy_app_destroy(struct capy_app *app);

/* Tabs & navigation */
int capy_app_new_tab(struct capy_app *app, const char *url, int is_private);
void capy_app_close_tab(struct capy_app *app, size_t idx);
int capy_app_navigate(struct capy_app *app, struct capy_tab *tab,
                      const char *url, int push_hist);
void capy_app_go_back(struct capy_app *app);
void capy_app_go_forward(struct capy_app *app);
void capy_app_reload(struct capy_app *app);

/* Rendering & event loop */
void capy_app_render(struct capy_app *app);
void capy_app_handle_event(struct capy_app *app, const struct capy_plat_event *ev);
int capy_app_tick(struct capy_app *app, uint64_t now_ms);
int capy_app_run_interactive(struct capy_app *app, const char *initial_url);
int capy_app_headless_png(struct capy_app *app, const char *url,
                          const char *out_png, uint32_t wait_ms);
int capy_app_headless_content_png(struct capy_app *app, const char *url,
                                  const char *out_png, uint32_t wait_ms);
int capy_app_headless_devtools_png(struct capy_app *app, const char *url,
                                   const char *out_png, uint32_t wait_ms);

/* Runtime internals (capybrowser_runtime.c) */
void capy_rt_free_tab_data(struct capy_tab *tab);
int capy_rt_load_url(struct capy_app *app, struct capy_tab *tab,
                     const char *url);
int capy_rt_load_html(struct capy_app *app, struct capy_tab *tab,
                      const char *base_url, const char *html, size_t html_len);
int capy_rt_relayout(struct capy_app *app, struct capy_tab *tab,
                     int32_t viewport_w, int32_t viewport_h);
int capy_rt_tick(struct capy_app *app, struct capy_tab *tab, uint64_t now_ms);
int capy_rt_same_origin(const char *a_url, const char *b_url);
int capy_rt_resolve_url(const char *base, const char *ref,
                        char *out, size_t cap);
void capy_rt_free_tab_images(struct capy_tab *tab);
int capy_rt_img_size_lookup(void *ctx, const char *src, size_t src_len,
                            uint32_t *w, uint32_t *h);
void capy_rt_prefetch_images(struct capy_app *app, struct capy_tab *tab);
int capy_rt_resolve_image(void *ctx, const char *url, size_t url_len,
                          const uint32_t **out_px, uint32_t *out_w,
                          uint32_t *out_h);
int capy_rt_resolve_canvas(void *ctx, size_t dom_node,
                           const uint32_t **out_px, uint32_t *out_w,
                           uint32_t *out_h);
void capy_rt_cookie_header(const struct capy_app *app, const char *url,
                           char *out, size_t cap);
void capy_rt_store_set_cookies(struct capy_app *app, const char *url,
                               const char *raw_headers, int ephemeral);

/* Isolated iframe runtime (capybrowser_iframe.c) */
void capy_rt_populate_location(struct j2_vm *vm, const char *url);
void capy_iframe_free_all(struct capy_tab *tab);
void capy_iframe_sync(struct capy_app *app, struct capy_tab *tab);
void capy_iframe_drain_replies(struct capy_tab *tab);
int capy_iframe_post_message_cb(void *ctx, size_t iframe_node_id,
                                const char *target_origin,
                                const char *msg_json, size_t msg_len);
int capy_iframe_resolve_render(void *ctx, size_t dom_node,
                               uint32_t *out, uint32_t ow, uint32_t oh,
                               int32_t x, int32_t y, int32_t w, int32_t h,
                               int32_t cx0, int32_t cy0,
                               int32_t cx1, int32_t cy1);

#endif /* CAPYBROWSER_APP_H */
