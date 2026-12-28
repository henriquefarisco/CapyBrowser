/*
 * macOS PAL window/surface/events/clipboard backend (Cocoa + CoreGraphics).
 * Guarded by __APPLE__; compile-untested on Linux host.
 */
#include "plat_macos_internal.h"

#ifdef __APPLE__
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void m_push(struct capy_platform *p, const struct capy_plat_event *ev) {
  size_t next = (p->q_tail + 1u) % 256u;
  if (next == p->q_head) return;
  p->q[p->q_tail] = *ev;
  p->q_tail = next;
}

@implementation CapyView
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (void)drawRect:(NSRect)dirtyRect {
  (void)dirtyRect;
  if (!self.plat || !self.plat->backbuf) return;
  CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
  CGContextRef ctx = CGBitmapContextCreate(
      self.plat->backbuf, (size_t)self.plat->bb_w, (size_t)self.plat->bb_h,
      8u, (size_t)self.plat->bb_w * 4u, cs,
      kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Host);
  if (ctx) {
    CGImageRef img = CGBitmapContextCreateImage(ctx);
    CGContextRef cur = [[NSGraphicsContext currentContext] CGContext];
    if (img && cur) {
      CGContextDrawImage(cur, self.bounds, img);
      CGImageRelease(img);
    }
    CGContextRelease(ctx);
  }
  CGColorSpaceRelease(cs);
}
- (void)mouseDown:(NSEvent *)e {
  NSPoint pt = [self convertPoint:e.locationInWindow fromView:nil];
  struct capy_plat_event ev;
  memset(&ev, 0, sizeof(ev));
  ev.kind = CAPY_EV_MOUSE_DOWN;
  ev.x = (int32_t)pt.x; ev.y = (int32_t)pt.y; ev.button = CAPY_BTN_LEFT;
  m_push(self.plat, &ev);
}
- (void)mouseMoved:(NSEvent *)e {
  NSPoint pt = [self convertPoint:e.locationInWindow fromView:nil];
  struct capy_plat_event ev;
  memset(&ev, 0, sizeof(ev));
  ev.kind = CAPY_EV_MOUSE_MOVE;
  ev.x = (int32_t)pt.x; ev.y = (int32_t)pt.y;
  m_push(self.plat, &ev);
}
- (void)scrollWheel:(NSEvent *)e {
  struct capy_plat_event ev;
  memset(&ev, 0, sizeof(ev));
  ev.kind = CAPY_EV_WHEEL;
  ev.wheel_dy = -(int32_t)(e.scrollingDeltaY * 3.0);
  m_push(self.plat, &ev);
}
- (void)keyDown:(NSEvent *)e {
  struct capy_plat_event ev;
  NSEventModifierFlags fl = e.modifierFlags;
  memset(&ev, 0, sizeof(ev));
  ev.kind = CAPY_EV_KEY_DOWN;
  if (fl & (NSEventModifierFlagControl | NSEventModifierFlagCommand))
    ev.mods |= CAPY_MOD_CTRL;
  if (fl & NSEventModifierFlagOption) ev.mods |= CAPY_MOD_ALT;
  if (fl & NSEventModifierFlagShift) ev.mods |= CAPY_MOD_SHIFT;
  switch (e.keyCode) {
  case 0x60: ev.key = CAPY_KEY_F5; break;
  case 0x6F: ev.key = CAPY_KEY_F12; break;
  case 0x24: ev.key = CAPY_KEY_ENTER; break;
  case 0x33: ev.key = CAPY_KEY_BACKSPACE; break;
  case 0x35: ev.key = CAPY_KEY_ESCAPE; break;
  case 0x30: ev.key = CAPY_KEY_TAB; break;
  case 0x7B: ev.key = CAPY_KEY_LEFT; break;
  case 0x7C: ev.key = CAPY_KEY_RIGHT; break;
  case 0x7D: ev.key = CAPY_KEY_DOWN; break;
  case 0x7E: ev.key = CAPY_KEY_UP; break;
  default: {
    NSString *cs = e.charactersIgnoringModifiers;
    if (cs.length > 0u) ev.key = (uint32_t)[cs characterAtIndex:0u];
    break;
  }
  }
  m_push(self.plat, &ev);
}
@end

struct capy_platform *capy_plat_create(void) {
  return (struct capy_platform *)calloc(1u, sizeof(struct capy_platform));
}

void capy_plat_destroy(struct capy_platform *p) {
  if (!p) return;
  capy_plat_window_close(p);
  plat_macos_sys_destroy(p);
  free(p->backbuf);
  free(p);
}

int capy_plat_window_open(struct capy_platform *p, const char *title,
                          int32_t w, int32_t h) {
  @autoreleasepool {
    [NSApplication sharedApplication];
    NSRect frame = NSMakeRect(100, 100, w, h);
    p->window = [[NSWindow alloc]
        initWithContentRect:frame
                  styleMask:(NSWindowStyleMaskTitled |
                             NSWindowStyleMaskClosable |
                             NSWindowStyleMaskResizable)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    [p->window setTitle:[NSString stringWithUTF8String:title ? title : "CapyBrowser"]];
    p->view = [[CapyView alloc] initWithFrame:frame];
    p->view.plat = p;
    [p->window setContentView:p->view];
    [p->window makeKeyAndOrderFront:nil];
  }
  return 0;
}

void capy_plat_window_close(struct capy_platform *p) {
  if (p && p->window) { [p->window close]; p->window = nil; }
}

int capy_plat_window_get_size(const struct capy_platform *p, int32_t *w, int32_t *h) {
  if (!p) return -1;
  if (w) *w = p->bb_w;
  if (h) *h = p->bb_h;
  return 0;
}

void capy_plat_window_set_title(struct capy_platform *p, const char *title) {
  if (!p || !p->window || !title) return;
  [p->window setTitle:[NSString stringWithUTF8String:title]];
}

void capy_plat_window_set_cursor(struct capy_platform *p, enum capy_plat_cursor c) {
  (void)p;
  if (c == CAPY_CURSOR_HAND) [[NSCursor pointingHandCursor] set];
  else if (c == CAPY_CURSOR_IBEAM) [[NSCursor IBeamCursor] set];
  else [[NSCursor arrowCursor] set];
}

int capy_plat_window_present(struct capy_platform *p, const uint32_t *argb,
                             int32_t w, int32_t h, int32_t stride_px) {
  size_t need = (size_t)w * (size_t)h;
  int32_t y;
  if (!p || !argb || w <= 0 || h <= 0) return -1;
  if (need > p->bb_cap) {
    uint32_t *nb = (uint32_t *)realloc(p->backbuf, need * sizeof(uint32_t));
    if (!nb) return -1;
    p->backbuf = nb; p->bb_cap = need;
  }
  for (y = 0; y < h; ++y)
    memcpy(p->backbuf + (size_t)y * w, argb + (size_t)y * stride_px,
           (size_t)w * sizeof(uint32_t));
  p->bb_w = w; p->bb_h = h;
  [p->view setNeedsDisplay:YES];
  return 0;
}

int capy_plat_poll_event(struct capy_platform *p, struct capy_plat_event *out) {
  @autoreleasepool {
    NSEvent *e;
    while ((e = [NSApp nextEventMatchingMask:NSEventMaskAny
                                   untilDate:[NSDate distantPast]
                                      inMode:NSDefaultRunLoopMode
                                     dequeue:YES])) {
      [NSApp sendEvent:e];
    }
  }
  if (p->q_head == p->q_tail) return 0;
  *out = p->q[p->q_head];
  p->q_head = (p->q_head + 1u) % 256u;
  return 1;
}

int capy_plat_wait_event(struct capy_platform *p, uint32_t timeout_ms,
                         struct capy_plat_event *out) {
  (void)timeout_ms;
  return capy_plat_poll_event(p, out);
}

int capy_plat_clipboard_get(struct capy_platform *p, char *out, size_t cap) {
  (void)p;
  if (!out || cap == 0u) return -1;
  NSString *s = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
  if (!s) { out[0] = '\0'; return 0; }
  strncpy(out, [s UTF8String], cap - 1u);
  out[cap - 1u] = '\0';
  return (int)strlen(out);
}

int capy_plat_clipboard_set(struct capy_platform *p, const char *text, size_t len) {
  (void)p; (void)len;
  NSPasteboard *pb = [NSPasteboard generalPasteboard];
  [pb clearContents];
  [pb setString:[NSString stringWithUTF8String:text ? text : ""] forType:NSPasteboardTypeString];
  return 0;
}

uint64_t capy_plat_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

int capy_plat_write_png(const char *path, const uint32_t *argb, uint32_t w, uint32_t h) {
  @autoreleasepool {
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(
        (void *)(uintptr_t)argb, w, h, 8u, (size_t)w * 4u, cs,
        kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
    CGImageRef img = ctx ? CGBitmapContextCreateImage(ctx) : NULL;
    if (img) {
      NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithCGImage:img];
      NSData *png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
      [png writeToFile:[NSString stringWithUTF8String:path] atomically:YES];
      CGImageRelease(img);
    }
    if (ctx) CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
    return img ? 0 : -1;
  }
}

#endif /* __APPLE__ */
