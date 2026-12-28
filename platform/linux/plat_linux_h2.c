/*
 * Linux PAL HTTP/2 client over ALPN-negotiated OpenSSL SSL* using libnghttp2.
 * Supports full RFC 9113 framing, HPACK static/dynamic/Huffman headers,
 * CONTINUATION frames, flow control (WINDOW_UPDATE), and mid-stream abort.
 */
#define _POSIX_C_SOURCE 200809L

#include "plat_linux_internal.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <nghttp2/nghttp2.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define H2_DEFAULT_MAX_BODY (16u * 1024u * 1024u)
#define H2_DEFAULT_UA "Mozilla/5.0 (X11; Linux x86_64) CapyBrowser/0.8.2"

struct h2_ctx {
  SSL *ssl;
  int fd;
  const struct capy_http_request *req;
  struct capy_http_response *resp;
  size_t raw_hdr_cap;
  uint8_t *body;
  size_t body_len;
  size_t body_cap;
  size_t max_body;
  size_t req_body_off;
  int32_t stream_id;
  int done;
  int error;
  int aborted;
};

static ssize_t h2_send_cb(nghttp2_session *sess, const uint8_t *data,
                          size_t length, int flags, void *user_data) {
  struct h2_ctx *hc = (struct h2_ctx *)user_data;
  int n;
  (void)sess;
  (void)flags;
  n = SSL_write(hc->ssl, data, (int)length);
  if (n > 0) return n;
  {
    int e = SSL_get_error(hc->ssl, n);
    if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE ||
        (e == SSL_ERROR_SYSCALL &&
         (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)))
      return NGHTTP2_ERR_WOULDBLOCK;
  }
  return NGHTTP2_ERR_CALLBACK_FAILURE;
}

static ssize_t h2_recv_cb(nghttp2_session *sess, uint8_t *buf, size_t length,
                          int flags, void *user_data) {
  struct h2_ctx *hc = (struct h2_ctx *)user_data;
  int n;
  (void)sess;
  (void)flags;
  n = SSL_read(hc->ssl, buf, (int)length);
  if (n > 0) return n;
  {
    int e = SSL_get_error(hc->ssl, n);
    if (e == SSL_ERROR_ZERO_RETURN) return NGHTTP2_ERR_EOF;
    if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE ||
        (e == SSL_ERROR_SYSCALL &&
         (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)))
      return NGHTTP2_ERR_WOULDBLOCK;
  }
  return NGHTTP2_ERR_CALLBACK_FAILURE;
}

static int h2_on_header_cb(nghttp2_session *sess, const nghttp2_frame *frame,
                           const uint8_t *name, size_t namelen,
                           const uint8_t *value, size_t valuelen,
                           uint8_t flags, void *user_data) {
  struct h2_ctx *hc = (struct h2_ctx *)user_data;
  (void)sess;
  (void)flags;
  if (frame->hd.type != NGHTTP2_HEADERS ||
      frame->headers.cat != NGHTTP2_HCAT_RESPONSE ||
      frame->hd.stream_id != hc->stream_id)
    return 0;
  if (namelen == 7u && memcmp(name, ":status", 7u) == 0) {
    char tmp[16];
    size_t n = valuelen < 15u ? valuelen : 15u;
    memcpy(tmp, value, n);
    tmp[n] = '\0';
    hc->resp->status_code = atoi(tmp);
    return 0;
  }
  if (namelen > 0u && name[0] != ':') {
    plat_linux_note_header(hc->resp, (const char *)name, namelen,
                           (const char *)value, valuelen);
    (void)plat_linux_append_header(&hc->resp->raw_headers,
                                   &hc->resp->raw_headers_len,
                                   &hc->raw_hdr_cap,
                                   (const char *)name, namelen,
                                   (const char *)value, valuelen);
  }
  return 0;
}

static int h2_on_data_cb(nghttp2_session *sess, uint8_t flags,
                         int32_t stream_id, const uint8_t *data, size_t len,
                         void *user_data) {
  struct h2_ctx *hc = (struct h2_ctx *)user_data;
  (void)sess;
  (void)flags;
  if (stream_id != hc->stream_id || len == 0u) return 0;
  if (hc->body_len + len < hc->body_len || hc->body_len + len > hc->max_body) {
    hc->error = -1;
    return NGHTTP2_ERR_CANCEL;
  }
  if (hc->body_len + len > hc->body_cap) {
    size_t nc = hc->body_cap ? (hc->body_cap * 2u) : 16384u;
    uint8_t *nb;
    while (nc < hc->body_len + len) nc *= 2u;
    if (nc > hc->max_body) nc = hc->max_body;
    nb = (uint8_t *)realloc(hc->body, nc + 1u);
    if (!nb) { hc->error = -1; return NGHTTP2_ERR_NOMEM; }
    hc->body = nb;
    hc->body_cap = nc;
  }
  memcpy(hc->body + hc->body_len, data, len);
  hc->body_len += len;
  hc->body[hc->body_len] = '\0';
  return 0;
}

static int h2_on_stream_close_cb(nghttp2_session *sess, int32_t stream_id,
                                 uint32_t error_code, void *user_data) {
  struct h2_ctx *hc = (struct h2_ctx *)user_data;
  (void)sess;
  if (stream_id == hc->stream_id) {
    hc->done = 1;
    if (error_code != NGHTTP2_NO_ERROR) hc->error = -1;
  }
  return 0;
}

static ssize_t h2_body_read_cb(nghttp2_session *sess, int32_t stream_id,
                               uint8_t *buf, size_t length, uint32_t *data_flags,
                               nghttp2_data_source *source, void *user_data) {
  struct h2_ctx *hc = (struct h2_ctx *)user_data;
  size_t rem;
  (void)sess;
  (void)stream_id;
  (void)source;
  rem = hc->req->body_len - hc->req_body_off;
  if (rem > length) rem = length;
  if (rem > 0u) {
    memcpy(buf, hc->req->body + hc->req_body_off, rem);
    hc->req_body_off += rem;
  }
  if (hc->req_body_off >= hc->req->body_len)
    *data_flags |= NGHTTP2_DATA_FLAG_EOF;
  return (ssize_t)rem;
}

struct dyn_hdr {
  char name[64];
  char val[1024];
};

static size_t parse_extra_hdrs(const char *raw, struct dyn_hdr *out, size_t max) {
  size_t count = 0u;
  const char *p = raw;
  if (!raw) return 0u;
  while (*p && count < max) {
    const char *nl = strchr(p, '\n');
    size_t ll = nl ? (size_t)(nl - p) : strlen(p);
    const char *col;
    if (ll > 0u && p[ll - 1u] == '\r') ll--;
    col = (const char *)memchr(p, ':', ll);
    if (col) {
      size_t nlen = (size_t)(col - p), vlen = ll - nlen - 1u, i;
      const char *vp = col + 1;
      while (vlen > 0u && (*vp == ' ' || *vp == '\t')) { vp++; vlen--; }
      if (nlen > 0u && nlen < sizeof(out[count].name) &&
          vlen < sizeof(out[count].val)) {
        for (i = 0u; i < nlen; ++i)
          out[count].name[i] = (char)tolower((unsigned char)p[i]);
        out[count].name[nlen] = '\0';
        memcpy(out[count].val, vp, vlen);
        out[count].val[vlen] = '\0';
        if (strcmp(out[count].name, "host") != 0 &&
            strcmp(out[count].name, "connection") != 0 &&
            strcmp(out[count].name, "transfer-encoding") != 0) {
          count++;
        }
      }
    }
    if (!nl) break;
    p = nl + 1;
  }
  return count;
}

static void add_nv(nghttp2_nv *nva, size_t *cnt, size_t cap,
                   const char *name, const char *val) {
  if (*cnt >= cap) return;
  nva[*cnt].name = (uint8_t *)(uintptr_t)name;
  nva[*cnt].namelen = strlen(name);
  nva[*cnt].value = (uint8_t *)(uintptr_t)val;
  nva[*cnt].valuelen = strlen(val);
  nva[*cnt].flags = NGHTTP2_NV_FLAG_NONE;
  (*cnt)++;
}

int plat_linux_h2_exchange(SSL *ssl, const char *scheme, const char *authority,
                           const char *path, const struct capy_http_request *req,
                           struct capy_http_response *resp,
                           uint8_t **raw_body, size_t *raw_len,
                           uint64_t deadline_ms) {
  nghttp2_session_callbacks *cbs = NULL;
  nghttp2_session *sess = NULL;
  struct h2_ctx hc;
  nghttp2_nv nva[32];
  size_t nvc = 0u, extra_n = 0u, i;
  struct dyn_hdr extras[16];
  nghttp2_settings_entry iv[2] = {
      {NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS, 16},
      {NGHTTP2_SETTINGS_INITIAL_WINDOW_SIZE, 1024 * 1024},
  };
  const char *method = req->method && req->method[0] ? req->method : "GET";
  const char *ua = req->user_agent && req->user_agent[0] ? req->user_agent
                                                         : H2_DEFAULT_UA;
  int rc, saved_flags = -1;

  memset(&hc, 0, sizeof(hc));
  hc.ssl = ssl;
  hc.fd = SSL_get_fd(ssl);
  hc.req = req;
  hc.resp = resp;
  hc.max_body = req->max_body_bytes ? req->max_body_bytes : H2_DEFAULT_MAX_BODY;

  if (nghttp2_session_callbacks_new(&cbs) != 0) return -1;
  nghttp2_session_callbacks_set_send_callback(cbs, h2_send_cb);
  nghttp2_session_callbacks_set_recv_callback(cbs, h2_recv_cb);
  nghttp2_session_callbacks_set_on_header_callback(cbs, h2_on_header_cb);
  nghttp2_session_callbacks_set_on_data_chunk_recv_callback(cbs, h2_on_data_cb);
  nghttp2_session_callbacks_set_on_stream_close_callback(cbs, h2_on_stream_close_cb);

  if (nghttp2_session_client_new(&sess, cbs, &hc) != 0) {
    nghttp2_session_callbacks_del(cbs);
    return -1;
  }
  nghttp2_session_callbacks_del(cbs);
  (void)nghttp2_submit_settings(sess, NGHTTP2_FLAG_NONE, iv, 2u);
  (void)nghttp2_session_set_local_window_size(sess, NGHTTP2_FLAG_NONE, 0,
                                              4 * 1024 * 1024);

  add_nv(nva, &nvc, 32u, ":method", method);
  add_nv(nva, &nvc, 32u, ":scheme", scheme);
  add_nv(nva, &nvc, 32u, ":authority", authority);
  add_nv(nva, &nvc, 32u, ":path", path);
  add_nv(nva, &nvc, 32u, "user-agent", ua);
  add_nv(nva, &nvc, 32u, "accept",
         "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8");
  add_nv(nva, &nvc, 32u, "accept-encoding", "br, gzip, deflate");
  if (req->referer && req->referer[0])
    add_nv(nva, &nvc, 32u, "referer", req->referer);
  if (req->cookie_hdr && req->cookie_hdr[0] && !req->ephemeral)
    add_nv(nva, &nvc, 32u, "cookie", req->cookie_hdr);
  if (req->content_type && req->content_type[0])
    add_nv(nva, &nvc, 32u, "content-type", req->content_type);
  extra_n = parse_extra_hdrs(req->headers_raw, extras, 16u);
  for (i = 0u; i < extra_n; ++i)
    add_nv(nva, &nvc, 32u, extras[i].name, extras[i].val);

  if (req->body && req->body_len > 0u) {
    nghttp2_data_provider dp;
    dp.source.ptr = &hc;
    dp.read_callback = h2_body_read_cb;
    hc.stream_id = nghttp2_submit_request(sess, NULL, nva, nvc, &dp, NULL);
  } else {
    hc.stream_id = nghttp2_submit_request(sess, NULL, nva, nvc, NULL, NULL);
  }
  if (hc.stream_id < 0) {
    nghttp2_session_del(sess);
    return -1;
  }

  if (hc.fd >= 0) {
    saved_flags = fcntl(hc.fd, F_GETFL, 0);
    if (saved_flags >= 0) (void)fcntl(hc.fd, F_SETFL, saved_flags | O_NONBLOCK);
  }

  while (!hc.done && !hc.error) {
    uint64_t now = capy_plat_now_ms();
    int want_w, want_r, rem_ms;
    struct pollfd pfd;
    if (req->on_wait_tick) req->on_wait_tick(req->wait_ctx, now);
    if (req->is_aborted && req->is_aborted(req->abort_ctx)) {
      hc.aborted = 1;
      break;
    }
    if (now >= deadline_ms) { hc.error = -1; break; }
    rc = nghttp2_session_send(sess);
    if (rc != 0 && rc != NGHTTP2_ERR_WOULDBLOCK) { hc.error = -1; break; }
    if (SSL_pending(ssl) > 0) {
      rc = nghttp2_session_recv(sess);
      if (rc != 0 && rc != NGHTTP2_ERR_WOULDBLOCK) { hc.error = -1; break; }
      continue;
    }
    want_r = nghttp2_session_want_read(sess);
    want_w = nghttp2_session_want_write(sess);
    if (!want_r && !want_w) break;
    pfd.fd = hc.fd;
    pfd.events = (short)((want_r ? POLLIN : 0) | (want_w ? POLLOUT : 0));
    pfd.revents = 0;
    rem_ms = (int)(deadline_ms - now);
    if (rem_ms > 50) rem_ms = 50;
    if (poll(&pfd, 1u, rem_ms) > 0) {
      if (pfd.revents & (POLLIN | POLLERR | POLLHUP)) {
        rc = nghttp2_session_recv(sess);
        if (rc != 0 && rc != NGHTTP2_ERR_WOULDBLOCK) { hc.error = -1; break; }
      }
      if (pfd.revents & POLLOUT) {
        rc = nghttp2_session_send(sess);
        if (rc != 0 && rc != NGHTTP2_ERR_WOULDBLOCK) { hc.error = -1; break; }
      }
    }
  }

  if (hc.fd >= 0 && saved_flags >= 0)
    (void)fcntl(hc.fd, F_SETFL, saved_flags);
  nghttp2_session_del(sess);
  resp->http_version_minor = 2;
  if (hc.aborted) {
    resp->aborted = 1;
    free(hc.body);
    return -2;
  }
  if (hc.error || !hc.done) {
    free(hc.body);
    return -1;
  }
  if (!hc.body) {
    hc.body = (uint8_t *)calloc(1u, 1u);
    if (!hc.body) return -1;
  }
  *raw_body = hc.body;
  *raw_len = hc.body_len;
  return 0;
}
