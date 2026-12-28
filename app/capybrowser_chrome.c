/*
 * Portable macOS/Windows-inspired browser chrome renderer & hit-tester.
 */
#include "capybrowser_chrome.h"
#include "capybrowser_render.h"

#include <stdio.h>
#include <string.h>

struct theme_pal {
  uint32_t tabbar_bg;
  uint32_t toolbar_bg;
  uint32_t tab_inactive_hover;
  uint32_t url_bg;
  uint32_t url_border;
  uint32_t url_focus;
  uint32_t hairline;
  uint32_t text_main;
  uint32_t text_muted;
  uint32_t btn_hover;
  uint32_t accent;
  uint32_t ok_green;
  uint32_t warn_amber;
  uint32_t err_red;
  uint32_t pop_bg;
  uint32_t pop_border;
  uint32_t banner_bg;
  uint32_t banner_err_bg;
  uint32_t scroll_thumb;
  uint32_t scroll_hover;
};

static struct theme_pal get_pal(enum capy_theme_mode mode, int is_private) {
  struct theme_pal p;
  if (mode == CAPY_THEME_DARK || is_private) {
    p.tabbar_bg = is_private ? 0xFF1A1625u : 0xFF181A1Fu;
    p.toolbar_bg = is_private ? 0xFF252035u : 0xFF23262Eu;
    p.tab_inactive_hover = 0xFF2C2F39u;
    p.url_bg = 0xFF15171Bu;
    p.url_border = 0xFF3A3F4Bu;
    p.url_focus = is_private ? 0xFFA855F7u : 0xFF3B82F6u;
    p.hairline = 0xFF323640u;
    p.text_main = 0xFFF1F5F9u;
    p.text_muted = 0xFF94A3B8u;
    p.btn_hover = 0xFF333844u;
    p.accent = is_private ? 0xFFA855F7u : 0xFF38BDF8u;
    p.ok_green = 0xFF34D399u;
    p.warn_amber = 0xFFFBBF24u;
    p.err_red = 0xFFF87171u;
    p.pop_bg = 0xFF262A34u;
    p.pop_border = 0xFF3F4554u;
    p.banner_bg = 0xFF1E293Bu;
    p.banner_err_bg = 0xFF3B181Eu;
    p.scroll_thumb = 0x70CBD5E1u;
    p.scroll_hover = 0xA0CBD5E1u;
  } else {
    p.tabbar_bg = 0xFFEEF1F5u;
    p.toolbar_bg = 0xFFFFFFFFu;
    p.tab_inactive_hover = 0xFFE3E7EEu;
    p.url_bg = 0xFFF3F5F8u;
    p.url_border = 0xFFD9DEE6u;
    p.url_focus = 0xFF2563EBu;
    p.hairline = 0xFFE2E6ECu;
    p.text_main = 0xFF0F172Au;
    p.text_muted = 0xFF64748Bu;
    p.btn_hover = 0xFFEDF0F5u;
    p.accent = 0xFF0F766Eu;
    p.ok_green = 0xFF047857u;
    p.warn_amber = 0xFFB45309u;
    p.err_red = 0xFFDC2626u;
    p.pop_bg = 0xFFFFFFFFu;
    p.pop_border = 0xFFDDE2EBu;
    p.banner_bg = 0xFFF1F5F9u;
    p.banner_err_bg = 0xFFFEF2F2u;
    p.scroll_thumb = 0x55475569u;
    p.scroll_hover = 0x90475569u;
  }
  return p;
}

static int in_rect(int32_t x, int32_t y, int32_t rx, int32_t ry,
                   int32_t rw, int32_t rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void draw_text_clip(struct capy_platform *plat, uint32_t *buf,
                           uint32_t w, uint32_t h, int32_t x, int32_t y,
                           int32_t max_x, const char *s, size_t len,
                           uint32_t px, int bold, uint32_t argb) {
  struct capy_font_draw_opts fo;
  if (!plat || !s || len == 0u || max_x <= x) return;
  memset(&fo, 0, sizeof(fo));
  fo.clip_x0 = x; fo.clip_y0 = 0; fo.clip_x1 = max_x; fo.clip_y1 = (int32_t)h;
  fo.size_px = px; fo.bold = bold; fo.argb = argb; fo.opacity = 255u;
  capy_plat_font_draw_utf8(plat, buf, w, h, x, y, s, len, &fo);
}

static void draw_truncated_title(struct capy_platform *plat, uint32_t *buf,
                                 uint32_t w, uint32_t h, int32_t x, int32_t y,
                                 int32_t avail_w, const char *s, uint32_t px,
                                 uint32_t argb) {
  size_t len;
  char tmp[128];
  if (!s || !s[0]) s = "New Tab";
  len = strlen(s);
  if (len >= sizeof(tmp)) len = sizeof(tmp) - 1u;
  memcpy(tmp, s, len); tmp[len] = '\0';
  if (capy_plat_font_measure_px(plat, tmp, len, px, 0, 0) > (uint32_t)avail_w) {
    while (len > 1u && capy_plat_font_measure_px(plat, tmp, len, px, 0, 0) + 12u > (uint32_t)avail_w) {
      len--;
      while (len > 0u && ((unsigned char)tmp[len] & 0xC0u) == 0x80u) len--;
    }
    if (len + 3u < sizeof(tmp)) {
      tmp[len++] = '.'; tmp[len++] = '.'; tmp[len++] = '.'; tmp[len] = '\0';
    }
  }
  draw_text_clip(plat, buf, w, h, x, y, x + avail_w, tmp, len, px, 0, argb);
}

int32_t capy_chrome_top_height(const struct capy_chrome_state *st) {
  int32_t h = CAPY_CHROME_TABBAR_H + CAPY_CHROME_TOOLBAR_H;
  if (!st) return h;
  if (st->show_banner) h += CAPY_CHROME_BANNER_H;
  if (st->show_find) h += CAPY_CHROME_FINDBAR_H;
  return h;
}

static int32_t calc_tab_w(const struct capy_chrome_state *st) {
  size_t cnt = st->tab_count ? st->tab_count : 1u;
  int32_t avail = st->win_w - 58;
  int32_t tw = avail / (int32_t)cnt;
  if (tw > 220) tw = 220;
  if (tw < 64) tw = 64;
  return tw;
}

/* Crisp SDF vector icons (100% font-independent, zero tofu). */
static void icon_back(uint32_t *b, uint32_t w, uint32_t h, float cx, float cy, uint32_t c) {
  capy_gfx_draw_line(b, w, h, cx + 6, cy, cx - 5, cy, 1.8f, c);
  capy_gfx_draw_line(b, w, h, cx - 5, cy, cx, cy - 5, 1.8f, c);
  capy_gfx_draw_line(b, w, h, cx - 5, cy, cx, cy + 5, 1.8f, c);
}

static void icon_fwd(uint32_t *b, uint32_t w, uint32_t h, float cx, float cy, uint32_t c) {
  capy_gfx_draw_line(b, w, h, cx - 6, cy, cx + 5, cy, 1.8f, c);
  capy_gfx_draw_line(b, w, h, cx + 5, cy, cx, cy - 5, 1.8f, c);
  capy_gfx_draw_line(b, w, h, cx + 5, cy, cx, cy + 5, 1.8f, c);
}

static void icon_reload(uint32_t *b, uint32_t w, uint32_t h, float cx, float cy,
                        uint32_t c, int loading) {
  if (loading) {
    capy_gfx_draw_line(b, w, h, cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f, 1.8f, c);
    capy_gfx_draw_line(b, w, h, cx + 4.5f, cy - 4.5f, cx - 4.5f, cy + 4.5f, 1.8f, c);
  } else {
    capy_gfx_draw_circle_stroke(b, w, h, cx, cy, 5.5f, 1.7f, c);
    capy_gfx_draw_line(b, w, h, cx + 2.5f, cy - 5.2f, cx + 6.5f, cy - 5.0f, 1.7f, c);
    capy_gfx_draw_line(b, w, h, cx + 5.8f, cy - 2.0f, cx + 6.5f, cy - 5.0f, 1.7f, c);
  }
}

static void icon_lock(uint32_t *b, uint32_t w, uint32_t h, int32_t cx, int32_t cy,
                      int is_https, uint32_t c) {
  if (is_https) {
    capy_gfx_draw_circle_stroke(b, w, h, (float)cx, (float)cy - 2.5f, 3.0f, 1.5f, c);
    capy_gfx_fill_rrect(b, w, h, 0, 0, (int32_t)w, (int32_t)h,
                        cx - 5, cy - 1, 10, 8, 2, c, 255u);
  } else {
    capy_gfx_draw_circle_stroke(b, w, h, (float)cx, (float)cy, 5.5f, 1.5f, c);
    capy_gfx_draw_line(b, w, h, (float)cx, (float)cy - 2.5f, (float)cx, (float)cy + 0.8f, 1.5f, c);
    capy_gfx_fill_rrect(b, w, h, 0, 0, (int32_t)w, (int32_t)h,
                        cx - 1, cy + 2, 2, 2, 1, c, 255u);
  }
}

static void icon_star(uint32_t *b, uint32_t w, uint32_t h, float cx, float cy,
                      int filled, uint32_t c) {
  float r = 5.5f;
  if (filled) {
    capy_gfx_fill_rrect(b, w, h, 0, 0, (int32_t)w, (int32_t)h,
                        (int32_t)(cx - 4), (int32_t)(cy - 4), 8, 8, 4, c, 255u);
  } else {
    capy_gfx_draw_line(b, w, h, cx, cy - r, cx + 4.5f, cy + r, 1.5f, c);
    capy_gfx_draw_line(b, w, h, cx, cy - r, cx - 4.5f, cy + r, 1.5f, c);
    capy_gfx_draw_line(b, w, h, cx - 5.5f, cy - 1.5f, cx + 5.5f, cy - 1.5f, 1.5f, c);
    capy_gfx_draw_line(b, w, h, cx - 5.5f, cy - 1.5f, cx + 4.5f, cy + r, 1.5f, c);
    capy_gfx_draw_line(b, w, h, cx + 5.5f, cy - 1.5f, cx - 4.5f, cy + r, 1.5f, c);
  }
}

static void icon_shield(uint32_t *b, uint32_t w, uint32_t h, float cx, float cy, uint32_t c) {
  capy_gfx_draw_line(b, w, h, cx, cy - 6.5f, cx + 5.5f, cy - 4.0f, 1.6f, c);
  capy_gfx_draw_line(b, w, h, cx, cy - 6.5f, cx - 5.5f, cy - 4.0f, 1.6f, c);
  capy_gfx_draw_line(b, w, h, cx + 5.5f, cy - 4.0f, cx + 4.0f, cy + 2.5f, 1.6f, c);
  capy_gfx_draw_line(b, w, h, cx - 5.5f, cy - 4.0f, cx - 4.0f, cy + 2.5f, 1.6f, c);
  capy_gfx_draw_line(b, w, h, cx + 4.0f, cy + 2.5f, cx, cy + 6.5f, 1.6f, c);
  capy_gfx_draw_line(b, w, h, cx - 4.0f, cy + 2.5f, cx, cy + 6.5f, 1.6f, c);
}

static void icon_download(uint32_t *b, uint32_t w, uint32_t h, float cx, float cy, uint32_t c) {
  capy_gfx_draw_line(b, w, h, cx, cy - 6.0f, cx, cy + 3.0f, 1.8f, c);
  capy_gfx_draw_line(b, w, h, cx, cy + 3.0f, cx - 4.0f, cy - 1.0f, 1.7f, c);
  capy_gfx_draw_line(b, w, h, cx, cy + 3.0f, cx + 4.0f, cy - 1.0f, 1.7f, c);
  capy_gfx_draw_line(b, w, h, cx - 5.5f, cy + 6.0f, cx + 5.5f, cy + 6.0f, 1.8f, c);
}

static void icon_menu(uint32_t *b, uint32_t w, uint32_t h, int32_t cx, int32_t cy, uint32_t c) {
  capy_gfx_fill_rrect(b, w, h, 0, 0, (int32_t)w, (int32_t)h, cx - 1, cy - 6, 3, 3, 1, c, 255u);
  capy_gfx_fill_rrect(b, w, h, 0, 0, (int32_t)w, (int32_t)h, cx - 1, cy - 1, 3, 3, 1, c, 255u);
  capy_gfx_fill_rrect(b, w, h, 0, 0, (int32_t)w, (int32_t)h, cx - 1, cy + 4, 3, 3, 1, c, 255u);
}

static void icon_close(uint32_t *b, uint32_t w, uint32_t h, float cx, float cy, float sz, uint32_t c) {
  capy_gfx_draw_line(b, w, h, cx - sz, cy - sz, cx + sz, cy + sz, 1.5f, c);
  capy_gfx_draw_line(b, w, h, cx + sz, cy - sz, cx - sz, cy + sz, 1.5f, c);
}

static void icon_plus(uint32_t *b, uint32_t w, uint32_t h, float cx, float cy, uint32_t c) {
  capy_gfx_draw_line(b, w, h, cx - 5.0f, cy, cx + 5.0f, cy, 1.7f, c);
  capy_gfx_draw_line(b, w, h, cx, cy - 5.0f, cx, cy + 5.0f, 1.7f, c);
}

static uint32_t origin_dot_color(const char *url) {
  static const uint32_t palette[6] = {
      0xFF0F766Eu, 0xFF2563EBu, 0xFF7C3AEDu,
      0xFFDB2777u, 0xFFEA580Cu, 0xFF059669u};
  uint32_t h = 2166136261u;
  size_t i = 0u;
  if (!url) return palette[0];
  while (url[i] && i < 64u) { h ^= (unsigned char)url[i++]; h *= 16777619u; }
  return palette[h % 6u];
}

int capy_chrome_scrollbar_rect(const struct capy_chrome_state *st,
                               int32_t *track_y, int32_t *track_h,
                               int32_t *thumb_y, int32_t *thumb_h) {
  int32_t top = capy_chrome_top_height(st);
  int32_t vh = st->win_h - top;
  int32_t th, ty, max_scroll;
  if (!st || vh <= 20 || st->content_height <= vh) return 0;
  max_scroll = st->content_height - vh;
  th = (int32_t)(((int64_t)vh * vh) / st->content_height);
  if (th < 28) th = 28;
  if (th > vh - 8) th = vh - 8;
  ty = top + 4 + (int32_t)(((int64_t)(vh - 8 - th) * st->scroll_y) / max_scroll);
  if (track_y) *track_y = top;
  if (track_h) *track_h = vh;
  if (thumb_y) *thumb_y = ty;
  if (thumb_h) *thumb_h = th;
  return 1;
}

static void url_bar_rect(const struct capy_chrome_state *st,
                         int32_t *ux, int32_t *uy, int32_t *uw, int32_t *uh) {
  *ux = 118;
  *uy = CAPY_CHROME_TABBAR_H + 7;
  *uw = st->win_w - 118 - 118;
  if (*uw < 140) *uw = 140;
  *uh = 32;
}

static void popover_rect(const struct capy_chrome_state *st,
                         int32_t *px, int32_t *py, int32_t *pw, int32_t *ph) {
  int32_t ux, uy, uw, uh;
  int32_t base_y = CAPY_CHROME_TABBAR_H + CAPY_CHROME_TOOLBAR_H - 2;
  url_bar_rect(st, &ux, &uy, &uw, &uh);
  switch (st->popover) {
  case CAPY_POP_TLS:
    *px = ux; *py = base_y; *pw = 320; *ph = 158; break;
  case CAPY_POP_PRIVACY:
    *px = st->win_w - 286; *py = base_y; *pw = 272; *ph = 148; break;
  case CAPY_POP_DOWNLOADS:
    *px = st->win_w - 306; *py = base_y; *pw = 292;
    *ph = 56 + (int32_t)(st->dl_count ? (st->dl_count > 5 ? 5 : st->dl_count) : 1) * 30;
    break;
  case CAPY_POP_MENU:
    *px = st->win_w - 240; *py = base_y; *pw = 228; *ph = 276; break;
  default:
    *px = *py = *pw = *ph = 0; break;
  }
  if (*px < 8) *px = 8;
}

static void paint_popover(struct capy_platform *plat, uint32_t *buf,
                          uint32_t w, uint32_t h,
                          const struct capy_chrome_state *st,
                          const struct theme_pal *pal) {
  int32_t px, py, pw, ph, row_y;
  char line[160];
  if (st->popover == CAPY_POP_NONE) return;
  popover_rect(st, &px, &py, &pw, &ph);
  capy_gfx_draw_shadow(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                       px, py, pw, ph, 12, 0, 6, 18, 0x44000000u);
  capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                      px, py, pw, ph, 12, pal->pop_bg, 255u);
  capy_gfx_stroke_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                        px, py, pw, ph, 12, 1, pal->pop_border, 255u);
  row_y = py + 12;

  if (st->popover == CAPY_POP_TLS) {
    const char *hdr = st->is_https
                          ? (st->cert_verified ? "Connection is secure" : "Certificate unverified")
                          : "Not secure (HTTP)";
    uint32_t hc = st->is_https ? (st->cert_verified ? pal->ok_green : pal->warn_amber) : pal->text_muted;
    draw_text_clip(plat, buf, w, h, px + 14, row_y, px + pw - 14, hdr, strlen(hdr), 13u, 1, hc);
    row_y += 24;
    snprintf(line, sizeof(line), "Protocol: %s  ALPN: %s",
             st->tls_version && st->tls_version[0] ? st->tls_version : "plain",
             st->alpn_proto && st->alpn_proto[0] ? st->alpn_proto : "http/1.1");
    draw_text_clip(plat, buf, w, h, px + 14, row_y, px + pw - 14, line, strlen(line), 11u, 0, pal->text_main);
    row_y += 20;
    snprintf(line, sizeof(line), "Cipher: %s",
             st->tls_cipher && st->tls_cipher[0] ? st->tls_cipher : "none");
    draw_text_clip(plat, buf, w, h, px + 14, row_y, px + pw - 14, line, strlen(line), 11u, 0, pal->text_muted);
    row_y += 22;
    snprintf(line, sizeof(line), "Subject: %s",
             st->cert_subject && st->cert_subject[0] ? st->cert_subject : "-");
    draw_text_clip(plat, buf, w, h, px + 14, row_y, px + pw - 14, line, strlen(line), 11u, 0, pal->text_muted);
    row_y += 20;
    snprintf(line, sizeof(line), "Issuer: %s",
             st->cert_issuer && st->cert_issuer[0] ? st->cert_issuer : "-");
    draw_text_clip(plat, buf, w, h, px + 14, row_y, px + pw - 14, line, strlen(line), 11u, 0, pal->text_muted);
  } else if (st->popover == CAPY_POP_PRIVACY) {
    draw_text_clip(plat, buf, w, h, px + 14, row_y, px + pw - 14, "Privacy Shield", 14u, 13u, 1, pal->text_main);
    row_y += 28;
    snprintf(line, sizeof(line), "[%c] Ephemeral Session", st->is_private ? 'x' : ' ');
    if (in_rect(st->mouse_x, st->mouse_y, px + 8, row_y - 4, pw - 16, 28))
      capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h, px + 8, row_y - 4, pw - 16, 28, 6, pal->btn_hover, 255u);
    draw_text_clip(plat, buf, w, h, px + 14, row_y, px + pw - 14, line, strlen(line), 12u, 0, pal->text_main);
    row_y += 32;
    snprintf(line, sizeof(line), "[%c] Block 3rd-party requests", st->block_third_party ? 'x' : ' ');
    if (in_rect(st->mouse_x, st->mouse_y, px + 8, row_y - 4, pw - 16, 28))
      capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h, px + 8, row_y - 4, pw - 16, 28, 6, pal->btn_hover, 255u);
    draw_text_clip(plat, buf, w, h, px + 14, row_y, px + pw - 14, line, strlen(line), 12u, 0, pal->text_main);
    row_y += 32;
    snprintf(line, sizeof(line), "Blocked this tab: %u", (unsigned)st->blocked_count);
    draw_text_clip(plat, buf, w, h, px + 14, row_y, px + pw - 14, line, strlen(line), 11u, 0, pal->text_muted);
  } else if (st->popover == CAPY_POP_DOWNLOADS) {
    size_t i, show = st->dl_count > 5u ? 5u : st->dl_count;
    draw_text_clip(plat, buf, w, h, px + 14, row_y, px + pw - 14, "Downloads", 9u, 13u, 1, pal->text_main);
    row_y += 28;
    if (show == 0u) {
      draw_text_clip(plat, buf, w, h, px + 14, row_y, px + pw - 14, "No downloads yet", 16u, 12u, 0, pal->text_muted);
    } else {
      for (i = 0u; i < show; ++i) {
        snprintf(line, sizeof(line), "%s (%s)", st->dl_items[i].filename, st->dl_items[i].status);
        draw_text_clip(plat, buf, w, h, px + 14, row_y, px + pw - 14, line, strlen(line), 12u, 0, pal->text_main);
        row_y += 30;
      }
    }
  } else if (st->popover == CAPY_POP_MENU) {
    static const char *labels[8] = {
        "New Tab  Ctrl+T", "New Private Tab", "Find in Page  Ctrl+F",
        "Bookmarks", "History", "Zoom - / 100% / +",
        NULL, "Reload  Ctrl+R"};
    int i;
    for (i = 0; i < 8; ++i) {
      const char *lbl = labels[i];
      int32_t iy = py + 10 + i * 32;
      if (i == 6) lbl = (st->theme == CAPY_THEME_DARK) ? "Switch to Light Theme" : "Switch to Dark Theme";
      if (in_rect(st->mouse_x, st->mouse_y, px + 8, iy, pw - 16, 28))
        capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h, px + 8, iy, pw - 16, 28, 6, pal->btn_hover, 255u);
      draw_text_clip(plat, buf, w, h, px + 16, iy + 5, px + pw - 14, lbl, strlen(lbl), 12u, 0, pal->text_main);
    }
  }
}

void capy_chrome_paint(struct capy_platform *plat, uint32_t *buf,
                       uint32_t w, uint32_t h,
                       const struct capy_chrome_state *st) {
  struct theme_pal pal;
  int32_t tw, ux, uy, uw, uh, y, i;
  if (!buf || !st || w == 0u || h == 0u) return;
  pal = get_pal(st->theme, st->is_private);

  /* Tab strip background */
  capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                      0, 0, (int32_t)w, CAPY_CHROME_TABBAR_H, 0, pal.tabbar_bg, 255u);
  tw = calc_tab_w(st);
  /* Continuous tabstrip-to-toolbar hairline, broken cleanly beneath active tab. */
  {
    int32_t act_x0 = 8 + (int32_t)st->active_tab * tw + 1;
    int32_t act_x1 = act_x0 + tw - 6;
    if (act_x0 > 0)
      capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                          0, CAPY_CHROME_TABBAR_H - 1, act_x0, 1, 0, pal.hairline, 255u);
    if (act_x1 < (int32_t)w)
      capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                          act_x1, CAPY_CHROME_TABBAR_H - 1, (int32_t)w - act_x1, 1, 0, pal.hairline, 255u);
  }
  for (i = 0; i < (int32_t)st->tab_count; ++i) {
    int32_t tx = 8 + i * tw;
    int active = ((size_t)i == st->active_tab);
    int hover = in_rect(st->mouse_x, st->mouse_y, tx, 6, tw - 4, CAPY_CHROME_TABBAR_H - 6);
    int next_hover = (i + 1 < (int32_t)st->tab_count) &&
                     in_rect(st->mouse_x, st->mouse_y, tx + tw, 6, tw - 4, CAPY_CHROME_TABBAR_H - 6);
    int32_t cx_btn = tx + tw - 26;
    int32_t tab_lh = plat ? (int32_t)capy_plat_font_line_height_px(plat, 12u) : 16;
    int32_t tab_ty = 6 + (CAPY_CHROME_TABBAR_H - 6 - tab_lh) / 2;
    if (active) {
      capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                          tx, 6, tw - 4, CAPY_CHROME_TABBAR_H, 9, pal.toolbar_bg, 255u);
      /* Subtle top/side edge stroke framing the merged active tab. */
      capy_gfx_stroke_rrect(buf, w, h, 0, 0, (int32_t)w, CAPY_CHROME_TABBAR_H,
                            tx, 6, tw - 4, CAPY_CHROME_TABBAR_H + 6, 9, 1, pal.hairline, 255u);
    } else if (hover) {
      capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                          tx, 8, tw - 4, CAPY_CHROME_TABBAR_H - 10, 8, pal.tab_inactive_hover, 255u);
    } else if (!next_hover && i + 1 < (int32_t)st->tab_count && (size_t)(i + 1) != st->active_tab) {
      capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                          tx + tw - 3, 14, 1, 16, 0, pal.hairline, 255u);
    }
    /* Favicon dot (vertically aligned with tab title center). */
    capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                        tx + 12, 18, 12, 12, 6,
                        st->tabs[i].is_private ? 0xFFA855F7u : origin_dot_color(st->tabs[i].url),
                        255u);
    draw_truncated_title(plat, buf, w, h, tx + 30, tab_ty, tw - 62,
                         st->tabs[i].title, 12u, active ? pal.text_main : pal.text_muted);
    if (active || hover) {
      if (in_rect(st->mouse_x, st->mouse_y, cx_btn - 2, 15, 18, 18))
        capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                            cx_btn - 2, 15, 18, 18, 9, pal.btn_hover, 255u);
      icon_close(buf, w, h, (float)cx_btn + 7.0f, 24.0f, 3.5f, pal.text_muted);
    }
  }
  /* New tab '+' button */
  if (st->tab_count < CAPY_CHROME_MAX_TABS) {
    int32_t nx = 10 + (int32_t)st->tab_count * tw;
    if (in_rect(st->mouse_x, st->mouse_y, nx, 8, 28, 28))
      capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                          nx, 8, 28, 28, 14, pal.btn_hover, 255u);
    icon_plus(buf, w, h, (float)nx + 14.0f, 22.0f, pal.text_main);
  }

  /* Toolbar */
  y = CAPY_CHROME_TABBAR_H;
  capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                      0, y, (int32_t)w, CAPY_CHROME_TOOLBAR_H, 0, pal.toolbar_bg, 255u);
  capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                      0, y + CAPY_CHROME_TOOLBAR_H - 1, (int32_t)w, 1, 0, pal.hairline, 255u);

  /* Circular nav buttons */
  {
    int32_t bx[3] = {10, 44, 78};
    int k;
    for (k = 0; k < 3; ++k) {
      int enabled = (k == 0) ? st->can_back : ((k == 1) ? st->can_forward : 1);
      uint32_t ic = enabled ? pal.text_main : pal.hairline;
      if (enabled && in_rect(st->mouse_x, st->mouse_y, bx[k], y + 8, 30, 30))
        capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                            bx[k], y + 8, 30, 30, 15, pal.btn_hover, 255u);
      if (k == 0) icon_back(buf, w, h, (float)bx[k] + 15.0f, (float)y + 23.0f, ic);
      else if (k == 1) icon_fwd(buf, w, h, (float)bx[k] + 15.0f, (float)y + 23.0f, ic);
      else icon_reload(buf, w, h, (float)bx[k] + 15.0f, (float)y + 23.0f, ic, st->loading);
    }
  }

  /* Pill URL bar (1px hairline border, 2px focus ring + soft halo) */
  url_bar_rect(st, &ux, &uy, &uw, &uh);
  if (st->url_focused)
    capy_gfx_stroke_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                          ux - 1, uy - 1, uw + 2, uh + 2, 17, 1,
                          (pal.url_focus & 0x00FFFFFFu) | 0x48000000u, 255u);
  capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                      ux, uy, uw, uh, 16, pal.url_bg, 255u);
  capy_gfx_stroke_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                        ux, uy, uw, uh, 16, st->url_focused ? 2 : 1,
                        st->url_focused ? pal.url_focus : pal.url_border, 255u);
  if (st->popover == CAPY_POP_TLS || in_rect(st->mouse_x, st->mouse_y, ux + 4, uy + 3, 26, 26))
    capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                        ux + 4, uy + 3, 26, 26, 13, pal.btn_hover, 255u);
  icon_lock(buf, w, h, ux + 17, uy + 16, st->is_https,
            st->is_https ? (st->cert_verified ? pal.ok_green : pal.warn_amber) : pal.text_muted);
  {
    int32_t tx = ux + 34, max_tx = ux + uw - 38;
    int32_t url_lh = plat ? (int32_t)capy_plat_font_line_height_px(plat, 13u) : 18;
    int32_t url_ty = uy + (uh - url_lh) / 2;
    if (st->zoom_pct && st->zoom_pct != 100u) {
      char zb[16];
      size_t zlen;
      int32_t zw = 46, ztw, ztx;
      int32_t zlh = plat ? (int32_t)capy_plat_font_line_height_px(plat, 11u) : 14;
      snprintf(zb, sizeof(zb), "%u%%", (unsigned)st->zoom_pct);
      zlen = strlen(zb);
      ztw = plat ? (int32_t)capy_plat_font_measure_px(plat, zb, zlen, 11u, 1, 0) : 28;
      if (ztw + 14 > zw) zw = ztw + 14;
      ztx = max_tx - zw + (zw - ztw) / 2;
      capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                          max_tx - zw, uy + 6, zw, 20, 10, pal.btn_hover, 255u);
      capy_gfx_stroke_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                            max_tx - zw, uy + 6, zw, 20, 10, 1, pal.hairline, 255u);
      draw_text_clip(plat, buf, w, h, ztx, uy + (uh - zlh) / 2, max_tx - 3,
                     zb, zlen, 11u, 1, pal.text_main);
      max_tx -= (zw + 6);
    }
    if (st->url_text && st->url_len > 0u) {
      draw_text_clip(plat, buf, w, h, tx, url_ty, max_tx,
                     st->url_text, st->url_len, 13u, 0, pal.text_main);
    } else {
      draw_text_clip(plat, buf, w, h, tx, url_ty, max_tx,
                     "Enter URL or search...", 22u, 13u, 0, pal.text_muted);
    }
    if (st->url_focused && st->url_text) {
      size_t cur = st->url_cursor <= st->url_len ? st->url_cursor : st->url_len;
      int32_t cx = tx + (int32_t)capy_plat_font_measure_px(plat, st->url_text, cur, 13u, 0, 0);
      if (cx < max_tx)
        capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                            cx, uy + 7, 2, 18, 0, pal.url_focus, 255u);
    }
  }
  if (in_rect(st->mouse_x, st->mouse_y, ux + uw - 31, uy + 3, 26, 26))
    capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                        ux + uw - 31, uy + 3, 26, 26, 13, pal.btn_hover, 255u);
  icon_star(buf, w, h, (float)(ux + uw - 18), (float)(uy + 16),
            st->is_bookmarked, st->is_bookmarked ? 0xFFF59E0Bu : pal.text_muted);

  /* Right circular utility buttons (highlight active popover too) */
  {
    int32_t rx[3] = {st->win_w - 108, st->win_w - 74, st->win_w - 40};
    enum capy_popover_kind pk[3] = {CAPY_POP_PRIVACY, CAPY_POP_DOWNLOADS, CAPY_POP_MENU};
    int k;
    for (k = 0; k < 3; ++k) {
      if (st->popover == pk[k] || in_rect(st->mouse_x, st->mouse_y, rx[k], y + 8, 30, 30))
        capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                            rx[k], y + 8, 30, 30, 15, pal.btn_hover, 255u);
    }
    icon_shield(buf, w, h, (float)rx[0] + 15.0f, (float)y + 23.0f,
                st->block_third_party ? pal.accent : pal.text_main);
    icon_download(buf, w, h, (float)rx[1] + 15.0f, (float)y + 23.0f, pal.text_main);
    icon_menu(buf, w, h, rx[2] + 15, y + 23, pal.text_main);
  }

  y += CAPY_CHROME_TOOLBAR_H;

  /* Smart collapsible status banner */
  if (st->show_banner) {
    uint32_t bg = st->banner_is_error ? pal.banner_err_bg : pal.banner_bg;
    uint32_t fg = st->banner_is_error ? pal.err_red : pal.text_muted;
    capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                        0, y, (int32_t)w, CAPY_CHROME_BANNER_H, 0, bg, 255u);
    capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                        0, y + CAPY_CHROME_BANNER_H - 1, (int32_t)w, 1, 0, pal.hairline, 255u);
    if (st->banner_text)
      draw_text_clip(plat, buf, w, h, 14, y + 6, st->win_w - 36,
                     st->banner_text, strlen(st->banner_text), 12u, 0, fg);
    icon_close(buf, w, h, (float)(st->win_w - 20), (float)(y + 14), 3.5f, fg);
    y += CAPY_CHROME_BANNER_H;
  }

  /* Find-in-page bar */
  if (st->show_find) {
    char cnt[32];
    int32_t flh = plat ? (int32_t)capy_plat_font_line_height_px(plat, 12u) : 16;
    int32_t fty = y + 5 + (26 - flh) / 2;
    int32_t glh = plat ? (int32_t)capy_plat_font_line_height_px(plat, 13u) : 18;
    int32_t gty = y + 6 + (24 - glh) / 2;
    int32_t gw_u = plat ? (int32_t)capy_plat_font_measure_px(plat, "^", 1u, 13u, 1, 0) : 8;
    int32_t gw_d = plat ? (int32_t)capy_plat_font_measure_px(plat, "v", 1u, 13u, 1, 0) : 8;
    capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                        0, y, (int32_t)w, CAPY_CHROME_FINDBAR_H, 0, pal.toolbar_bg, 255u);
    capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                        0, y + CAPY_CHROME_FINDBAR_H - 1, (int32_t)w, 1, 0, pal.hairline, 255u);
    capy_gfx_stroke_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                          13, y + 4, 262, 28, 9, 1,
                          (pal.url_focus & 0x00FFFFFFu) | 0x40000000u, 255u);
    capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                        14, y + 5, 260, 26, 8, pal.url_bg, 255u);
    capy_gfx_stroke_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                          14, y + 5, 260, 26, 8, 1, pal.url_focus, 255u);
    if (st->find_text && st->find_len > 0u)
      draw_text_clip(plat, buf, w, h, 24, fty, 264, st->find_text, st->find_len, 12u, 0, pal.text_main);
    else
      draw_text_clip(plat, buf, w, h, 24, fty, 264, "Find in page...", 15u, 12u, 0, pal.text_muted);
    snprintf(cnt, sizeof(cnt), "%d/%d", st->find_total > 0 ? st->find_active + 1 : 0, st->find_total);
    draw_text_clip(plat, buf, w, h, 286, fty, 350, cnt, strlen(cnt), 12u, 0, pal.text_muted);
    if (in_rect(st->mouse_x, st->mouse_y, 352, y + 6, 24, 24))
      capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h, 352, y + 6, 24, 24, 12, pal.btn_hover, 255u);
    if (in_rect(st->mouse_x, st->mouse_y, 380, y + 6, 24, 24))
      capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h, 380, y + 6, 24, 24, 12, pal.btn_hover, 255u);
    if (in_rect(st->mouse_x, st->mouse_y, 410, y + 6, 24, 24))
      capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h, 410, y + 6, 24, 24, 12, pal.btn_hover, 255u);
    draw_text_clip(plat, buf, w, h, 352 + (24 - gw_u) / 2, gty, 376, "^", 1u, 13u, 1, pal.text_main);
    draw_text_clip(plat, buf, w, h, 380 + (24 - gw_d) / 2, gty, 404, "v", 1u, 13u, 1, pal.text_main);
    icon_close(buf, w, h, 422.0f, (float)(y + 18), 4.0f, pal.text_muted);
  }

  /* Thin rounded scrollbar */
  {
    int32_t track_y, track_h, thumb_y, thumb_h;
    if (capy_chrome_scrollbar_rect(st, &track_y, &track_h, &thumb_y, &thumb_h)) {
      int hover = (st->mouse_x >= st->win_w - 14 && st->mouse_y >= track_y);
      int32_t sw = hover ? 8 : 5;
      capy_gfx_fill_rrect(buf, w, h, 0, 0, (int32_t)w, (int32_t)h,
                          st->win_w - sw - 3, thumb_y, sw, thumb_h,
                          sw / 2, hover ? pal.scroll_hover : pal.scroll_thumb, 255u);
    }
  }

  paint_popover(plat, buf, w, h, st, &pal);
}

struct capy_chrome_action capy_chrome_hit_test(
    const struct capy_chrome_state *st, int32_t x, int32_t y) {
  struct capy_chrome_action act = {CAPY_ACT_NONE, 0};
  int32_t tw, ux, uy, uw, uh, cy;
  size_t i;
  if (!st) return act;

  /* Check open popover first */
  if (st->popover != CAPY_POP_NONE) {
    int32_t px, py, pw, ph;
    popover_rect(st, &px, &py, &pw, &ph);
    if (in_rect(x, y, px, py, pw, ph)) {
      if (st->popover == CAPY_POP_PRIVACY) {
        if (in_rect(x, y, px + 8, py + 36, pw - 16, 28)) {
          act.kind = CAPY_ACT_TOGGLE_PRIVATE; return act;
        }
        if (in_rect(x, y, px + 8, py + 68, pw - 16, 28)) {
          act.kind = CAPY_ACT_TOGGLE_BLOCK_3P; return act;
        }
      } else if (st->popover == CAPY_POP_MENU) {
        int idx = (y - (py + 10)) / 32;
        switch (idx) {
        case 0: act.kind = CAPY_ACT_TAB_NEW; return act;
        case 1: act.kind = CAPY_ACT_NEW_PRIVATE_TAB; return act;
        case 2: act.kind = CAPY_ACT_OPEN_FIND; return act;
        case 3: act.kind = CAPY_ACT_OPEN_BOOKMARKS; return act;
        case 4: act.kind = CAPY_ACT_OPEN_HISTORY; return act;
        case 5:
          if (x < px + pw / 2) act.kind = CAPY_ACT_ZOOM_OUT;
          else act.kind = CAPY_ACT_ZOOM_IN;
          return act;
        case 6: act.kind = CAPY_ACT_TOGGLE_THEME; return act;
        case 7: act.kind = CAPY_ACT_RELOAD; return act;
        default: break;
        }
      }
      return act;
    }
  }

  /* Tab strip */
  if (y < CAPY_CHROME_TABBAR_H) {
    tw = calc_tab_w(st);
    for (i = 0u; i < st->tab_count; ++i) {
      int32_t tx = 8 + (int32_t)i * tw;
      if (in_rect(x, y, tx, 4, tw - 4, CAPY_CHROME_TABBAR_H - 4)) {
        if (in_rect(x, y, tx + tw - 28, 12, 20, 20)) {
          act.kind = CAPY_ACT_TAB_CLOSE; act.index = (int)i; return act;
        }
        act.kind = CAPY_ACT_TAB_SELECT; act.index = (int)i; return act;
      }
    }
    if (st->tab_count < CAPY_CHROME_MAX_TABS) {
      int32_t nx = 10 + (int32_t)st->tab_count * tw;
      if (in_rect(x, y, nx, 6, 30, 30)) {
        act.kind = CAPY_ACT_TAB_NEW; return act;
      }
    }
    return act;
  }

  /* Toolbar */
  cy = CAPY_CHROME_TABBAR_H;
  if (y < cy + CAPY_CHROME_TOOLBAR_H) {
    if (in_rect(x, y, 10, cy + 8, 30, 30)) { act.kind = CAPY_ACT_BACK; return act; }
    if (in_rect(x, y, 44, cy + 8, 30, 30)) { act.kind = CAPY_ACT_FORWARD; return act; }
    if (in_rect(x, y, 78, cy + 8, 30, 30)) { act.kind = CAPY_ACT_RELOAD; return act; }
    url_bar_rect(st, &ux, &uy, &uw, &uh);
    if (in_rect(x, y, ux, uy, uw, uh)) {
      if (x < ux + 30) { act.kind = CAPY_ACT_TLS_POPOVER; return act; }
      if (x >= ux + uw - 30) { act.kind = CAPY_ACT_BOOKMARK_TOGGLE; return act; }
      act.kind = CAPY_ACT_URL_BAR; return act;
    }
    if (in_rect(x, y, st->win_w - 108, cy + 8, 30, 30)) { act.kind = CAPY_ACT_PRIVACY_POPOVER; return act; }
    if (in_rect(x, y, st->win_w - 74, cy + 8, 30, 30)) { act.kind = CAPY_ACT_DOWNLOADS_POPOVER; return act; }
    if (in_rect(x, y, st->win_w - 40, cy + 8, 30, 30)) { act.kind = CAPY_ACT_MENU_POPOVER; return act; }
    return act;
  }
  cy += CAPY_CHROME_TOOLBAR_H;

  if (st->show_banner) {
    if (y < cy + CAPY_CHROME_BANNER_H) {
      if (x >= st->win_w - 34) { act.kind = CAPY_ACT_BANNER_CLOSE; return act; }
      return act;
    }
    cy += CAPY_CHROME_BANNER_H;
  }

  if (st->show_find) {
    if (y < cy + CAPY_CHROME_FINDBAR_H) {
      if (in_rect(x, y, 14, cy + 5, 260, 26)) { act.kind = CAPY_ACT_FIND_INPUT; return act; }
      if (in_rect(x, y, 352, cy + 6, 26, 24)) { act.kind = CAPY_ACT_FIND_PREV; return act; }
      if (in_rect(x, y, 380, cy + 6, 26, 24)) { act.kind = CAPY_ACT_FIND_NEXT; return act; }
      if (in_rect(x, y, 410, cy + 6, 26, 24)) { act.kind = CAPY_ACT_FIND_CLOSE; return act; }
      return act;
    }
    cy += CAPY_CHROME_FINDBAR_H;
  }

  /* Scrollbar */
  {
    int32_t track_y, track_h, thumb_y, thumb_h;
    if (capy_chrome_scrollbar_rect(st, &track_y, &track_h, &thumb_y, &thumb_h) &&
        x >= st->win_w - 14 && y >= track_y) {
      if (y >= thumb_y && y < thumb_y + thumb_h) act.kind = CAPY_ACT_SCROLLBAR_THUMB;
      else act.kind = CAPY_ACT_SCROLLBAR_TRACK;
      return act;
    }
  }

  act.kind = CAPY_ACT_CONTENT_AREA;
  return act;
}
