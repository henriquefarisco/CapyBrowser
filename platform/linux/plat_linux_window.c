/*
 * Linux PAL window/surface/events/clipboard backend using GTK3 + Cairo,
 * plus headless PNG export via cairo_surface_write_to_png().
 */
#define _POSIX_C_SOURCE 200809L

#include "plat_linux_internal.h"

#include <cairo.h>
#include <gdk/gdk.h>
#include <gdk/gdkkeysyms.h>
#include <gtk/gtk.h>
#include <stdlib.h>
#include <string.h>

#define WIN_EV_QUEUE_CAP 256u

struct capy_linux_win_state {
  GtkWidget *window;
  GtkWidget *area;
  int gtk_ready;
  int closed;
  int32_t width;
  int32_t height;
  uint32_t *backbuf;
  size_t backbuf_cap;
  int32_t bb_w;
  int32_t bb_h;
  int32_t bb_stride_px;
  struct capy_plat_event q[WIN_EV_QUEUE_CAP];
  size_t q_head;
  size_t q_tail;
  enum capy_plat_cursor last_cursor;
};

static void ev_push(struct capy_linux_win_state *w,
                    const struct capy_plat_event *ev) {
  size_t next;
  if (!w || !ev) return;
  next = (w->q_tail + 1u) % WIN_EV_QUEUE_CAP;
  if (next == w->q_head) {
    /* Drop oldest non-quit event if flooded by mouse moves. */
    if (w->q[w->q_head].kind != CAPY_EV_QUIT) {
      w->q_head = (w->q_head + 1u) % WIN_EV_QUEUE_CAP;
    } else {
      return;
    }
  }
  w->q[w->q_tail] = *ev;
  w->q_tail = next;
}

static int ev_pop(struct capy_linux_win_state *w,
                  struct capy_plat_event *out) {
  if (!w || w->q_head == w->q_tail) return 0;
  *out = w->q[w->q_head];
  w->q_head = (w->q_head + 1u) % WIN_EV_QUEUE_CAP;
  return 1;
}

static uint32_t translate_mods(guint state) {
  uint32_t m = 0u;
  if (state & GDK_SHIFT_MASK) m |= CAPY_MOD_SHIFT;
  if (state & GDK_CONTROL_MASK) m |= CAPY_MOD_CTRL;
  if (state & GDK_MOD1_MASK) m |= CAPY_MOD_ALT;
  if (state & GDK_SUPER_MASK) m |= CAPY_MOD_SUPER;
  return m;
}

static uint32_t translate_keyval(guint kv) {
  switch (kv) {
  case GDK_KEY_BackSpace: return CAPY_KEY_BACKSPACE;
  case GDK_KEY_Tab:
  case GDK_KEY_ISO_Left_Tab: return CAPY_KEY_TAB;
  case GDK_KEY_Return:
  case GDK_KEY_KP_Enter: return CAPY_KEY_ENTER;
  case GDK_KEY_Escape: return CAPY_KEY_ESCAPE;
  case GDK_KEY_Delete:
  case GDK_KEY_KP_Delete: return CAPY_KEY_DELETE;
  case GDK_KEY_Left: return CAPY_KEY_LEFT;
  case GDK_KEY_Right: return CAPY_KEY_RIGHT;
  case GDK_KEY_Up: return CAPY_KEY_UP;
  case GDK_KEY_Down: return CAPY_KEY_DOWN;
  case GDK_KEY_Home: return CAPY_KEY_HOME;
  case GDK_KEY_End: return CAPY_KEY_END;
  case GDK_KEY_Page_Up: return CAPY_KEY_PAGE_UP;
  case GDK_KEY_Page_Down: return CAPY_KEY_PAGE_DOWN;
  case GDK_KEY_F5: return CAPY_KEY_F5;
  case GDK_KEY_F12: return CAPY_KEY_F12;
  case GDK_KEY_space: return CAPY_KEY_SPACE;
  case GDK_KEY_KP_Add:
  case GDK_KEY_plus: return '+';
  case GDK_KEY_KP_Subtract:
  case GDK_KEY_minus: return '-';
  case GDK_KEY_equal: return '=';
  default: break;
  }
  if (kv >= 32u && kv < 127u) {
    if (kv >= 'A' && kv <= 'Z') return kv + 32u;
    return kv;
  }
  return CAPY_KEY_UNKNOWN;
}

static size_t encode_utf8(uint32_t cp, char out[8]) {
  if (cp == 0u || cp > 0x10FFFFu) return 0u;
  if (cp < 0x80u) {
    out[0] = (char)cp;
    return 1u;
  }
  if (cp < 0x800u) {
    out[0] = (char)(0xC0u | (cp >> 6));
    out[1] = (char)(0x80u | (cp & 0x3Fu));
    return 2u;
  }
  if (cp < 0x10000u) {
    out[0] = (char)(0xE0u | (cp >> 12));
    out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
    out[2] = (char)(0x80u | (cp & 0x3Fu));
    return 3u;
  }
  out[0] = (char)(0xF0u | (cp >> 18));
  out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
  out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
  out[3] = (char)(0x80u | (cp & 0x3Fu));
  return 4u;
}

static gboolean on_draw(GtkWidget *widget, cairo_t *cr, gpointer user_data) {
  struct capy_linux_win_state *w = (struct capy_linux_win_state *)user_data;
  (void)widget;
  if (!w || !w->backbuf || w->bb_w <= 0 || w->bb_h <= 0) {
    cairo_set_source_rgb(cr, 0.96, 0.97, 0.98);
    cairo_paint(cr);
    return TRUE;
  }
  {
    cairo_surface_t *surf = cairo_image_surface_create_for_data(
        (unsigned char *)w->backbuf, CAIRO_FORMAT_ARGB32,
        w->bb_w, w->bb_h, w->bb_stride_px * 4);
    if (cairo_surface_status(surf) == CAIRO_STATUS_SUCCESS) {
      cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
      cairo_set_source_surface(cr, surf, 0.0, 0.0);
      cairo_paint(cr);
    }
    cairo_surface_destroy(surf);
  }
  return TRUE;
}

static gboolean on_delete(GtkWidget *widget, GdkEvent *event, gpointer data) {
  struct capy_linux_win_state *w = (struct capy_linux_win_state *)data;
  struct capy_plat_event ev;
  (void)widget;
  (void)event;
  memset(&ev, 0, sizeof(ev));
  ev.kind = CAPY_EV_QUIT;
  w->closed = 1;
  ev_push(w, &ev);
  return TRUE;
}

static gboolean on_configure(GtkWidget *widget, GdkEventConfigure *ce,
                             gpointer data) {
  struct capy_linux_win_state *w = (struct capy_linux_win_state *)data;
  (void)widget;
  if (!w || !ce) return FALSE;
  if (ce->width > 0 && ce->height > 0 &&
      (ce->width != w->width || ce->height != w->height)) {
    struct capy_plat_event ev;
    w->width = ce->width;
    w->height = ce->height;
    memset(&ev, 0, sizeof(ev));
    ev.kind = CAPY_EV_RESIZE;
    ev.width = ce->width;
    ev.height = ce->height;
    ev_push(w, &ev);
  }
  return FALSE;
}

static gboolean on_motion(GtkWidget *widget, GdkEventMotion *me, gpointer data) {
  struct capy_linux_win_state *w = (struct capy_linux_win_state *)data;
  struct capy_plat_event ev;
  (void)widget;
  memset(&ev, 0, sizeof(ev));
  ev.kind = CAPY_EV_MOUSE_MOVE;
  ev.x = (int32_t)me->x;
  ev.y = (int32_t)me->y;
  ev.mods = translate_mods(me->state);
  ev_push(w, &ev);
  return TRUE;
}

static gboolean on_button(GtkWidget *widget, GdkEventButton *be, gpointer data) {
  struct capy_linux_win_state *w = (struct capy_linux_win_state *)data;
  struct capy_plat_event ev;
  (void)widget;
  memset(&ev, 0, sizeof(ev));
  ev.kind = (be->type == GDK_BUTTON_RELEASE) ? CAPY_EV_MOUSE_UP
                                             : CAPY_EV_MOUSE_DOWN;
  ev.x = (int32_t)be->x;
  ev.y = (int32_t)be->y;
  ev.button = be->button;
  ev.mods = translate_mods(be->state);
  ev_push(w, &ev);
  return TRUE;
}

static gboolean on_scroll(GtkWidget *widget, GdkEventScroll *se, gpointer data) {
  struct capy_linux_win_state *w = (struct capy_linux_win_state *)data;
  struct capy_plat_event ev;
  (void)widget;
  memset(&ev, 0, sizeof(ev));
  ev.kind = CAPY_EV_WHEEL;
  ev.x = (int32_t)se->x;
  ev.y = (int32_t)se->y;
  ev.mods = translate_mods(se->state);
  if (se->direction == GDK_SCROLL_UP) ev.wheel_dy = -48;
  else if (se->direction == GDK_SCROLL_DOWN) ev.wheel_dy = 48;
  else if (se->direction == GDK_SCROLL_LEFT) ev.wheel_dx = -48;
  else if (se->direction == GDK_SCROLL_RIGHT) ev.wheel_dx = 48;
  else if (se->direction == GDK_SCROLL_SMOOTH) {
    ev.wheel_dx = (int32_t)(se->delta_x * 48.0);
    ev.wheel_dy = (int32_t)(se->delta_y * 48.0);
  }
  ev_push(w, &ev);
  return TRUE;
}

static gboolean on_key(GtkWidget *widget, GdkEventKey *ke, gpointer data) {
  struct capy_linux_win_state *w = (struct capy_linux_win_state *)data;
  struct capy_plat_event ev;
  uint32_t mods = translate_mods(ke->state);
  uint32_t key = translate_keyval(ke->keyval);
  (void)widget;
  memset(&ev, 0, sizeof(ev));
  ev.kind = (ke->type == GDK_KEY_RELEASE) ? CAPY_EV_KEY_UP : CAPY_EV_KEY_DOWN;
  ev.mods = mods;
  ev.key = key;
  ev_push(w, &ev);

  if (ke->type == GDK_KEY_PRESS &&
      (mods & (CAPY_MOD_CTRL | CAPY_MOD_ALT | CAPY_MOD_SUPER)) == 0u) {
    guint32 uni = gdk_keyval_to_unicode(ke->keyval);
    if (uni >= 0x20u && uni != 0x7Fu) {
      struct capy_plat_event tev;
      memset(&tev, 0, sizeof(tev));
      tev.kind = CAPY_EV_TEXT;
      tev.text_len = encode_utf8(uni, tev.text);
      if (tev.text_len > 0u) ev_push(w, &tev);
    }
  }
  return TRUE;
}

void plat_linux_win_destroy(struct capy_linux_win_state *w) {
  if (!w) return;
  if (w->window) {
    gtk_widget_destroy(w->window);
    w->window = NULL;
    w->area = NULL;
    while (gtk_events_pending()) gtk_main_iteration_do(FALSE);
  }
  free(w->backbuf);
  free(w);
}

int capy_plat_window_open(struct capy_platform *plat, const char *title,
                          int32_t width, int32_t height) {
  struct capy_linux_win_state *w;
  if (!plat) return -1;
  if (width < 320) width = 320;
  if (height < 240) height = 240;
  if (!gtk_init_check(NULL, NULL)) return -1;
  w = (struct capy_linux_win_state *)calloc(1u, sizeof(*w));
  if (!w) return -1;
  w->gtk_ready = 1;
  w->width = width;
  w->height = height;
  w->last_cursor = CAPY_CURSOR_ARROW;

  w->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title(GTK_WINDOW(w->window),
                       title ? title : "CapyBrowser");
  gtk_window_set_default_size(GTK_WINDOW(w->window), width, height);

  w->area = gtk_drawing_area_new();
  gtk_widget_set_can_focus(w->area, TRUE);
  gtk_widget_add_events(w->area,
                        GDK_POINTER_MOTION_MASK | GDK_BUTTON_PRESS_MASK |
                        GDK_BUTTON_RELEASE_MASK | GDK_SCROLL_MASK |
                        GDK_SMOOTH_SCROLL_MASK | GDK_KEY_PRESS_MASK |
                        GDK_KEY_RELEASE_MASK);
  gtk_container_add(GTK_CONTAINER(w->window), w->area);

  g_signal_connect(w->area, "draw", G_CALLBACK(on_draw), w);
  g_signal_connect(w->window, "delete-event", G_CALLBACK(on_delete), w);
  g_signal_connect(w->area, "configure-event", G_CALLBACK(on_configure), w);
  g_signal_connect(w->area, "motion-notify-event", G_CALLBACK(on_motion), w);
  g_signal_connect(w->area, "button-press-event", G_CALLBACK(on_button), w);
  g_signal_connect(w->area, "button-release-event", G_CALLBACK(on_button), w);
  g_signal_connect(w->area, "scroll-event", G_CALLBACK(on_scroll), w);
  g_signal_connect(w->window, "key-press-event", G_CALLBACK(on_key), w);
  g_signal_connect(w->window, "key-release-event", G_CALLBACK(on_key), w);

  gtk_widget_show_all(w->window);
  gtk_widget_grab_focus(w->area);
  plat->win = w;
  return 0;
}

void capy_plat_window_close(struct capy_platform *plat) {
  if (!plat || !plat->win) return;
  plat_linux_win_destroy(plat->win);
  plat->win = NULL;
}

int capy_plat_window_get_size(const struct capy_platform *plat,
                              int32_t *out_w, int32_t *out_h) {
  if (!plat || !plat->win) return -1;
  if (out_w) *out_w = plat->win->width;
  if (out_h) *out_h = plat->win->height;
  return 0;
}

void capy_plat_window_set_title(struct capy_platform *plat, const char *title) {
  if (!plat || !plat->win || !plat->win->window || !title) return;
  gtk_window_set_title(GTK_WINDOW(plat->win->window), title);
}

void capy_plat_window_set_cursor(struct capy_platform *plat,
                                 enum capy_plat_cursor cursor) {
  GdkWindow *gw;
  GdkCursor *gc;
  const char *name = "default";
  if (!plat || !plat->win || !plat->win->area) return;
  if (plat->win->last_cursor == cursor) return;
  plat->win->last_cursor = cursor;
  gw = gtk_widget_get_window(plat->win->area);
  if (!gw) return;
  switch (cursor) {
  case CAPY_CURSOR_HAND:  name = "pointer"; break;
  case CAPY_CURSOR_IBEAM: name = "text"; break;
  case CAPY_CURSOR_WAIT:  name = "wait"; break;
  case CAPY_CURSOR_ARROW:
  default:                name = "default"; break;
  }
  gc = gdk_cursor_new_from_name(gdk_window_get_display(gw), name);
  if (gc) {
    gdk_window_set_cursor(gw, gc);
    g_object_unref(gc);
  }
}

int capy_plat_window_present(struct capy_platform *plat,
                             const uint32_t *argb, int32_t width,
                             int32_t height, int32_t stride_px) {
  struct capy_linux_win_state *w;
  size_t need;
  int32_t y;
  if (!plat || !plat->win || !argb || width <= 0 || height <= 0 ||
      stride_px < width)
    return -1;
  w = plat->win;
  need = (size_t)width * (size_t)height;
  if (need > w->backbuf_cap) {
    uint32_t *nb = (uint32_t *)realloc(w->backbuf, need * sizeof(uint32_t));
    if (!nb) return -1;
    w->backbuf = nb;
    w->backbuf_cap = need;
  }
  for (y = 0; y < height; ++y) {
    memcpy(w->backbuf + (size_t)y * (size_t)width,
           argb + (size_t)y * (size_t)stride_px,
           (size_t)width * sizeof(uint32_t));
  }
  w->bb_w = width;
  w->bb_h = height;
  w->bb_stride_px = width;
  if (w->area) gtk_widget_queue_draw(w->area);
  return 0;
}

int capy_plat_poll_event(struct capy_platform *plat,
                         struct capy_plat_event *out_ev) {
  if (!plat || !plat->win || !out_ev) return 0;
  memset(out_ev, 0, sizeof(*out_ev));
  while (g_main_context_iteration(NULL, FALSE)) {
    if (ev_pop(plat->win, out_ev)) return 1;
  }
  return ev_pop(plat->win, out_ev);
}

static gboolean wake_timeout_cb(gpointer data) {
  int *flag = (int *)data;
  *flag = 1;
  return G_SOURCE_REMOVE;
}

int capy_plat_wait_event(struct capy_platform *plat, uint32_t timeout_ms,
                         struct capy_plat_event *out_ev) {
  int timed_out = 0;
  guint tid = 0u;
  if (!plat || !plat->win || !out_ev) return 0;
  memset(out_ev, 0, sizeof(*out_ev));
  if (ev_pop(plat->win, out_ev)) return 1;
  if (timeout_ms == 0u) return capy_plat_poll_event(plat, out_ev);
  tid = g_timeout_add(timeout_ms, wake_timeout_cb, &timed_out);
  while (!timed_out && plat->win->q_head == plat->win->q_tail) {
    g_main_context_iteration(NULL, TRUE);
  }
  if (!timed_out && tid != 0u) g_source_remove(tid);
  return ev_pop(plat->win, out_ev);
}

int capy_plat_clipboard_get(struct capy_platform *plat, char *out, size_t cap) {
  GtkClipboard *cb;
  gchar *txt;
  size_t n;
  if (!plat || !plat->win || !out || cap == 0u) return -1;
  out[0] = '\0';
  cb = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
  if (!cb) return -1;
  txt = gtk_clipboard_wait_for_text(cb);
  if (!txt) return 0;
  n = strlen(txt);
  if (n >= cap) n = cap - 1u;
  memcpy(out, txt, n);
  out[n] = '\0';
  g_free(txt);
  return (int)n;
}

int capy_plat_clipboard_set(struct capy_platform *plat, const char *text,
                            size_t len) {
  GtkClipboard *cb;
  if (!plat || !plat->win || (!text && len > 0u)) return -1;
  cb = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
  if (!cb) return -1;
  gtk_clipboard_set_text(cb, text ? text : "", (gint)len);
  return 0;
}

int capy_plat_write_png(const char *path, const uint32_t *argb,
                        uint32_t width, uint32_t height) {
  cairo_surface_t *surf;
  cairo_status_t st;
  uint32_t *copy;
  size_t i, total;
  if (!path || !argb || width == 0u || height == 0u) return -1;
  total = (size_t)width * (size_t)height;
  copy = (uint32_t *)malloc(total * sizeof(uint32_t));
  if (!copy) return -1;
  /* Ensure opaque or premultiplied RGB bytes match Cairo's ARGB32 contract. */
  for (i = 0u; i < total; ++i) {
    uint32_t px = argb[i];
    uint32_t a = (px >> 24) & 0xFFu;
    if (a == 255u) {
      copy[i] = px;
    } else if (a == 0u) {
      copy[i] = 0u;
    } else {
      uint32_t r = (((px >> 16) & 0xFFu) * a + 127u) / 255u;
      uint32_t g = (((px >> 8) & 0xFFu) * a + 127u) / 255u;
      uint32_t b = ((px & 0xFFu) * a + 127u) / 255u;
      copy[i] = (a << 24) | (r << 16) | (g << 8) | b;
    }
  }
  surf = cairo_image_surface_create_for_data(
      (unsigned char *)copy, CAIRO_FORMAT_ARGB32,
      (int)width, (int)height, (int)width * 4);
  st = cairo_surface_status(surf);
  if (st == CAIRO_STATUS_SUCCESS) {
    st = cairo_surface_write_to_png(surf, path);
  }
  cairo_surface_destroy(surf);
  free(copy);
  return (st == CAIRO_STATUS_SUCCESS) ? 0 : -1;
}
