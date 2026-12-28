/*
 * Collapsible bottom DevTools drawer (Console, Errors, Network) for
 * CapyBrowser desktop shell.
 */
#ifndef CAPYBROWSER_DEVTOOLS_H
#define CAPYBROWSER_DEVTOOLS_H

#include <stddef.h>
#include <stdint.h>

#include "capybrowser_chrome.h"

#define CAPY_DEVTOOLS_H 196
#define CAPY_DT_MAX_CON 32u
#define CAPY_DT_MAX_ERR 32u
#define CAPY_DT_MAX_NET 64u

enum capy_devtools_tab {
  CAPY_DT_CONSOLE = 0,
  CAPY_DT_ERRORS  = 1,
  CAPY_DT_NETWORK = 2
};

struct capy_dt_con_entry {
  int level; /* 0=log, 1=warn, 2=error */
  char msg[192];
};

struct capy_dt_err_entry {
  char msg[192];
};

struct capy_dt_net_entry {
  char method[12];
  char url[192];
  char proto[12];
  int status;
  size_t bytes;
};

struct capy_devtools_log {
  struct capy_dt_con_entry con[CAPY_DT_MAX_CON];
  size_t con_count;
  struct capy_dt_err_entry errs[CAPY_DT_MAX_ERR];
  size_t err_count;
  struct capy_dt_net_entry net[CAPY_DT_MAX_NET];
  size_t net_count;
};

struct capy_tab;

void capy_dt_log_console(struct capy_tab *tab, int level, const char *msg);
void capy_dt_log_error(struct capy_tab *tab, const char *msg);
void capy_dt_log_net(struct capy_tab *tab, const char *method, const char *url,
                     int status, size_t bytes, int http_minor, int tls_used);
void capy_dt_clear(struct capy_tab *tab, enum capy_devtools_tab which);
void capy_dt_free(struct capy_tab *tab);

void capy_dt_paint(struct capy_platform *plat, uint32_t *fb,
                   uint32_t win_w, uint32_t win_h, int32_t y_top,
                   enum capy_theme_mode theme, enum capy_devtools_tab active_tab,
                   const struct capy_tab *tab, int32_t mouse_x, int32_t mouse_y);

/* Returns: 0 = not hit, 1..3 = select tab (val-1), 4 = close drawer, 5 = consumed, 6 = clear */
int capy_dt_hit_test(int32_t win_w, int32_t y_top, int32_t x, int32_t y);

#endif /* CAPYBROWSER_DEVTOOLS_H */
