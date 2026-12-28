/*
 * Linux platform backend internal shared struct and helpers.
 */
#ifndef CAPY_PLAT_LINUX_INTERNAL_H
#define CAPY_PLAT_LINUX_INTERNAL_H

#include "capy_platform.h"

#include <openssl/ssl.h>

struct capy_linux_font_state;
struct capy_linux_win_state;

struct capy_mem_kv {
  char *origin;
  char *key;
  char *val;
  int is_session;
  struct capy_mem_kv *next;
};

struct capy_platform {
  struct capy_linux_win_state *win;
  struct capy_linux_font_state *font;
  SSL_CTX *ssl_ctx;
  struct capy_mem_kv *mem_store;
  char data_dir[512];
  int audio_fd;
  void *audio_dl;
  void *audio_handle;
  int audio_kind; /* 0=none, 1=pulse-simple, 2=alsa */
  uint32_t audio_sr;
  uint16_t audio_ch;
  int (*pa_write)(void *s, const void *data, size_t bytes, int *err);
  void (*pa_free)(void *s);
  long (*alsa_writei)(void *pcm, const void *buf, unsigned long frames);
  int (*alsa_recover)(void *pcm, int err, int silent);
  int (*alsa_close)(void *pcm);
};

/* plat_linux_window.c */
void plat_linux_win_destroy(struct capy_linux_win_state *w);

/* plat_linux_font.c */
void plat_linux_font_destroy(struct capy_linux_font_state *f);

/* plat_linux_h2.c */
int plat_linux_h2_exchange(SSL *ssl, const char *scheme, const char *authority,
                           const char *path, const struct capy_http_request *req,
                           struct capy_http_response *resp,
                           uint8_t **raw_body, size_t *raw_len,
                           uint64_t deadline_ms);

/* plat_linux_net.c helpers */
void plat_linux_copy_str(char *dst, size_t cap, const char *src);
int plat_linux_eq_ci_n(const char *a, size_t n, const char *lit);
void plat_linux_trim_val(const char *in, size_t in_len, char *out, size_t cap);
void plat_linux_ssl_info(SSL *ssl, struct capy_http_response *resp);
void plat_linux_net_destroy(struct capy_platform *plat);
int plat_linux_append_header(char **buf, size_t *len, size_t *cap,
                             const char *name, size_t nlen,
                             const char *val, size_t vlen);
void plat_linux_note_header(struct capy_http_response *resp,
                            const char *name, size_t nlen,
                            const char *val, size_t vlen);

#endif /* CAPY_PLAT_LINUX_INTERNAL_H */
