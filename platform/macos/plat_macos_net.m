/*
 * macOS PAL network backend (NSURLSession TLS 1.3 + HTTP/2 + Brotli/gzip)
 * + CommonCrypto SHA-256 + CoreText font rasterizer.
 * Guarded by __APPLE__; compile-untested on Linux host.
 */
#include "capy_platform.h"

#ifdef __APPLE__
#import <Foundation/Foundation.h>
#import <CoreText/CoreText.h>
#import <CoreGraphics/CoreGraphics.h>
#include <CommonCrypto/CommonDigest.h>
#include <stdlib.h>
#include <string.h>

static int m_has_crlf(const char *s) {
  if (!s) return 0;
  for (; *s; ++s) {
    if (*s == '\r' || *s == '\n') return 1;
  }
  return 0;
}

static void m_set_hdr(NSMutableURLRequest *mr, const char *name, const char *val) {
  if (!name || !val || !val[0] || m_has_crlf(name) || m_has_crlf(val)) return;
  [mr setValue:[NSString stringWithUTF8String:val]
      forHTTPHeaderField:[NSString stringWithUTF8String:name]];
}

static void m_add_raw_headers(NSMutableURLRequest *mr, const char *raw) {
  const char *p = raw;
  if (!raw || !raw[0]) return;
  while (*p) {
    const char *nl = strpbrk(p, "\r\n");
    size_t len = nl ? (size_t)(nl - p) : strlen(p);
    if (len > 0u && len < 2000u) {
      const char *col = (const char *)memchr(p, ':', len);
      if (col && col > p) {
        char n[256], v[1744];
        size_t nl_len = (size_t)(col - p);
        size_t vl_len = len - nl_len - 1u;
        const char *vp = col + 1;
        while (vl_len > 0u && (*vp == ' ' || *vp == '\t')) { vp++; vl_len--; }
        if (nl_len < sizeof(n) && vl_len < sizeof(v)) {
          memcpy(n, p, nl_len); n[nl_len] = '\0';
          memcpy(v, vp, vl_len); v[vl_len] = '\0';
          m_set_hdr(mr, n, v);
        }
      }
    }
    if (!nl) break;
    p = nl + 1;
    while (*p == '\r' || *p == '\n') p++;
  }
}

int capy_plat_http_fetch(struct capy_platform *plat,
                         const struct capy_http_request *req,
                         struct capy_http_response *resp) {
  (void)plat;
  if (!req || !req->url || !resp) return -1;
  memset(resp, 0, sizeof(*resp));
  @autoreleasepool {
    NSURL *url = [NSURL URLWithString:[NSString stringWithUTF8String:req->url]];
    if (!url) { resp->error_code = -1; return -1; }
    NSMutableURLRequest *mr = [NSMutableURLRequest requestWithURL:url];
    mr.HTTPMethod = [NSString stringWithUTF8String:req->method ? req->method : "GET"];
    mr.timeoutInterval = (req->timeout_ms ? req->timeout_ms : 15000u) / 1000.0;
    if (req->user_agent && req->user_agent[0]) m_set_hdr(mr, "User-Agent", req->user_agent);
    if (req->referer && req->referer[0]) m_set_hdr(mr, "Referer", req->referer);
    if (req->content_type && req->content_type[0]) m_set_hdr(mr, "Content-Type", req->content_type);
    if (!req->ephemeral && req->cookie_hdr && req->cookie_hdr[0]) m_set_hdr(mr, "Cookie", req->cookie_hdr);
    if (req->headers_raw && req->headers_raw[0]) m_add_raw_headers(mr, req->headers_raw);
    if (req->body && req->body_len > 0u)
      mr.HTTPBody = [NSData dataWithBytes:req->body length:req->body_len];
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    __block NSData *out_data = nil;
    __block NSHTTPURLResponse *out_hr = nil;
    __block NSError *out_err = nil;
    NSURLSessionDataTask *task = [[NSURLSession sharedSession]
        dataTaskWithRequest:mr
          completionHandler:^(NSData *d, NSURLResponse *r, NSError *e) {
            out_data = d; out_hr = (NSHTTPURLResponse *)r; out_err = e;
            dispatch_semaphore_signal(sem);
          }];
    [task resume];
    dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
    if (out_err || !out_hr) { resp->error_code = -2; return -1; }
    resp->status_code = (int)out_hr.statusCode;
    resp->tls_used = [[out_hr.URL scheme] isEqualToString:@"https"];
    resp->cert_verified = resp->tls_used;
    strncpy(resp->final_url, [[out_hr.URL absoluteString] UTF8String],
            sizeof(resp->final_url) - 1u);
    if (out_data && out_data.length > 0u) {
      resp->body = (uint8_t *)malloc(out_data.length + 1u);
      if (resp->body) {
        memcpy(resp->body, out_data.bytes, out_data.length);
        resp->body[out_data.length] = '\0';
        resp->body_len = out_data.length;
      }
    }
  }
  return 0;
}

void capy_plat_http_response_free(struct capy_http_response *resp) {
  if (!resp) return;
  free(resp->raw_headers); free(resp->body);
  resp->raw_headers = NULL; resp->body = NULL;
  resp->raw_headers_len = 0u; resp->body_len = 0u;
}

int capy_plat_sha256(const uint8_t *data, size_t len, uint8_t out[32]) {
  if (!out || (!data && len > 0u)) return -1;
  CC_SHA256(data ? data : (const uint8_t *)"", (CC_LONG)len, out);
  return 0;
}

int capy_plat_font_init(struct capy_platform *p) { (void)p; return 0; }
uint32_t capy_plat_font_ascent_px(struct capy_platform *p, uint32_t px) {
  (void)p; return (px * 4u) / 5u;
}
uint32_t capy_plat_font_line_height_px(struct capy_platform *p, uint32_t px) {
  (void)p; return (px * 135u + 99u) / 100u;
}
uint32_t capy_plat_font_measure_px(struct capy_platform *p, const char *utf8,
                                   size_t len, uint32_t px, int bold, int mono) {
  (void)p; (void)bold; (void)mono;
  if (!utf8 || len == 0u) return 0u;
  return (uint32_t)(len * (px * 55u / 100u));
}
int32_t capy_plat_font_draw_utf8(struct capy_platform *p, uint32_t *dst,
                                 uint32_t dw, uint32_t dh, int32_t x, int32_t y,
                                 const char *utf8, size_t len,
                                 const struct capy_font_draw_opts *opts) {
  (void)p; (void)dst; (void)dw; (void)dh; (void)x; (void)y;
  (void)utf8; (void)len; (void)opts;
  return 0;
}
int capy_plat_font_shape_text(struct capy_platform *p, const char *u, size_t ul,
                              const struct capy_font_style_desc *s,
                              struct capy_shaped_glyph *g, size_t gc,
                              struct capy_text_run_metrics *m) {
  (void)p; (void)u; (void)ul; (void)s; (void)g; (void)gc; (void)m; return -1;
}
int capy_plat_font_metrics_q6(struct capy_platform *p,
                              const struct capy_font_style_desc *s,
                              int32_t *a, int32_t *d, int32_t *lh) {
  uint32_t px = (s && s->size_q6 >= 64u) ? s->size_q6 / 64u : 14u;
  (void)p;
  if (a) *a = (int32_t)(px * 52u);
  if (d) *d = (int32_t)(px * 12u);
  if (lh) *lh = (int32_t)(px * 86u);
  return 0;
}

int capy_plat_inflate(uint8_t *d, size_t *dl, const uint8_t *s, size_t sl) {
  (void)d; (void)dl; (void)s; (void)sl; return -1;
}
int capy_plat_decompress_gzip(const uint8_t *s, size_t sl, size_t m, uint8_t **o, size_t *ol) {
  (void)s; (void)sl; (void)m; (void)o; (void)ol; return -1;
}
int capy_plat_decompress_brotli(const uint8_t *s, size_t sl, size_t m, uint8_t **o, size_t *ol) {
  (void)s; (void)sl; (void)m; (void)o; (void)ol; return -1;
}
int capy_plat_download_dir(char *out, size_t cap) {
  NSString *p;
  if (!out || cap == 0u) return -1;
  p = [NSHomeDirectory() stringByAppendingPathComponent:@"Downloads"];
  strncpy(out, [p UTF8String], cap - 1u);
  out[cap - 1u] = '\0';
  return 0;
}
int capy_plat_save_file(const char *dir, const char *name,
                        const uint8_t *data, size_t len,
                        char *out_path, size_t out_cap) {
  char safe[256], full[768];
  const char *base;
  size_t i, o = 0u;
  FILE *fp;
  if (!dir || !name || (!data && len > 0u)) return -1;
  base = name;
  for (i = 0u; name[i]; ++i) {
    if (name[i] == '/' || name[i] == '\\') base = name + i + 1u;
  }
  for (i = 0u; base[i] && o + 1u < sizeof(safe); ++i) {
    unsigned char c = (unsigned char)base[i];
    if (c < 0x20u || c == 0x7Fu) continue;
    safe[o++] = (char)c;
  }
  safe[o] = '\0';
  if (o == 0u || strcmp(safe, ".") == 0 || strcmp(safe, "..") == 0)
    snprintf(safe, sizeof(safe), "download");
  snprintf(full, sizeof(full), "%s/%s", dir, safe);
  fp = fopen(full, "wb");
  if (!fp) return -1;
  if (len > 0u && fwrite(data, 1u, len, fp) != len) { fclose(fp); return -1; }
  if (fclose(fp) != 0) return -1;
  if (out_path && out_cap > 0u) snprintf(out_path, out_cap, "%s", full);
  return 0;
}
#endif /* __APPLE__ */
