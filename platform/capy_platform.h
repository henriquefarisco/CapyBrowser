/*
 * CapyBrowser Platform Abstraction Layer (PAL) — Pure C11 contract.
 *
 * Isolates all OS-specific surfaces (window/framebuffer, input events,
 * clipboard, font shaping/rasterization, TLS/HTTP1.1/HTTP2/Brotli/gzip
 * transport, SHA-256, deflate/inflate, PCM audio sink, origin-scoped
 * persistent storage, downloads, PNG export) from the portable desktop shell
 * (`app/`) and the freestanding browser core (`src/`).
 *
 * Framebuffer pixel format: 32-bit packed ARGB (`0xAARRGGBB`, host-endian
 * uint32_t; matches CapyCodecs and Cairo CAIRO_FORMAT_ARGB32 on little-endian
 * hosts). Top-left origin, row-major.
 */
#ifndef CAPY_PLATFORM_H
#define CAPY_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

#include "host_adapter.h"

#define CAPY_PAL_ABI_VERSION 1u

struct capy_platform;

/* ---- Cursor shapes ------------------------------------------------------- */

enum capy_plat_cursor {
  CAPY_CURSOR_ARROW = 0,
  CAPY_CURSOR_HAND,
  CAPY_CURSOR_IBEAM,
  CAPY_CURSOR_WAIT
};

/* ---- Events -------------------------------------------------------------- */

enum capy_plat_event_kind {
  CAPY_EV_NONE = 0,
  CAPY_EV_QUIT,
  CAPY_EV_RESIZE,
  CAPY_EV_MOUSE_MOVE,
  CAPY_EV_MOUSE_DOWN,
  CAPY_EV_MOUSE_UP,
  CAPY_EV_WHEEL,
  CAPY_EV_KEY_DOWN,
  CAPY_EV_KEY_UP,
  CAPY_EV_TEXT
};

enum capy_plat_mods {
  CAPY_MOD_SHIFT = (1u << 0),
  CAPY_MOD_CTRL  = (1u << 1),
  CAPY_MOD_ALT   = (1u << 2),
  CAPY_MOD_SUPER = (1u << 3)
};

enum capy_plat_button {
  CAPY_BTN_NONE   = 0,
  CAPY_BTN_LEFT   = 1,
  CAPY_BTN_MIDDLE = 2,
  CAPY_BTN_RIGHT  = 3
};

enum capy_plat_key {
  CAPY_KEY_UNKNOWN = 0,
  CAPY_KEY_BACKSPACE = 8,
  CAPY_KEY_TAB = 9,
  CAPY_KEY_ENTER = 13,
  CAPY_KEY_ESCAPE = 27,
  CAPY_KEY_SPACE = 32,
  CAPY_KEY_DELETE = 127,
  CAPY_KEY_LEFT = 256,
  CAPY_KEY_RIGHT,
  CAPY_KEY_UP,
  CAPY_KEY_DOWN,
  CAPY_KEY_HOME,
  CAPY_KEY_END,
  CAPY_KEY_PAGE_UP,
  CAPY_KEY_PAGE_DOWN,
  CAPY_KEY_F5,
  CAPY_KEY_F12
};

struct capy_plat_event {
  enum capy_plat_event_kind kind;
  int32_t x;
  int32_t y;
  int32_t width;
  int32_t height;
  int32_t wheel_dx;
  int32_t wheel_dy;
  uint32_t button;
  uint32_t mods;
  uint32_t key;        /* ASCII lowercase or enum capy_plat_key */
  char text[64];       /* UTF-8 for CAPY_EV_TEXT */
  size_t text_len;
};

/* ---- Lifecycle & Window -------------------------------------------------- */

struct capy_platform *capy_plat_create(void);
void capy_plat_destroy(struct capy_platform *plat);

int capy_plat_window_open(struct capy_platform *plat, const char *title,
                          int32_t width, int32_t height);
void capy_plat_window_close(struct capy_platform *plat);
int capy_plat_window_get_size(const struct capy_platform *plat,
                              int32_t *out_w, int32_t *out_h);
void capy_plat_window_set_title(struct capy_platform *plat, const char *title);
void capy_plat_window_set_cursor(struct capy_platform *plat,
                                 enum capy_plat_cursor cursor);
int capy_plat_window_present(struct capy_platform *plat,
                             const uint32_t *argb, int32_t width,
                             int32_t height, int32_t stride_px);

int capy_plat_poll_event(struct capy_platform *plat,
                         struct capy_plat_event *out_ev);
int capy_plat_wait_event(struct capy_platform *plat, uint32_t timeout_ms,
                         struct capy_plat_event *out_ev);

int capy_plat_clipboard_get(struct capy_platform *plat, char *out, size_t cap);
int capy_plat_clipboard_set(struct capy_platform *plat, const char *text,
                            size_t len);

uint64_t capy_plat_now_ms(void);

/* ---- PNG export (for headless verification & screenshots) ---------------- */

int capy_plat_write_png(const char *path, const uint32_t *argb,
                        uint32_t width, uint32_t height);

/* ---- Fonts & Text Shaping ------------------------------------------------ */

struct capy_font_draw_opts {
  int32_t clip_x0, clip_y0, clip_x1, clip_y1;
  uint32_t size_px;
  int bold;
  int italic;
  int mono;
  uint32_t argb;
  uint8_t opacity;
  int mask_password;
};

int capy_plat_font_init(struct capy_platform *plat);
uint32_t capy_plat_font_measure_px(struct capy_platform *plat,
                                   const char *utf8, size_t len,
                                   uint32_t size_px, int bold, int mono);
uint32_t capy_plat_font_line_height_px(struct capy_platform *plat,
                                       uint32_t size_px);
uint32_t capy_plat_font_ascent_px(struct capy_platform *plat,
                                  uint32_t size_px);
int32_t capy_plat_font_draw_utf8(struct capy_platform *plat,
                                 uint32_t *dst, uint32_t dst_w, uint32_t dst_h,
                                 int32_t x, int32_t y_top,
                                 const char *utf8, size_t len,
                                 const struct capy_font_draw_opts *opts);
int capy_plat_font_shape_text(struct capy_platform *plat,
                              const char *utf8, size_t utf8_len,
                              const struct capy_font_style_desc *style,
                              struct capy_shaped_glyph *out_glyphs,
                              size_t out_cap,
                              struct capy_text_run_metrics *out_metrics);
int capy_plat_font_metrics_q6(struct capy_platform *plat,
                              const struct capy_font_style_desc *style,
                              int32_t *ascent_q6, int32_t *descent_q6,
                              int32_t *line_height_q6);

/* ---- Network Transport (HTTP/1.1, HTTP/2, TLS 1.3, Brotli, gzip) --------- */

typedef int (*capy_http_abort_fn)(void *ctx);

struct capy_http_request {
  const char *method;       /* "GET", "POST", "HEAD", ... */
  const char *url;
  const char *headers_raw;  /* optional "Name: Value\r\n..." */
  const char *content_type;
  const char *body;
  size_t body_len;
  uint32_t timeout_ms;      /* 0 -> default 15000 ms */
  int follow_redirects;     /* 1 = follow 301/302/303/307/308 */
  int max_redirects;        /* 0 -> default 8 */
  size_t max_body_bytes;    /* 0 -> default 16 MiB */
  int ephemeral;
  int block_third_party;
  const char *user_agent;   /* optional override */
  const char *referer;      /* optional Referer */
  const char *cookie_hdr;   /* optional Cookie header value */
  capy_http_abort_fn is_aborted;
  void *abort_ctx;
  /* Optional incremental progress/abort pump during slow body reads. */
  void (*on_wait_tick)(void *ctx, uint64_t now_ms);
  void *wait_ctx;
};

struct capy_http_response {
  int status_code;
  int aborted;
  int error_code;           /* 0 ok, <0 transport/TLS/policy error */
  char error_msg[128];
  char final_url[2049];
  char content_type[128];
  char content_encoding[64];
  char content_disposition[256];
  char location[2049];
  char *raw_headers;        /* heap-allocated "Name: Value\r\n..." */
  size_t raw_headers_len;
  uint8_t *body;            /* heap-allocated decoded body */
  size_t body_len;
  int http_version_minor;   /* 1 = HTTP/1.1, 2 = HTTP/2 */
  int tls_used;
  int cert_verified;
  char tls_version[24];
  char tls_cipher[64];
  char alpn_proto[16];
  char cert_subject[128];
  char cert_issuer[128];
  int redirect_count;
};

int capy_plat_http_fetch(struct capy_platform *plat,
                         const struct capy_http_request *req,
                         struct capy_http_response *resp);
void capy_plat_http_response_free(struct capy_http_response *resp);

/* ---- Compression & Crypto helpers ---------------------------------------- */

int capy_plat_inflate(uint8_t *dst, size_t *dst_len,
                      const uint8_t *src, size_t src_len);
int capy_plat_decompress_gzip(const uint8_t *src, size_t src_len,
                              size_t max_out, uint8_t **out, size_t *out_len);
int capy_plat_decompress_brotli(const uint8_t *src, size_t src_len,
                                size_t max_out, uint8_t **out, size_t *out_len);
int capy_plat_sha256(const uint8_t *data, size_t len, uint8_t out[32]);

/* ---- PCM Audio Sink ------------------------------------------------------ */

int capy_plat_audio_open(struct capy_platform *plat, uint32_t sample_rate,
                         uint16_t channels);
int capy_plat_audio_write(struct capy_platform *plat, const int16_t *pcm_s16,
                          size_t frame_count);
void capy_plat_audio_close(struct capy_platform *plat);

/* ---- Origin-Scoped Persistent Storage ------------------------------------ */

int capy_plat_storage_get(struct capy_platform *plat, const char *origin,
                          int is_session, const char *key,
                          char *out_val, size_t out_cap);
int capy_plat_storage_set(struct capy_platform *plat, const char *origin,
                          int is_session, int ephemeral,
                          const char *key, const char *val);
int capy_plat_storage_del(struct capy_platform *plat, const char *origin,
                          int is_session, int ephemeral, const char *key);
int capy_plat_storage_clr(struct capy_platform *plat, const char *origin,
                          int is_session, int ephemeral);

/* ---- Downloads & Filesystem ---------------------------------------------- */

int capy_plat_download_dir(char *out, size_t cap);
int capy_plat_save_file(const char *dir, const char *sanitized_name,
                        const uint8_t *data, size_t len,
                        char *out_path, size_t out_cap);

#endif /* CAPY_PLATFORM_H */
