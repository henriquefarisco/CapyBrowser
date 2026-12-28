/*
 * Linux PAL network transport: POSIX TCP sockets + OpenSSL TLS 1.3
 * (fail-closed SSL_VERIFY_PEER, SNI, hostname verification, ALPN h2/http/1.1),
 * HTTP/1.1 (Content-Length + chunked), HTTP/2 delegation (plat_linux_h2.c),
 * Brotli/gzip/deflate decompression, SHA-256 (EVP), and PNG zlib inflate.
 */
#define _POSIX_C_SOURCE 200809L

#include "plat_linux_internal.h"
#include "url_parse.h"

#include <arpa/inet.h>
#include <brotli/decode.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#include <zlib.h>

#define NET_DEFAULT_TIMEOUT_MS 15000u
#define NET_DEFAULT_MAX_BODY (16u * 1024u * 1024u)
#define NET_DEFAULT_MAX_REDIRECTS 8
#define NET_DEFAULT_UA "Mozilla/5.0 (X11; Linux x86_64) CapyBrowser/0.8.2"

void plat_linux_copy_str(char *dst, size_t cap, const char *src) {
  size_t i = 0u;
  if (!dst || cap == 0u) return;
  if (!src) { dst[0] = '\0'; return; }
  while (src[i] && i + 1u < cap) { dst[i] = src[i]; i++; }
  dst[i] = '\0';
}

int plat_linux_eq_ci_n(const char *a, size_t n, const char *lit) {
  size_t i;
  for (i = 0u; i < n; ++i) {
    if (!lit[i] || tolower((unsigned char)a[i]) != tolower((unsigned char)lit[i]))
      return 0;
  }
  return lit[n] == '\0';
}

void plat_linux_trim_val(const char *in, size_t in_len, char *out, size_t cap) {
  size_t s = 0u, e = in_len, n;
  if (!out || cap == 0u) return;
  while (s < e && (in[s] == ' ' || in[s] == '\t' || in[s] == '\r' || in[s] == '\n'))
    s++;
  while (e > s && (in[e - 1u] == ' ' || in[e - 1u] == '\t' ||
                   in[e - 1u] == '\r' || in[e - 1u] == '\n'))
    e--;
  n = e - s;
  if (n >= cap) n = cap - 1u;
  if (n > 0u) memcpy(out, in + s, n);
  out[n] = '\0';
}

int plat_linux_append_header(char **buf, size_t *len, size_t *cap,
                             const char *name, size_t nlen,
                             const char *val, size_t vlen) {
  size_t need = *len + nlen + vlen + 4u + 1u;
  if (need > *cap) {
    size_t nc = *cap ? (*cap * 2u) : 1024u;
    char *nb;
    while (nc < need) nc *= 2u;
    if (nc > 512u * 1024u) return -1;
    nb = (char *)realloc(*buf, nc);
    if (!nb) return -1;
    *buf = nb;
    *cap = nc;
  }
  memcpy(*buf + *len, name, nlen);
  *len += nlen;
  (*buf)[(*len)++] = ':';
  (*buf)[(*len)++] = ' ';
  memcpy(*buf + *len, val, vlen);
  *len += vlen;
  (*buf)[(*len)++] = '\r';
  (*buf)[(*len)++] = '\n';
  (*buf)[*len] = '\0';
  return 0;
}

void plat_linux_note_header(struct capy_http_response *resp,
                            const char *name, size_t nlen,
                            const char *val, size_t vlen) {
  if (plat_linux_eq_ci_n(name, nlen, "content-type")) {
    plat_linux_trim_val(val, vlen, resp->content_type, sizeof(resp->content_type));
  } else if (plat_linux_eq_ci_n(name, nlen, "content-encoding")) {
    plat_linux_trim_val(val, vlen, resp->content_encoding,
                        sizeof(resp->content_encoding));
  } else if (plat_linux_eq_ci_n(name, nlen, "content-disposition")) {
    plat_linux_trim_val(val, vlen, resp->content_disposition,
                        sizeof(resp->content_disposition));
  } else if (plat_linux_eq_ci_n(name, nlen, "location")) {
    plat_linux_trim_val(val, vlen, resp->location, sizeof(resp->location));
  }
}

void plat_linux_ssl_info(SSL *ssl, struct capy_http_response *resp) {
  const unsigned char *alpn = NULL;
  unsigned int alpn_len = 0u;
  X509 *cert;
  resp->tls_used = 1;
  plat_linux_copy_str(resp->tls_version, sizeof(resp->tls_version),
                      SSL_get_version(ssl));
  plat_linux_copy_str(resp->tls_cipher, sizeof(resp->tls_cipher),
                      SSL_get_cipher_name(ssl));
  SSL_get0_alpn_selected(ssl, &alpn, &alpn_len);
  if (alpn && alpn_len > 0u && alpn_len < sizeof(resp->alpn_proto)) {
    memcpy(resp->alpn_proto, alpn, alpn_len);
    resp->alpn_proto[alpn_len] = '\0';
  }
  resp->cert_verified = (SSL_get_verify_result(ssl) == X509_V_OK) ? 1 : 0;
  cert = SSL_get1_peer_certificate(ssl);
  if (cert) {
    X509_NAME_oneline(X509_get_subject_name(cert), resp->cert_subject,
                      (int)sizeof(resp->cert_subject));
    X509_NAME_oneline(X509_get_issuer_name(cert), resp->cert_issuer,
                      (int)sizeof(resp->cert_issuer));
    X509_free(cert);
  }
}

static int ensure_ssl_ctx(struct capy_platform *plat) {
  static const unsigned char alpn_protos[] = {2, 'h', '2', 8, 'h', 't', 't', 'p',
                                              '/', '1', '.', '1'};
  if (plat->ssl_ctx) return 0;
  plat->ssl_ctx = SSL_CTX_new(TLS_client_method());
  if (!plat->ssl_ctx) return -1;
  SSL_CTX_set_min_proto_version(plat->ssl_ctx, TLS1_2_VERSION);
  SSL_CTX_set_verify(plat->ssl_ctx, SSL_VERIFY_PEER, NULL);
  if (SSL_CTX_set_default_verify_paths(plat->ssl_ctx) != 1) {
    SSL_CTX_free(plat->ssl_ctx);
    plat->ssl_ctx = NULL;
    return -1;
  }
  (void)SSL_CTX_set_alpn_protos(plat->ssl_ctx, alpn_protos,
                                (unsigned int)sizeof(alpn_protos));
  return 0;
}

void plat_linux_net_destroy(struct capy_platform *plat) {
  if (plat && plat->ssl_ctx) {
    SSL_CTX_free(plat->ssl_ctx);
    plat->ssl_ctx = NULL;
  }
}

static int connect_tcp(const char *host, uint32_t port, uint64_t deadline_ms) {
  struct addrinfo hints, *res = NULL, *it;
  char port_s[16];
  int fd = -1;
  memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  snprintf(port_s, sizeof(port_s), "%u", (unsigned)port);
  if (getaddrinfo(host, port_s, &hints, &res) != 0) return -1;
  for (it = res; it; it = it->ai_next) {
    int flags, rc;
    uint64_t now = capy_plat_now_ms();
    if (now >= deadline_ms) break;
    fd = socket(it->ai_family, it->ai_socktype, it->ai_protocol);
    if (fd < 0) continue;
    flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    rc = connect(fd, it->ai_addr, it->ai_addrlen);
    if (rc == 0) {
      if (flags >= 0) (void)fcntl(fd, F_SETFL, flags);
      break;
    }
    if (errno == EINPROGRESS) {
      struct pollfd pfd;
      int rem = (int)(deadline_ms - capy_plat_now_ms());
      if (rem < 50) rem = 50;
      pfd.fd = fd;
      pfd.events = POLLOUT;
      pfd.revents = 0;
      if (poll(&pfd, 1u, rem) > 0 && (pfd.revents & POLLOUT)) {
        int so_err = 0;
        socklen_t sl = sizeof(so_err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &sl) == 0 &&
            so_err == 0) {
          if (flags >= 0) (void)fcntl(fd, F_SETFL, flags);
          break;
        }
      }
    }
    close(fd);
    fd = -1;
  }
  freeaddrinfo(res);
  return fd;
}

static void set_sock_timeout(int fd, uint32_t ms) {
  struct timeval tv;
  if (ms < 50u) ms = 50u;
  tv.tv_sec = (time_t)(ms / 1000u);
  tv.tv_usec = (suseconds_t)((ms % 1000u) * 1000u);
  (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static ssize_t io_read(int fd, SSL *ssl, uint8_t *buf, size_t cap,
                       uint64_t deadline_ms,
                       const struct capy_http_request *req, int *out_aborted) {
  for (;;) {
    uint64_t now = capy_plat_now_ms();
    int rem_ms;
    struct pollfd pfd;
    int pr;
    if (req && req->on_wait_tick) req->on_wait_tick(req->wait_ctx, now);
    if (req && req->is_aborted && req->is_aborted(req->abort_ctx)) {
      if (out_aborted) *out_aborted = 1;
      return -2;
    }
    if (now >= deadline_ms) return -1;
    if (ssl && SSL_pending(ssl) > 0) {
      int n = SSL_read(ssl, buf, (int)cap);
      if (n >= 0) return n;
      int e = SSL_get_error(ssl, n);
      if (e == SSL_ERROR_ZERO_RETURN) return 0;
      if (e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE) return -1;
    }
    rem_ms = (int)(deadline_ms - now);
    if (rem_ms > 50) rem_ms = 50;
    pfd.fd = fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    pr = poll(&pfd, 1u, rem_ms);
    if (pr < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    if (pr == 0) continue;
    if (ssl) {
      int n = SSL_read(ssl, buf, (int)cap);
      if (n > 0) return n;
      int e = SSL_get_error(ssl, n);
      if (e == SSL_ERROR_ZERO_RETURN) return 0;
      if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) continue;
      return -1;
    } else {
      ssize_t n = recv(fd, buf, cap, 0);
      if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
        continue;
      return n;
    }
  }
}

static int io_write_all(int fd, SSL *ssl, const void *data, size_t len) {
  const uint8_t *p = (const uint8_t *)data;
  size_t off = 0u;
  while (off < len) {
    ssize_t n = ssl ? (ssize_t)SSL_write(ssl, p + off, (int)(len - off))
                    : send(fd, p + off, len - off, 0);
    if (n <= 0) return -1;
    off += (size_t)n;
  }
  return 0;
}

static int buf_append(uint8_t **buf, size_t *len, size_t *cap,
                      const uint8_t *data, size_t n, size_t max_bytes) {
  if (n == 0u) return 0;
  if (*len + n < *len || *len + n > max_bytes) return -1;
  if (*len + n > *cap) {
    size_t nc = *cap ? (*cap * 2u) : 8192u;
    uint8_t *nb;
    while (nc < *len + n) nc *= 2u;
    if (nc > max_bytes) nc = max_bytes;
    nb = (uint8_t *)realloc(*buf, nc + 1u);
    if (!nb) return -1;
    *buf = nb;
    *cap = nc;
  }
  memcpy(*buf + *len, data, n);
  *len += n;
  (*buf)[*len] = '\0';
  return 0;
}

static int decode_chunked(const uint8_t *in, size_t in_len, size_t max_bytes,
                          uint8_t **out, size_t *out_len) {
  size_t pos = 0u, cap = 0u;
  *out = NULL;
  *out_len = 0u;
  while (pos < in_len) {
    size_t sz = 0u;
    int got_digit = 0;
    while (pos < in_len) {
      unsigned char c = in[pos];
      if (c >= '0' && c <= '9') { sz = sz * 16u + (c - '0'); got_digit = 1; }
      else if (c >= 'a' && c <= 'f') { sz = sz * 16u + (c - 'a' + 10u); got_digit = 1; }
      else if (c >= 'A' && c <= 'F') { sz = sz * 16u + (c - 'A' + 10u); got_digit = 1; }
      else break;
      pos++;
    }
    if (!got_digit) break;
    while (pos < in_len && in[pos] != '\n') pos++;
    if (pos < in_len && in[pos] == '\n') pos++;
    if (sz == 0u) break;
    if (pos + sz > in_len) sz = in_len - pos;
    if (buf_append(out, out_len, &cap, in + pos, sz, max_bytes) != 0) {
      free(*out); *out = NULL; *out_len = 0u;
      return -1;
    }
    pos += sz;
    if (pos < in_len && in[pos] == '\r') pos++;
    if (pos < in_len && in[pos] == '\n') pos++;
  }
  return 0;
}

static int http1_exchange(int fd, SSL *ssl, const char *host, uint32_t port,
                          int is_https, const char *path_q,
                          const struct capy_http_request *req,
                          struct capy_http_response *resp,
                          uint8_t **raw_body, size_t *raw_len,
                          uint64_t deadline_ms) {
  char req_buf[8192];
  size_t pos = 0u, max_body = req->max_body_bytes ? req->max_body_bytes
                                                   : NET_DEFAULT_MAX_BODY;
  const char *method = req->method && req->method[0] ? req->method : "GET";
  const char *ua = req->user_agent && req->user_agent[0] ? req->user_agent
                                                         : NET_DEFAULT_UA;
  uint8_t *wire = NULL;
  size_t wire_len = 0u, wire_cap = 0u;
  uint8_t tmp[16384];
  size_t hdr_end = 0u;
  int found_hdr = 0, is_chunked = 0;
  long long content_len = -1;
  int aborted = 0;

  if ((is_https && port != 443u) || (!is_https && port != 80u)) {
    pos += (size_t)snprintf(req_buf + pos, sizeof(req_buf) - pos,
                            "%s %s HTTP/1.1\r\nHost: %s:%u\r\n",
                            method, path_q, host, (unsigned)port);
  } else {
    pos += (size_t)snprintf(req_buf + pos, sizeof(req_buf) - pos,
                            "%s %s HTTP/1.1\r\nHost: %s\r\n",
                            method, path_q, host);
  }
  pos += (size_t)snprintf(req_buf + pos, sizeof(req_buf) - pos,
                          "User-Agent: %s\r\n"
                          "Accept: text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8\r\n"
                          "Accept-Encoding: br, gzip, deflate\r\n"
                          "Connection: close\r\n", ua);
  if (req->referer && req->referer[0] && pos + strlen(req->referer) + 16u < sizeof(req_buf))
    pos += (size_t)snprintf(req_buf + pos, sizeof(req_buf) - pos,
                            "Referer: %s\r\n", req->referer);
  if (req->cookie_hdr && req->cookie_hdr[0] && !req->ephemeral &&
      pos + strlen(req->cookie_hdr) + 16u < sizeof(req_buf))
    pos += (size_t)snprintf(req_buf + pos, sizeof(req_buf) - pos,
                            "Cookie: %s\r\n", req->cookie_hdr);
  if (req->content_type && req->content_type[0] &&
      pos + strlen(req->content_type) + 24u < sizeof(req_buf))
    pos += (size_t)snprintf(req_buf + pos, sizeof(req_buf) - pos,
                            "Content-Type: %s\r\n", req->content_type);
  if (req->headers_raw && req->headers_raw[0] &&
      pos + strlen(req->headers_raw) + 8u < sizeof(req_buf)) {
    size_t hl = strlen(req->headers_raw);
    memcpy(req_buf + pos, req->headers_raw, hl);
    pos += hl;
    if (hl < 2u || req->headers_raw[hl - 2u] != '\r' ||
        req->headers_raw[hl - 1u] != '\n') {
      req_buf[pos++] = '\r';
      req_buf[pos++] = '\n';
    }
  }
  if (req->body && req->body_len > 0u) {
    pos += (size_t)snprintf(req_buf + pos, sizeof(req_buf) - pos,
                            "Content-Length: %zu\r\n", req->body_len);
  }
  if (pos + 3u >= sizeof(req_buf)) return -1;
  req_buf[pos++] = '\r';
  req_buf[pos++] = '\n';

  if (io_write_all(fd, ssl, req_buf, pos) != 0) return -1;
  if (req->body && req->body_len > 0u &&
      io_write_all(fd, ssl, req->body, req->body_len) != 0)
    return -1;

  for (;;) {
    ssize_t n = io_read(fd, ssl, tmp, sizeof(tmp), deadline_ms, req, &aborted);
    if (aborted) {
      resp->aborted = 1;
      free(wire);
      return -2;
    }
    if (n < 0) break;
    if (n == 0) break;
    if (buf_append(&wire, &wire_len, &wire_cap, tmp, (size_t)n,
                   max_body + 65536u) != 0) {
      free(wire);
      return -1;
    }
    if (!found_hdr && wire_len >= 4u) {
      size_t k;
      for (k = 0u; k + 3u < wire_len; ++k) {
        if (wire[k] == '\r' && wire[k + 1u] == '\n' &&
            wire[k + 2u] == '\r' && wire[k + 3u] == '\n') {
          hdr_end = k + 4u;
          found_hdr = 1;
          break;
        }
      }
      if (found_hdr) {
        size_t p = 0u, hcap = 0u;
        const char *hs = (const char *)wire;
        /* Parse status line */
        const char *nl = (const char *)memchr(hs, '\n', hdr_end);
        if (nl) {
          const char *sp = (const char *)memchr(hs, ' ', (size_t)(nl - hs));
          if (sp) resp->status_code = atoi(sp + 1);
          p = (size_t)(nl - hs) + 1u;
        }
        while (p < hdr_end) {
          const char *le = (const char *)memchr(hs + p, '\n', hdr_end - p);
          size_t ll = le ? (size_t)(le - (hs + p)) : (hdr_end - p);
          const char *col;
          if (ll > 0u && hs[p + ll - 1u] == '\r') ll--;
          if (ll == 0u) break;
          col = (const char *)memchr(hs + p, ':', ll);
          if (col) {
            size_t nlen = (size_t)(col - (hs + p));
            const char *vp = col + 1;
            size_t vlen = ll - nlen - 1u;
            while (vlen > 0u && (*vp == ' ' || *vp == '\t')) { vp++; vlen--; }
            plat_linux_note_header(resp, hs + p, nlen, vp, vlen);
            (void)plat_linux_append_header(&resp->raw_headers,
                                           &resp->raw_headers_len, &hcap,
                                           hs + p, nlen, vp, vlen);
            if (plat_linux_eq_ci_n(hs + p, nlen, "transfer-encoding") &&
                vlen >= 7u) {
              char te[64];
              plat_linux_trim_val(vp, vlen, te, sizeof(te));
              for (size_t q = 0u; te[q]; ++q) te[q] = (char)tolower((unsigned char)te[q]);
              if (strstr(te, "chunked")) is_chunked = 1;
            } else if (plat_linux_eq_ci_n(hs + p, nlen, "content-length")) {
              char cl[32];
              plat_linux_trim_val(vp, vlen, cl, sizeof(cl));
              content_len = atoll(cl);
            }
          }
          p += (le ? (size_t)(le - (hs + p)) + 1u : ll);
        }
        if (strcmp(method, "HEAD") == 0 || resp->status_code == 204 ||
            resp->status_code == 304)
          break;
      }
    }
    if (found_hdr && content_len >= 0 &&
        (size_t)(wire_len - hdr_end) >= (size_t)content_len)
      break;
  }

  resp->http_version_minor = 1;
  if (!found_hdr) {
    free(wire);
    return -1;
  }
  {
    const uint8_t *bp = wire + hdr_end;
    size_t bl = wire_len - hdr_end;
    if (content_len >= 0 && bl > (size_t)content_len) bl = (size_t)content_len;
    if (is_chunked) {
      int rc = decode_chunked(bp, bl, max_body, raw_body, raw_len);
      free(wire);
      return rc;
    }
    if (bl > max_body) bl = max_body;
    *raw_body = (uint8_t *)malloc(bl + 1u);
    if (!*raw_body) { free(wire); return -1; }
    if (bl > 0u) memcpy(*raw_body, bp, bl);
    (*raw_body)[bl] = '\0';
    *raw_len = bl;
    free(wire);
  }
  return 0;
}

int capy_plat_inflate(uint8_t *dst, size_t *dst_len,
                      const uint8_t *src, size_t src_len) {
  uLongf dl;
  int rc;
  if (!dst || !dst_len || !src) return -1;
  dl = (uLongf)*dst_len;
  rc = uncompress(dst, &dl, src, (uLong)src_len);
  if (rc != Z_OK) return -1;
  *dst_len = (size_t)dl;
  return 0;
}

static int decompress_zlib_mode(const uint8_t *src, size_t src_len,
                                size_t max_out, int wbits,
                                uint8_t **out, size_t *out_len) {
  z_stream zs;
  uint8_t *buf = NULL;
  size_t cap = src_len < 4096u ? 8192u : (src_len * 3u);
  int rc;
  *out = NULL;
  *out_len = 0u;
  if (cap > max_out) cap = max_out;
  memset(&zs, 0, sizeof(zs));
  if (inflateInit2(&zs, wbits) != Z_OK) return -1;
  zs.next_in = (Bytef *)(uintptr_t)src;
  zs.avail_in = (uInt)src_len;
  buf = (uint8_t *)malloc(cap + 1u);
  if (!buf) { inflateEnd(&zs); return -1; }
  for (;;) {
    if (zs.total_out >= cap) {
      size_t nc;
      uint8_t *nb;
      if (cap >= max_out) { rc = Z_BUF_ERROR; break; }
      nc = cap * 2u;
      if (nc > max_out) nc = max_out;
      nb = (uint8_t *)realloc(buf, nc + 1u);
      if (!nb) { rc = Z_MEM_ERROR; break; }
      buf = nb;
      cap = nc;
    }
    zs.next_out = buf + zs.total_out;
    zs.avail_out = (uInt)(cap - zs.total_out);
    rc = inflate(&zs, Z_NO_FLUSH);
    if (rc == Z_STREAM_END) break;
    if (rc != Z_OK) break;
  }
  inflateEnd(&zs);
  if (rc != Z_STREAM_END && !(rc == Z_OK && zs.avail_in == 0u)) {
    free(buf);
    return -1;
  }
  buf[zs.total_out] = '\0';
  *out = buf;
  *out_len = (size_t)zs.total_out;
  return 0;
}

int capy_plat_decompress_gzip(const uint8_t *src, size_t src_len,
                              size_t max_out, uint8_t **out, size_t *out_len) {
  return decompress_zlib_mode(src, src_len, max_out, 16 + MAX_WBITS, out, out_len);
}

int capy_plat_decompress_brotli(const uint8_t *src, size_t src_len,
                                size_t max_out, uint8_t **out, size_t *out_len) {
  BrotliDecoderState *st;
  const uint8_t *next_in = src;
  size_t avail_in = src_len, cap = src_len < 4096u ? 8192u : (src_len * 4u);
  size_t used = 0u;
  uint8_t *buf;
  BrotliDecoderResult res;
  *out = NULL;
  *out_len = 0u;
  if (cap > max_out) cap = max_out;
  st = BrotliDecoderCreateInstance(NULL, NULL, NULL);
  if (!st) return -1;
  buf = (uint8_t *)malloc(cap + 1u);
  if (!buf) { BrotliDecoderDestroyInstance(st); return -1; }
  for (;;) {
    uint8_t *next_out = buf + used;
    size_t avail_out = cap - used;
    res = BrotliDecoderDecompressStream(st, &avail_in, &next_in,
                                        &avail_out, &next_out, &used);
    if (res == BROTLI_DECODER_RESULT_SUCCESS) break;
    if (res == BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT) {
      size_t nc;
      uint8_t *nb;
      if (cap >= max_out) { res = BROTLI_DECODER_RESULT_ERROR; break; }
      nc = cap * 2u;
      if (nc > max_out) nc = max_out;
      nb = (uint8_t *)realloc(buf, nc + 1u);
      if (!nb) { res = BROTLI_DECODER_RESULT_ERROR; break; }
      buf = nb;
      cap = nc;
      continue;
    }
    break;
  }
  BrotliDecoderDestroyInstance(st);
  if (res != BROTLI_DECODER_RESULT_SUCCESS) {
    free(buf);
    return -1;
  }
  buf[used] = '\0';
  *out = buf;
  *out_len = used;
  return 0;
}

int capy_plat_sha256(const uint8_t *data, size_t len, uint8_t out[32]) {
  unsigned int dlen = 32u;
  if (!out || (!data && len > 0u)) return -1;
  if (EVP_Digest(data ? data : (const uint8_t *)"", len, out, &dlen,
                 EVP_sha256(), NULL) != 1 || dlen != 32u)
    return -1;
  return 0;
}

static int apply_content_encoding(struct capy_http_response *resp,
                                  uint8_t *raw, size_t raw_len,
                                  size_t max_body) {
  char enc[64];
  size_t i;
  plat_linux_copy_str(enc, sizeof(enc), resp->content_encoding);
  for (i = 0u; enc[i]; ++i) enc[i] = (char)tolower((unsigned char)enc[i]);
  if (raw_len == 0u || !enc[0] || strcmp(enc, "identity") == 0) {
    resp->body = raw;
    resp->body_len = raw_len;
    return 0;
  }
  if (strstr(enc, "br")) {
    uint8_t *dec = NULL;
    size_t dlen = 0u;
    if (capy_plat_decompress_brotli(raw, raw_len, max_body, &dec, &dlen) == 0) {
      free(raw);
      resp->body = dec;
      resp->body_len = dlen;
      return 0;
    }
  } else if (strstr(enc, "gzip")) {
    uint8_t *dec = NULL;
    size_t dlen = 0u;
    if (capy_plat_decompress_gzip(raw, raw_len, max_body, &dec, &dlen) == 0) {
      free(raw);
      resp->body = dec;
      resp->body_len = dlen;
      return 0;
    }
  } else if (strstr(enc, "deflate")) {
    uint8_t *dec = NULL;
    size_t dlen = 0u;
    if (decompress_zlib_mode(raw, raw_len, max_body, MAX_WBITS, &dec, &dlen) == 0 ||
        decompress_zlib_mode(raw, raw_len, max_body, -MAX_WBITS, &dec, &dlen) == 0) {
      free(raw);
      resp->body = dec;
      resp->body_len = dlen;
      return 0;
    }
  }
  resp->body = raw;
  resp->body_len = raw_len;
  return 0;
}

static int fetch_once(struct capy_platform *plat, const char *url_str,
                      const struct capy_http_request *req,
                      struct capy_http_response *resp) {
  struct capy_url u;
  int is_https, fd = -1, rc = -1;
  SSL *ssl = NULL;
  uint32_t port, tmo = req->timeout_ms ? req->timeout_ms : NET_DEFAULT_TIMEOUT_MS;
  uint64_t deadline = capy_plat_now_ms() + tmo;
  char path_q[4200], authority[320];
  uint8_t *raw = NULL;
  size_t raw_len = 0u;
  size_t max_body = req->max_body_bytes ? req->max_body_bytes : NET_DEFAULT_MAX_BODY;

  if (capy_url_parse(url_str, NULL, &u, NULL) != CAPY_URL_OK) {
    resp->error_code = -1;
    plat_linux_copy_str(resp->error_msg, sizeof(resp->error_msg), "invalid URL");
    return -1;
  }
  is_https = (strcmp(u.scheme, "https") == 0);
  if (!is_https && strcmp(u.scheme, "http") != 0) {
    resp->error_code = -2;
    plat_linux_copy_str(resp->error_msg, sizeof(resp->error_msg), "unsupported scheme");
    return -1;
  }
  port = u.port ? u.port : (is_https ? 443u : 80u);
  if (u.has_query) snprintf(path_q, sizeof(path_q), "%s?%s", u.path[0] ? u.path : "/", u.query);
  else snprintf(path_q, sizeof(path_q), "%s", u.path[0] ? u.path : "/");
  if ((is_https && port != 443u) || (!is_https && port != 80u))
    snprintf(authority, sizeof(authority), "%s:%u", u.host, (unsigned)port);
  else
    plat_linux_copy_str(authority, sizeof(authority), u.host);
  plat_linux_copy_str(resp->final_url, sizeof(resp->final_url), url_str);

  fd = connect_tcp(u.host, port, deadline);
  if (fd < 0) {
    resp->error_code = -3;
    plat_linux_copy_str(resp->error_msg, sizeof(resp->error_msg), "connection failed");
    return -1;
  }
  set_sock_timeout(fd, 5000u);

  if (is_https) {
    if (ensure_ssl_ctx(plat) != 0) {
      close(fd);
      resp->error_code = -4;
      plat_linux_copy_str(resp->error_msg, sizeof(resp->error_msg), "TLS init failed");
      return -1;
    }
    ssl = SSL_new(plat->ssl_ctx);
    if (!ssl) { close(fd); return -1; }
    SSL_set_fd(ssl, fd);
    (void)SSL_set_tlsext_host_name(ssl, u.host);
    (void)SSL_set1_host(ssl, u.host);
    if (SSL_connect(ssl) != 1) {
      long vr = SSL_get_verify_result(ssl);
      resp->error_code = -5;
      if (vr != X509_V_OK)
        snprintf(resp->error_msg, sizeof(resp->error_msg),
                 "TLS cert verify failed: %s", X509_verify_cert_error_string(vr));
      else
        plat_linux_copy_str(resp->error_msg, sizeof(resp->error_msg),
                            "TLS handshake failed");
      SSL_free(ssl);
      close(fd);
      return -1;
    }
    plat_linux_ssl_info(ssl, resp);
    if (strcmp(resp->alpn_proto, "h2") == 0) {
      rc = plat_linux_h2_exchange(ssl, "https", authority, path_q, req, resp,
                                  &raw, &raw_len, deadline);
    } else {
      rc = http1_exchange(fd, ssl, u.host, port, 1, path_q, req, resp,
                          &raw, &raw_len, deadline);
    }
    SSL_shutdown(ssl);
    SSL_free(ssl);
  } else {
    rc = http1_exchange(fd, NULL, u.host, port, 0, path_q, req, resp,
                        &raw, &raw_len, deadline);
  }
  close(fd);
  if (rc != 0) {
    free(raw);
    if (resp->aborted) return -2;
    if (!resp->error_msg[0])
      plat_linux_copy_str(resp->error_msg, sizeof(resp->error_msg), "HTTP exchange failed");
    resp->error_code = rc;
    return -1;
  }
  return apply_content_encoding(resp, raw, raw_len, max_body);
}

int capy_plat_http_fetch(struct capy_platform *plat,
                         const struct capy_http_request *req,
                         struct capy_http_response *resp) {
  char cur_url[CAPY_URL_MAX_LEN + 1u];
  int max_r, r;
  if (!plat || !req || !req->url || !resp) return -1;
  memset(resp, 0, sizeof(*resp));
  plat_linux_copy_str(cur_url, sizeof(cur_url), req->url);
  max_r = req->max_redirects > 0 ? req->max_redirects : NET_DEFAULT_MAX_REDIRECTS;
  for (r = 0; r <= max_r; ++r) {
    int rc;
    struct capy_http_request step_req = *req;
    if (r > 0) {
      capy_plat_http_response_free(resp);
      memset(resp, 0, sizeof(*resp));
      resp->redirect_count = r;
    }
    rc = fetch_once(plat, cur_url, &step_req, resp);
    if (rc != 0) return rc;
    if (req->follow_redirects && resp->location[0] &&
        (resp->status_code == 301 || resp->status_code == 302 ||
         resp->status_code == 303 || resp->status_code == 307 ||
         resp->status_code == 308)) {
      struct capy_url next_u;
      if (capy_url_parse(resp->location, cur_url, &next_u, NULL) != CAPY_URL_OK)
        return 0;
      if (capy_url_serialize(&next_u, cur_url, sizeof(cur_url)) <= 0)
        return 0;
      continue;
    }
    return 0;
  }
  return 0;
}

void capy_plat_http_response_free(struct capy_http_response *resp) {
  if (!resp) return;
  free(resp->raw_headers);
  free(resp->body);
  resp->raw_headers = NULL;
  resp->raw_headers_len = 0u;
  resp->body = NULL;
  resp->body_len = 0u;
}
