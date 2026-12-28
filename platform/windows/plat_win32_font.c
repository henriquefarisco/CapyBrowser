/*
 * Windows PAL GDI font rasterizer (Segoe UI + Consolas fallback).
 * Guarded by _WIN32; compile-untested on Linux host.
 */
#include "capy_platform.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>

int capy_plat_font_init(struct capy_platform *plat) { (void)plat; return 0; }

uint32_t capy_plat_font_ascent_px(struct capy_platform *plat, uint32_t px) {
  (void)plat; return (px * 4u) / 5u;
}

uint32_t capy_plat_font_line_height_px(struct capy_platform *plat, uint32_t px) {
  (void)plat; return (px * 135u + 99u) / 100u;
}

uint32_t capy_plat_font_measure_px(struct capy_platform *plat,
                                   const char *utf8, size_t len,
                                   uint32_t px, int bold, int mono) {
  HDC hdc;
  HFONT hf, old;
  SIZE sz = {0, 0};
  WCHAR wbuf[512];
  int wn;
  (void)plat;
  if (!utf8 || len == 0u) return 0u;
  hdc = CreateCompatibleDC(NULL);
  hf = CreateFontW(-(int)px, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE,
                   FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                   CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                   mono ? L"Consolas" : L"Segoe UI");
  old = (HFONT)SelectObject(hdc, hf);
  wn = MultiByteToWideChar(CP_UTF8, 0, utf8, (int)len, wbuf, 512);
  if (wn > 0) GetTextExtentPoint32W(hdc, wbuf, wn, &sz);
  SelectObject(hdc, old);
  DeleteObject(hf);
  DeleteDC(hdc);
  return (uint32_t)(sz.cx > 0 ? sz.cx : 0);
}

int32_t capy_plat_font_draw_utf8(struct capy_platform *plat,
                                 uint32_t *dst, uint32_t dst_w, uint32_t dst_h,
                                 int32_t x, int32_t y_top,
                                 const char *utf8, size_t len,
                                 const struct capy_font_draw_opts *opts) {
  uint32_t tw, th;
  BITMAPINFO bi;
  HDC hdc;
  HBITMAP bmp, oldb;
  HFONT hf, oldf;
  void *bits = NULL;
  WCHAR wbuf[512];
  int wn;
  (void)plat;
  if (!dst || !utf8 || len == 0u || !opts) return 0;
  tw = capy_plat_font_measure_px(plat, utf8, len, opts->size_px, opts->bold, opts->mono) + 4u;
  th = capy_plat_font_line_height_px(plat, opts->size_px) + 4u;
  memset(&bi, 0, sizeof(bi));
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = (LONG)tw;
  bi.bmiHeader.biHeight = -(LONG)th;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  hdc = CreateCompatibleDC(NULL);
  bmp = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
  if (!bmp || !bits) { DeleteDC(hdc); return 0; }
  oldb = (HBITMAP)SelectObject(hdc, bmp);
  memset(bits, 0, (size_t)tw * th * 4u);
  hf = CreateFontW(-(int)opts->size_px, 0, 0, 0,
                   opts->bold ? FW_BOLD : FW_NORMAL, opts->italic ? TRUE : FALSE,
                   FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                   CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH,
                   opts->mono ? L"Consolas" : L"Segoe UI");
  oldf = (HFONT)SelectObject(hdc, hf);
  SetBkMode(hdc, TRANSPARENT);
  SetTextColor(hdc, RGB(255, 255, 255));
  wn = MultiByteToWideChar(CP_UTF8, 0, utf8, (int)len, wbuf, 512);
  if (wn > 0) TextOutW(hdc, 0, 0, wbuf, wn);
  GdiFlush();
  {
    const uint32_t *src = (const uint32_t *)bits;
    uint32_t r, c;
    for (r = 0u; r < th; ++r) {
      int32_t py = y_top + (int32_t)r;
      if (py < opts->clip_y0 || py >= opts->clip_y1 || py < 0 || py >= (int32_t)dst_h) continue;
      for (c = 0u; c < tw; ++c) {
        int32_t px = x + (int32_t)c;
        uint32_t a, d, inv, rr, gg, bb;
        if (px < opts->clip_x0 || px >= opts->clip_x1 || px < 0 || px >= (int32_t)dst_w) continue;
        a = (src[(size_t)r * tw + c] & 0xFFu) * opts->opacity / 255u;
        if (a == 0u) continue;
        d = dst[(size_t)py * dst_w + px];
        inv = 255u - a;
        rr = (((opts->argb >> 16) & 0xFFu) * a + ((d >> 16) & 0xFFu) * inv + 127u) / 255u;
        gg = (((opts->argb >> 8) & 0xFFu) * a + ((d >> 8) & 0xFFu) * inv + 127u) / 255u;
        bb = ((opts->argb & 0xFFu) * a + (d & 0xFFu) * inv + 127u) / 255u;
        dst[(size_t)py * dst_w + px] = 0xFF000000u | (rr << 16) | (gg << 8) | bb;
      }
    }
  }
  SelectObject(hdc, oldf);
  SelectObject(hdc, oldb);
  DeleteObject(hf);
  DeleteObject(bmp);
  DeleteDC(hdc);
  return (int32_t)tw - 4;
}

int capy_plat_font_shape_text(struct capy_platform *plat,
                              const char *utf8, size_t utf8_len,
                              const struct capy_font_style_desc *style,
                              struct capy_shaped_glyph *out_glyphs,
                              size_t out_cap,
                              struct capy_text_run_metrics *out_metrics) {
  (void)plat; (void)utf8; (void)utf8_len; (void)style;
  (void)out_glyphs; (void)out_cap; (void)out_metrics;
  return -1;
}

int capy_plat_font_metrics_q6(struct capy_platform *plat,
                              const struct capy_font_style_desc *style,
                              int32_t *asc, int32_t *desc, int32_t *lh) {
  uint32_t px = (style && style->size_q6 >= 64u) ? style->size_q6 / 64u : 14u;
  (void)plat;
  if (asc) *asc = (int32_t)(px * 52u);
  if (desc) *desc = (int32_t)(px * 12u);
  if (lh) *lh = (int32_t)(px * 86u);
  return 0;
}
#endif /* _WIN32 */
