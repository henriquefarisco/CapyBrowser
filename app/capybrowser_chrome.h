/*
 * Portable macOS/Windows-inspired browser chrome (tab strip, pill URL bar,
 * circular SDF vector icon buttons, smart collapsible status banner,
 * find-in-page bar, popovers, thin rounded scrollbar, light/dark themes).
 */
#ifndef CAPYBROWSER_CHROME_H
#define CAPYBROWSER_CHROME_H

#include <stddef.h>
#include <stdint.h>

#include "capy_platform.h"

#define CAPY_CHROME_MAX_TABS 16u
#define CAPY_CHROME_TABBAR_H 38
#define CAPY_CHROME_TOOLBAR_H 46
#define CAPY_CHROME_BANNER_H 28
#define CAPY_CHROME_FINDBAR_H 36

enum capy_theme_mode {
  CAPY_THEME_LIGHT = 0,
  CAPY_THEME_DARK  = 1
};

enum capy_popover_kind {
  CAPY_POP_NONE = 0,
  CAPY_POP_TLS,
  CAPY_POP_PRIVACY,
  CAPY_POP_DOWNLOADS,
  CAPY_POP_MENU
};

enum capy_chrome_action_kind {
  CAPY_ACT_NONE = 0,
  CAPY_ACT_TAB_SELECT,
  CAPY_ACT_TAB_CLOSE,
  CAPY_ACT_TAB_NEW,
  CAPY_ACT_BACK,
  CAPY_ACT_FORWARD,
  CAPY_ACT_RELOAD,
  CAPY_ACT_URL_BAR,
  CAPY_ACT_TLS_POPOVER,
  CAPY_ACT_BOOKMARK_TOGGLE,
  CAPY_ACT_PRIVACY_POPOVER,
  CAPY_ACT_DOWNLOADS_POPOVER,
  CAPY_ACT_MENU_POPOVER,
  CAPY_ACT_BANNER_CLOSE,
  CAPY_ACT_FIND_INPUT,
  CAPY_ACT_FIND_PREV,
  CAPY_ACT_FIND_NEXT,
  CAPY_ACT_FIND_CLOSE,
  CAPY_ACT_SCROLLBAR_TRACK,
  CAPY_ACT_SCROLLBAR_THUMB,
  /* Popover menu items */
  CAPY_ACT_TOGGLE_PRIVATE,
  CAPY_ACT_TOGGLE_BLOCK_3P,
  CAPY_ACT_TOGGLE_THEME,
  CAPY_ACT_ZOOM_IN,
  CAPY_ACT_ZOOM_OUT,
  CAPY_ACT_ZOOM_RESET,
  CAPY_ACT_OPEN_FIND,
  CAPY_ACT_OPEN_BOOKMARKS,
  CAPY_ACT_OPEN_HISTORY,
  CAPY_ACT_NEW_PRIVATE_TAB,
  CAPY_ACT_CONTENT_AREA
};

struct capy_chrome_action {
  enum capy_chrome_action_kind kind;
  int index;
};

struct capy_chrome_tab_info {
  const char *title;
  const char *url;
  int loading;
  int is_https;
  int is_private;
};

struct capy_chrome_dl_item {
  const char *filename;
  const char *status;
  size_t bytes;
};

struct capy_chrome_state {
  enum capy_theme_mode theme;
  int32_t win_w;
  int32_t win_h;
  int32_t mouse_x;
  int32_t mouse_y;

  size_t tab_count;
  size_t active_tab;
  struct capy_chrome_tab_info tabs[CAPY_CHROME_MAX_TABS];

  int can_back;
  int can_forward;
  int loading;
  int is_https;
  int cert_verified;
  int is_bookmarked;
  int is_private;
  int block_third_party;
  uint32_t blocked_count;
  uint32_t zoom_pct;

  const char *url_text;
  size_t url_len;
  int url_focused;
  size_t url_cursor;

  /* TLS popover details */
  const char *tls_version;
  const char *tls_cipher;
  const char *alpn_proto;
  const char *cert_subject;
  const char *cert_issuer;

  /* Collapsible status banner */
  int show_banner;
  int banner_is_error;
  const char *banner_text;

  /* Find-in-page bar */
  int show_find;
  const char *find_text;
  size_t find_len;
  int find_active;
  int find_total;

  /* Popover */
  enum capy_popover_kind popover;
  const struct capy_chrome_dl_item *dl_items;
  size_t dl_count;

  /* Scrollbar */
  int32_t content_height;
  int32_t scroll_y;
};

/* Vertical height occupied by top chrome (tabbar + toolbar + optional bars). */
int32_t capy_chrome_top_height(const struct capy_chrome_state *st);

/* Paint chrome (tabbar, toolbar, banner, findbar, scrollbar, active popover). */
void capy_chrome_paint(struct capy_platform *plat, uint32_t *buf,
                       uint32_t w, uint32_t h,
                       const struct capy_chrome_state *st);

/* Hit-test pointer against chrome elements (including open popovers). */
struct capy_chrome_action capy_chrome_hit_test(
    const struct capy_chrome_state *st, int32_t x, int32_t y);

/* Compute scrollbar thumb rect in window coords. Returns 0 if no scrollbar. */
int capy_chrome_scrollbar_rect(const struct capy_chrome_state *st,
                               int32_t *track_y, int32_t *track_h,
                               int32_t *thumb_y, int32_t *thumb_h);

#endif /* CAPYBROWSER_CHROME_H */
