/*
 * Collapsible bottom DevTools drawer renderer, hit-tester, and per-tab
 * console/error/network ring buffers.
 */
#include "capybrowser_devtools.h"
#include "capybrowser_app.h"
#include "capybrowser_render.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void dt_copy(char *dst, size_t cap, const char *src) {
  size_t i = 0u;
  if (!dst || cap == 0u) return;
  if (!src) { dst[0] = '\0'; return; }
  while (src[i] && i + 1u < cap) { dst[i] = src[i]; i++; }
  dst[i] = '\0';
}

static struct capy_devtools_log *dt_ensure(struct capy_tab *tab) {
  if (!tab) return NULL;
  if (!tab->devtools)
    tab->devtools = (struct capy_devtools_log *)calloc(1u, sizeof(*tab->devtools));
  return tab->devtools;
}

void capy_dt_free(struct capy_tab *tab) {
  if (!tab) return;
  free(tab->devtools);
  tab->devtools = NULL;
}

void capy_dt_log_console(struct capy_tab *tab, int level, const char *msg) {
  struct capy_devtools_log *dt;
  size_t i;
  if (!msg || !msg[0]) return;
  dt = dt_ensure(tab);
  if (!dt) return;
  if (dt->con_count >= CAPY_DT_MAX_CON) {
    for (i = 1u; i < CAPY_DT_MAX_CON; ++i) dt->con[i - 1u] = dt->con[i];
    dt->con_count = CAPY_DT_MAX_CON - 1u;
  }
  dt->con[dt->con_count].level = (level < 0) ? 0 : (level > 2 ? 2 : level);
  dt_copy(dt->con[dt->con_count].msg, sizeof(dt->con[0].msg), msg);
  dt->con_count++;
}

void capy_dt_log_error(struct capy_tab *tab, const char *msg) {
  struct capy_devtools_log *dt;
  size_t i;
  if (!msg || !msg[0]) return;
  dt = dt_ensure(tab);
  if (!dt) return;
  if (dt->err_count > 0u && strcmp(dt->errs[dt->err_count - 1u].msg, msg) == 0)
    return;
  if (dt->err_count >= CAPY_DT_MAX_ERR) {
    for (i = 1u; i < CAPY_DT_MAX_ERR; ++i) dt->errs[i - 1u] = dt->errs[i];
    dt->err_count = CAPY_DT_MAX_ERR - 1u;
  }
  dt_copy(dt->errs[dt->err_count++].msg, sizeof(dt->errs[0].msg), msg);
}

void capy_dt_clear(struct capy_tab *tab, enum capy_devtools_tab which) {
  if (!tab) return;
  if (which == CAPY_DT_CONSOLE) {
    if (tab->vm) {
      tab->vm->console_len = 0u;
      tab->vm->console_log[0] = '\0';
    }
    if (tab->devtools) tab->devtools->con_count = 0u;
  } else if (which == CAPY_DT_ERRORS) {
    if (tab->devtools) tab->devtools->err_count = 0u;
  } else {
    if (tab->devtools) tab->devtools->net_count = 0u;
  }
}

void capy_dt_log_net(struct capy_tab *tab, const char *method, const char *url,
                     int status, size_t bytes, int http_minor, int tls_used) {
  struct capy_devtools_log *dt;
  struct capy_dt_net_entry *e;
  size_t i;
  if (!tab || !url || !url[0]) return;
  dt = dt_ensure(tab);
  if (!dt) return;
  if (dt->net_count >= CAPY_DT_MAX_NET) {
    for (i = 1u; i < CAPY_DT_MAX_NET; ++i) dt->net[i - 1u] = dt->net[i];
    dt->net_count = CAPY_DT_MAX_NET - 1u;
  }
  e = &dt->net[dt->net_count++];
  dt_copy(e->method, sizeof(e->method), method && method[0] ? method : "GET");
  dt_copy(e->url, sizeof(e->url), url);
  snprintf(e->proto, sizeof(e->proto), "%s%s",
           http_minor == 2 ? "h2" : "h1.1", tls_used ? "+tls" : "");
  e->status = status;
  e->bytes = bytes;
}

static void dt_text(struct capy_platform *plat, uint32_t *fb,
                    uint32_t w, uint32_t h, int32_t x, int32_t y,
                    int32_t max_x, const char *s, size_t len,
                    uint32_t px, int bold, uint32_t argb) {
  struct capy_font_draw_opts fo;
  if (!plat || !s || len == 0u || max_x <= x) return;
  memset(&fo, 0, sizeof(fo));
  fo.clip_x0 = x; fo.clip_y0 = 0; fo.clip_x1 = max_x; fo.clip_y1 = (int32_t)h;
  fo.size_px = px; fo.bold = bold; fo.mono = 1; fo.argb = argb; fo.opacity = 255u;
  capy_plat_font_draw_utf8(plat, fb, w, h, x, y, s, len, &fo);
}

static int dt_in(int32_t x, int32_t y, int32_t rx, int32_t ry,
                 int32_t rw, int32_t rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

int capy_dt_hit_test(int32_t win_w, int32_t y_top, int32_t x, int32_t y) {
  if (y < y_top) return 0;
  if (y < y_top + 30) {
    if (x >= win_w - 32) return 4;
    if (x >= win_w - 92 && x < win_w - 36) return 6;
    if (x >= 8 && x < 104) return 1;
    if (x >= 108 && x < 212) return 2;
    if (x >= 216 && x < 332) return 3;
  }
  return 5;
}

void capy_dt_paint(struct capy_platform *plat, uint32_t *fb,
                   uint32_t win_w, uint32_t win_h, int32_t y_top,
                   enum capy_theme_mode theme, enum capy_devtools_tab active_tab,
                   const struct capy_tab *tab, int32_t mouse_x, int32_t mouse_y) {
  int dark = (theme == CAPY_THEME_DARK);
  uint32_t bg = dark ? 0xFF181B22u : 0xFFFFFFFFu;
  uint32_t bar_bg = dark ? 0xFF20242Du : 0xFFF1F5F9u;
  uint32_t line_c = dark ? 0xFF333946u : 0xFFD9DEE6u;
  uint32_t fg = dark ? 0xFFE2E8F0u : 0xFF0F172Au;
  uint32_t muted = dark ? 0xFF94A3B8u : 0xFF64748Bu;
  uint32_t accent = dark ? 0xFF38BDF8u : 0xFF0F766Eu;
  uint32_t warn_c = dark ? 0xFFFBBF24u : 0xFFB45309u;
  uint32_t err_c = dark ? 0xFFF87171u : 0xFFDC2626u;
  uint32_t ok_c = dark ? 0xFF34D399u : 0xFF059669u;
  int32_t dh = (int32_t)win_h - y_top;
  int32_t ry, i;
  char labels[3][40];
  int32_t tx[3] = {8, 108, 216};
  int32_t tw[3] = {96, 104, 116};
  size_t n_err = (tab && tab->devtools) ? tab->devtools->err_count : 0u;
  size_t n_net = (tab && tab->devtools) ? tab->devtools->net_count : 0u;
  char buf[280];

  if (!fb || dh <= 32) return;
  snprintf(labels[0], sizeof(labels[0]), "Console");
  if (n_err > 0u) snprintf(labels[1], sizeof(labels[1]), "Errors (%zu)", n_err);
  else snprintf(labels[1], sizeof(labels[1]), "Errors");
  if (n_net > 0u) snprintf(labels[2], sizeof(labels[2]), "Network (%zu)", n_net);
  else snprintf(labels[2], sizeof(labels[2]), "Network");
  capy_gfx_fill_rrect(fb, win_w, win_h, 0, 0, (int32_t)win_w, (int32_t)win_h,
                      0, y_top, (int32_t)win_w, dh, 0, bg, 255u);
  capy_gfx_fill_rrect(fb, win_w, win_h, 0, 0, (int32_t)win_w, (int32_t)win_h,
                      0, y_top, (int32_t)win_w, 30, 0, bar_bg, 255u);
  capy_gfx_fill_rrect(fb, win_w, win_h, 0, 0, (int32_t)win_w, (int32_t)win_h,
                      0, y_top, (int32_t)win_w, 1, 0, line_c, 255u);
  capy_gfx_fill_rrect(fb, win_w, win_h, 0, 0, (int32_t)win_w, (int32_t)win_h,
                      0, y_top + 29, (int32_t)win_w, 1, 0, line_c, 255u);

  for (i = 0; i < 3; ++i) {
    int act = ((int)active_tab == i);
    int hov = dt_in(mouse_x, mouse_y, tx[i], y_top + 2, tw[i], 26);
    if (hov && !act)
      capy_gfx_fill_rrect(fb, win_w, win_h, 0, 0, (int32_t)win_w, (int32_t)win_h,
                          tx[i], y_top + 3, tw[i], 24, 5, line_c, 128u);
    dt_text(plat, fb, win_w, win_h, tx[i] + 12, y_top + 8, tx[i] + tw[i] - 4,
            labels[i], strlen(labels[i]), 11u, act, act ? accent : muted);
    if (act)
      capy_gfx_fill_rrect(fb, win_w, win_h, 0, 0, (int32_t)win_w, (int32_t)win_h,
                          tx[i] + 6, y_top + 28, tw[i] - 12, 2, 1, accent, 255u);
  }
  /* Clear button + close 'x' */
  {
    int32_t cx = (int32_t)win_w - 92;
    int hov = dt_in(mouse_x, mouse_y, cx, y_top + 5, 56, 20);
    capy_gfx_fill_rrect(fb, win_w, win_h, 0, 0, (int32_t)win_w, (int32_t)win_h,
                        cx, y_top + 5, 56, 20, 5, hov ? line_c : bg, 255u);
    capy_gfx_stroke_rrect(fb, win_w, win_h, 0, 0, (int32_t)win_w, (int32_t)win_h,
                          cx, y_top + 5, 56, 20, 5, 1, line_c, 255u);
    dt_text(plat, fb, win_w, win_h, cx + 11, y_top + 8, cx + 52, "Clear", 5u, 11u, 0, muted);
  }
  dt_text(plat, fb, win_w, win_h, (int32_t)win_w - 22, y_top + 8,
          (int32_t)win_w - 6, "x", 1u, 12u, 1, muted);

  ry = y_top + 38;
  if (!tab) return;
  if (active_tab == CAPY_DT_CONSOLE) {
    const struct capy_devtools_log *dt = tab->devtools;
    int printed = 0;
    if (tab->vm && tab->vm->console_len > 0u) {
      const char *p = tab->vm->console_log;
      const char *end = p + tab->vm->console_len;
      while (p < end && ry + 16 < (int32_t)win_h) {
        const char *nl = (const char *)memchr(p, '\n', (size_t)(end - p));
        size_t ll = nl ? (size_t)(nl - p) : (size_t)(end - p);
        if (ll > 0u) {
          uint32_t lc = fg;
          if (ll >= 6u && strncmp(p, "[warn]", 6u) == 0) lc = warn_c;
          else if (ll >= 7u && strncmp(p, "[error]", 7u) == 0) lc = err_c;
          dt_text(plat, fb, win_w, win_h, 14, ry, (int32_t)win_w - 14,
                  p, ll, 11u, 0, lc);
          ry += 17;
          printed = 1;
        }
        p = nl ? (nl + 1) : end;
      }
    }
    if (dt && dt->con_count > 0u) {
      size_t k, start = dt->con_count > 8u ? dt->con_count - 8u : 0u;
      for (k = start; k < dt->con_count && ry + 16 < (int32_t)win_h; ++k) {
        uint32_t lc = (dt->con[k].level == 2) ? err_c :
                      (dt->con[k].level == 1 ? warn_c : fg);
        dt_text(plat, fb, win_w, win_h, 14, ry, (int32_t)win_w - 14,
                dt->con[k].msg, strlen(dt->con[k].msg), 11u, 0, lc);
        ry += 17;
        printed = 1;
      }
    }
    if (!printed) {
      dt_text(plat, fb, win_w, win_h, 14, ry, (int32_t)win_w - 14,
              "(no console output)", 19u, 11u, 0, muted);
    }
  } else if (active_tab == CAPY_DT_ERRORS) {
    const struct capy_devtools_log *dt = tab->devtools;
    if (!dt || dt->err_count == 0u) {
      dt_text(plat, fb, win_w, win_h, 14, ry, (int32_t)win_w - 14,
              "(0 errors)", 10u, 11u, 0, ok_c);
    } else {
      size_t k, start = dt->err_count > 8u ? dt->err_count - 8u : 0u;
      for (k = start; k < dt->err_count && ry + 16 < (int32_t)win_h; ++k) {
        dt_text(plat, fb, win_w, win_h, 14, ry, (int32_t)win_w - 14,
                dt->errs[k].msg, strlen(dt->errs[k].msg), 11u, 0, err_c);
        ry += 17;
      }
    }
  } else {
    const struct capy_devtools_log *dt = tab->devtools;
    if (!dt || dt->net_count == 0u) {
      dt_text(plat, fb, win_w, win_h, 14, ry, (int32_t)win_w - 14,
              "(no network requests recorded)", 29u, 11u, 0, muted);
    } else {
      size_t k, start = dt->net_count > 8u ? dt->net_count - 8u : 0u;
      for (k = start; k < dt->net_count && ry + 16 < (int32_t)win_h; ++k) {
        const struct capy_dt_net_entry *e = &dt->net[k];
        uint32_t sc = (e->status >= 200 && e->status < 400) ? ok_c : err_c;
        snprintf(buf, sizeof(buf), "%3d  %-4s %-9s %7zu B  %s",
                 e->status, e->method, e->proto, e->bytes, e->url);
        dt_text(plat, fb, win_w, win_h, 14, ry, (int32_t)win_w - 14,
                buf, strlen(buf), 11u, 0, sc);
        ry += 17;
      }
    }
  }
}
