/*
 * Windows PAL window/framebuffer/events/clipboard backend (Win32 GDI).
 * Build-tested on Windows hosts with MSVC or MinGW-w64; guarded by _WIN32.
 */
#include "plat_win32_internal.h"

#ifdef _WIN32
#include <windowsx.h>
#include <stdlib.h>
#include <string.h>

static void w_push(struct capy_platform *p, const struct capy_plat_event *ev) {
  size_t next = (p->q_tail + 1u) % WIN_Q_CAP;
  if (next == p->q_head) return;
  p->q[p->q_tail] = *ev;
  p->q_tail = next;
}

static int w_pop(struct capy_platform *p, struct capy_plat_event *out) {
  if (p->q_head == p->q_tail) return 0;
  *out = p->q[p->q_head];
  p->q_head = (p->q_head + 1u) % WIN_Q_CAP;
  return 1;
}

static uint32_t w_mods(void) {
  uint32_t m = 0u;
  if (GetKeyState(VK_SHIFT) & 0x8000) m |= CAPY_MOD_SHIFT;
  if (GetKeyState(VK_CONTROL) & 0x8000) m |= CAPY_MOD_CTRL;
  if (GetKeyState(VK_MENU) & 0x8000) m |= CAPY_MOD_ALT;
  return m;
}

static uint32_t w_vkey(WPARAM vk) {
  switch (vk) {
  case VK_BACK: return CAPY_KEY_BACKSPACE;
  case VK_TAB: return CAPY_KEY_TAB;
  case VK_RETURN: return CAPY_KEY_ENTER;
  case VK_ESCAPE: return CAPY_KEY_ESCAPE;
  case VK_DELETE: return CAPY_KEY_DELETE;
  case VK_LEFT: return CAPY_KEY_LEFT;
  case VK_RIGHT: return CAPY_KEY_RIGHT;
  case VK_UP: return CAPY_KEY_UP;
  case VK_DOWN: return CAPY_KEY_DOWN;
  case VK_HOME: return CAPY_KEY_HOME;
  case VK_END: return CAPY_KEY_END;
  case VK_PRIOR: return CAPY_KEY_PAGE_UP;
  case VK_NEXT: return CAPY_KEY_PAGE_DOWN;
  case VK_F5: return CAPY_KEY_F5;
  case VK_F12: return CAPY_KEY_F12;
  case VK_OEM_PLUS: return '=';
  case VK_OEM_MINUS: return '-';
  default: break;
  }
  if (vk >= 'A' && vk <= 'Z') return (uint32_t)(vk + 32);
  if (vk >= '0' && vk <= '9') return (uint32_t)vk;
  return CAPY_KEY_UNKNOWN;
}

static LRESULT CALLBACK capy_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  struct capy_platform *p = (struct capy_platform *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  struct capy_plat_event ev;
  if (!p) return DefWindowProcW(hwnd, msg, wp, lp);
  memset(&ev, 0, sizeof(ev));
  switch (msg) {
  case WM_CLOSE:
    ev.kind = CAPY_EV_QUIT;
    w_push(p, &ev);
    return 0;
  case WM_SIZE:
    p->width = LOWORD(lp);
    p->height = HIWORD(lp);
    ev.kind = CAPY_EV_RESIZE;
    ev.width = p->width;
    ev.height = p->height;
    w_push(p, &ev);
    return 0;
  case WM_MOUSEMOVE:
    ev.kind = CAPY_EV_MOUSE_MOVE;
    ev.x = GET_X_LPARAM(lp);
    ev.y = GET_Y_LPARAM(lp);
    ev.mods = w_mods();
    w_push(p, &ev);
    return 0;
  case WM_LBUTTONDOWN:
  case WM_LBUTTONUP:
    ev.kind = (msg == WM_LBUTTONDOWN) ? CAPY_EV_MOUSE_DOWN : CAPY_EV_MOUSE_UP;
    ev.x = GET_X_LPARAM(lp);
    ev.y = GET_Y_LPARAM(lp);
    ev.button = CAPY_BTN_LEFT;
    ev.mods = w_mods();
    w_push(p, &ev);
    return 0;
  case WM_MOUSEWHEEL:
    ev.kind = CAPY_EV_WHEEL;
    ev.wheel_dy = -(GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA) * 48;
    ev.mods = w_mods();
    w_push(p, &ev);
    return 0;
  case WM_KEYDOWN:
    ev.kind = CAPY_EV_KEY_DOWN;
    ev.key = w_vkey(wp);
    ev.mods = w_mods();
    w_push(p, &ev);
    return 0;
  case WM_CHAR:
    if (wp >= 0x20 && wp != 0x7F && !(w_mods() & (CAPY_MOD_CTRL | CAPY_MOD_ALT))) {
      WCHAR wc = (WCHAR)wp;
      int n = WideCharToMultiByte(CP_UTF8, 0, &wc, 1, ev.text, (int)sizeof(ev.text) - 1, NULL, NULL);
      if (n > 0) {
        ev.kind = CAPY_EV_TEXT;
        ev.text_len = (size_t)n;
        w_push(p, &ev);
      }
    }
    return 0;
  case WM_PAINT: {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    if (p->backbuf && p->bb_w > 0 && p->bb_h > 0) {
      BITMAPINFO bi;
      memset(&bi, 0, sizeof(bi));
      bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
      bi.bmiHeader.biWidth = p->bb_w;
      bi.bmiHeader.biHeight = -p->bb_h; /* top-down */
      bi.bmiHeader.biPlanes = 1;
      bi.bmiHeader.biBitCount = 32;
      bi.bmiHeader.biCompression = BI_RGB;
      StretchDIBits(hdc, 0, 0, p->bb_w, p->bb_h, 0, 0, p->bb_w, p->bb_h,
                    p->backbuf, &bi, DIB_RGB_COLORS, SRCCOPY);
    }
    EndPaint(hwnd, &ps);
    return 0;
  }
  default:
    return DefWindowProcW(hwnd, msg, wp, lp);
  }
}

struct capy_platform *capy_plat_create(void) {
  struct capy_platform *p = (struct capy_platform *)calloc(1u, sizeof(*p));
  const char *lad;
  if (!p) return NULL;
  lad = getenv("LOCALAPPDATA");
  if (lad && lad[0]) {
    snprintf(p->data_dir, sizeof(p->data_dir), "%s\\CapyBrowser\\storage", lad);
  } else {
    strcpy(p->data_dir, ".\\capybrowser_storage");
  }
  return p;
}

void capy_plat_destroy(struct capy_platform *p) {
  if (!p) return;
  capy_plat_window_close(p);
  plat_win32_sys_destroy(p);
  if (p->font_reg) DeleteObject(p->font_reg);
  if (p->font_bold) DeleteObject(p->font_bold);
  if (p->font_italic) DeleteObject(p->font_italic);
  if (p->font_mono) DeleteObject(p->font_mono);
  free(p->backbuf);
  free(p);
}

int capy_plat_window_open(struct capy_platform *p, const char *title,
                          int32_t width, int32_t height) {
  WNDCLASSEXW wc;
  HINSTANCE hi = GetModuleHandleW(NULL);
  RECT rc = {0, 0, width, height};
  WCHAR wtitle[256];
  if (!p) return -1;
  memset(&wc, 0, sizeof(wc));
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = capy_wnd_proc;
  wc.hInstance = hi;
  wc.hCursor = LoadCursor(NULL, IDC_ARROW);
  wc.lpszClassName = L"CapyBrowserWindowClass";
  RegisterClassExW(&wc);
  AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
  MultiByteToWideChar(CP_UTF8, 0, title ? title : "CapyBrowser", -1, wtitle, 256);
  p->hwnd = CreateWindowExW(0, wc.lpszClassName, wtitle, WS_OVERLAPPEDWINDOW,
                            CW_USEDEFAULT, CW_USEDEFAULT,
                            rc.right - rc.left, rc.bottom - rc.top,
                            NULL, NULL, hi, NULL);
  if (!p->hwnd) return -1;
  SetWindowLongPtrW(p->hwnd, GWLP_USERDATA, (LONG_PTR)p);
  p->width = width;
  p->height = height;
  ShowWindow(p->hwnd, SW_SHOW);
  return 0;
}

void capy_plat_window_close(struct capy_platform *p) {
  if (p && p->hwnd) {
    DestroyWindow(p->hwnd);
    p->hwnd = NULL;
  }
}

int capy_plat_window_get_size(const struct capy_platform *p,
                              int32_t *out_w, int32_t *out_h) {
  if (!p) return -1;
  if (out_w) *out_w = p->width;
  if (out_h) *out_h = p->height;
  return 0;
}

void capy_plat_window_set_title(struct capy_platform *p, const char *title) {
  WCHAR wtitle[256];
  if (!p || !p->hwnd || !title) return;
  MultiByteToWideChar(CP_UTF8, 0, title, -1, wtitle, 256);
  SetWindowTextW(p->hwnd, wtitle);
}

void capy_plat_window_set_cursor(struct capy_platform *p,
                                 enum capy_plat_cursor cursor) {
  LPCTSTR id = IDC_ARROW;
  (void)p;
  if (cursor == CAPY_CURSOR_HAND) id = IDC_HAND;
  else if (cursor == CAPY_CURSOR_IBEAM) id = IDC_IBEAM;
  else if (cursor == CAPY_CURSOR_WAIT) id = IDC_WAIT;
  SetCursor(LoadCursor(NULL, id));
}

int capy_plat_window_present(struct capy_platform *p, const uint32_t *argb,
                             int32_t w, int32_t h, int32_t stride_px) {
  size_t need = (size_t)w * (size_t)h;
  int32_t y;
  if (!p || !p->hwnd || !argb || w <= 0 || h <= 0) return -1;
  if (need > p->bb_cap) {
    uint32_t *nb = (uint32_t *)realloc(p->backbuf, need * sizeof(uint32_t));
    if (!nb) return -1;
    p->backbuf = nb;
    p->bb_cap = need;
  }
  for (y = 0; y < h; ++y)
    memcpy(p->backbuf + (size_t)y * w, argb + (size_t)y * stride_px,
           (size_t)w * sizeof(uint32_t));
  p->bb_w = w;
  p->bb_h = h;
  InvalidateRect(p->hwnd, NULL, FALSE);
  return 0;
}

int capy_plat_poll_event(struct capy_platform *p, struct capy_plat_event *out) {
  MSG msg;
  if (!p || !out) return 0;
  while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return w_pop(p, out);
}

int capy_plat_wait_event(struct capy_platform *p, uint32_t timeout_ms,
                         struct capy_plat_event *out) {
  if (!p || !out) return 0;
  if (w_pop(p, out)) return 1;
  (void)MsgWaitForMultipleObjects(0, NULL, FALSE, timeout_ms, QS_ALLINPUT);
  return capy_plat_poll_event(p, out);
}

int capy_plat_clipboard_get(struct capy_platform *p, char *out, size_t cap) {
  HANDLE hd;
  (void)p;
  if (!out || cap == 0u || !OpenClipboard(NULL)) return -1;
  out[0] = '\0';
  hd = GetClipboardData(CF_UNICODETEXT);
  if (hd) {
    const WCHAR *ws = (const WCHAR *)GlobalLock(hd);
    if (ws) {
      WideCharToMultiByte(CP_UTF8, 0, ws, -1, out, (int)cap, NULL, NULL);
      GlobalUnlock(hd);
    }
  }
  CloseClipboard();
  return (int)strlen(out);
}

int capy_plat_clipboard_set(struct capy_platform *p, const char *text, size_t len) {
  int wlen;
  HGLOBAL hg;
  WCHAR *dst;
  (void)p;
  (void)len;
  if (!text || !OpenClipboard(NULL)) return -1;
  EmptyClipboard();
  wlen = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
  hg = GlobalAlloc(GMEM_MOVEABLE, (size_t)wlen * sizeof(WCHAR));
  if (hg) {
    dst = (WCHAR *)GlobalLock(hg);
    MultiByteToWideChar(CP_UTF8, 0, text, -1, dst, wlen);
    GlobalUnlock(hg);
    SetClipboardData(CF_UNICODETEXT, hg);
  }
  CloseClipboard();
  return 0;
}

uint64_t capy_plat_now_ms(void) {
  return (uint64_t)GetTickCount64();
}

int capy_plat_write_png(const char *path, const uint32_t *argb,
                        uint32_t width, uint32_t height) {
  /* BMP fallback writer is omitted here; Windows PNG export uses WIC/stb on host build. */
  (void)path; (void)argb; (void)width; (void)height;
  return -1;
}

#endif /* _WIN32 */
