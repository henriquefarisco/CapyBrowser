/*
 * Windows PAL network backend (WinHTTP + Schannel TLS 1.3 + HTTP/2 +
 * automatic gzip/deflate decompression + BCrypt SHA-256).
 * Guarded by _WIN32; compile-untested on Linux host.
 */
#include "capy_platform.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

static int w_has_crlf(const char *s) {
  if (!s) return 0;
  for (; *s; ++s) {
    if (*s == '\r' || *s == '\n') return 1;
  }
  return 0;
}

static void w_add_hdr(HINTERNET hr, const char *name, const char *val) {
  char line[2048];
  WCHAR wline[2048];
  if (!name || !val || !val[0] || w_has_crlf(name) || w_has_crlf(val)) return;
  snprintf(line, sizeof(line), "%s: %s\r\n", name, val);
  MultiByteToWideChar(CP_UTF8, 0, line, -1, wline, 2048);
  WinHttpAddRequestHeaders(hr, wline, (DWORD)-1L,
                           WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
}

static void w_add_raw_headers(HINTERNET hr, const char *raw) {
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
          w_add_hdr(hr, n, v);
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
  URL_COMPONENTSW uc;
  WCHAR wurl[2049], whost[256], wpath[2049], wmeth[16];
  HINTERNET hs = NULL, hc = NULL, hr = NULL;
  DWORD decomp = WINHTTP_DECOMPRESSION_FLAG_ALL;
  DWORD proto = WINHTTP_PROTOCOL_FLAG_HTTP2;
  DWORD status = 0, sz = sizeof(status), avail = 0, rd = 0;
  uint8_t *buf = NULL;
  size_t blen = 0u, bcap = 0u;
  (void)plat;
  if (!req || !req->url || !resp) return -1;
  memset(resp, 0, sizeof(*resp));
  MultiByteToWideChar(CP_UTF8, 0, req->url, -1, wurl, 2049);
  MultiByteToWideChar(CP_UTF8, 0, req->method ? req->method : "GET", -1, wmeth, 16);
  memset(&uc, 0, sizeof(uc));
  uc.dwStructSize = sizeof(uc);
  uc.lpszHostName = whost; uc.dwHostNameLength = 256;
  uc.lpszUrlPath = wpath; uc.dwUrlPathLength = 2049;
  if (!WinHttpCrackUrl(wurl, 0, 0, &uc)) {
    resp->error_code = -1;
    strcpy(resp->error_msg, "invalid URL");
    return -1;
  }
  hs = WinHttpOpen(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) CapyBrowser/0.8.2",
                   WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                   WINHTTP_NO_PROXY_BYPASS, 0);
  if (!hs) return -1;
  WinHttpSetOption(hs, WINHTTP_OPTION_DECOMPRESSION, &decomp, sizeof(decomp));
  WinHttpSetOption(hs, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &proto, sizeof(proto));
  hc = WinHttpConnect(hs, whost, uc.nPort, 0);
  if (!hc) { WinHttpCloseHandle(hs); return -1; }
  hr = WinHttpOpenRequest(hc, wmeth, wpath, NULL, WINHTTP_NO_REFERER,
                          WINHTTP_DEFAULT_ACCEPT_TYPES,
                          (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0);
  if (!hr) { WinHttpCloseHandle(hc); WinHttpCloseHandle(hs); return -1; }
  if (req->user_agent && req->user_agent[0]) w_add_hdr(hr, "User-Agent", req->user_agent);
  if (req->referer && req->referer[0]) w_add_hdr(hr, "Referer", req->referer);
  if (req->content_type && req->content_type[0]) w_add_hdr(hr, "Content-Type", req->content_type);
  if (!req->ephemeral && req->cookie_hdr && req->cookie_hdr[0]) w_add_hdr(hr, "Cookie", req->cookie_hdr);
  if (req->headers_raw && req->headers_raw[0]) w_add_raw_headers(hr, req->headers_raw);
  if (!WinHttpSendRequest(hr, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                          (LPVOID)req->body, (DWORD)req->body_len,
                          (DWORD)req->body_len, 0) ||
      !WinHttpReceiveResponse(hr, NULL)) {
    resp->error_code = -2;
    strcpy(resp->error_msg, "WinHTTP request failed");
    WinHttpCloseHandle(hr); WinHttpCloseHandle(hc); WinHttpCloseHandle(hs);
    return -1;
  }
  WinHttpQueryHeaders(hr, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                      WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz,
                      WINHTTP_NO_HEADER_INDEX);
  resp->status_code = (int)status;
  resp->tls_used = (uc.nScheme == INTERNET_SCHEME_HTTPS);
  resp->cert_verified = resp->tls_used;
  strncpy(resp->final_url, req->url, sizeof(resp->final_url) - 1u);
  resp->final_url[sizeof(resp->final_url) - 1u] = '\0';
  while (WinHttpQueryDataAvailable(hr, &avail) && avail > 0) {
    if (req->is_aborted && req->is_aborted(req->abort_ctx)) {
      resp->aborted = 1;
      free(buf);
      WinHttpCloseHandle(hr); WinHttpCloseHandle(hc); WinHttpCloseHandle(hs);
      return -2;
    }
    if (blen + avail + 1u > bcap) {
      size_t nc = bcap ? bcap * 2u : 16384u;
      uint8_t *nb;
      while (nc < blen + avail + 1u) nc *= 2u;
      nb = (uint8_t *)realloc(buf, nc);
      if (!nb) break;
      buf = nb; bcap = nc;
    }
    if (!WinHttpReadData(hr, buf + blen, avail, &rd) || rd == 0) break;
    blen += rd;
    buf[blen] = '\0';
  }
  resp->body = buf;
  resp->body_len = blen;
  WinHttpCloseHandle(hr); WinHttpCloseHandle(hc); WinHttpCloseHandle(hs);
  return 0;
}

void capy_plat_http_response_free(struct capy_http_response *resp) {
  if (!resp) return;
  free(resp->raw_headers); free(resp->body);
  resp->raw_headers = NULL; resp->body = NULL;
  resp->raw_headers_len = 0u; resp->body_len = 0u;
}

int capy_plat_sha256(const uint8_t *data, size_t len, uint8_t out[32]) {
  BCRYPT_ALG_HANDLE alg = NULL;
  BCRYPT_HASH_HANDLE hh = NULL;
  NTSTATUS st;
  if (!out || (!data && len > 0u)) return -1;
  st = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0);
  if (st != 0) return -1;
  st = BCryptCreateHash(alg, &hh, NULL, 0, NULL, 0, 0);
  if (st == 0) {
    st = BCryptHashData(hh, (PUCHAR)(uintptr_t)(data ? data : (const uint8_t *)""), (ULONG)len, 0);
    if (st == 0) st = BCryptFinishHash(hh, out, 32, 0);
    BCryptDestroyHash(hh);
  }
  BCryptCloseAlgorithmProvider(alg, 0);
  return st == 0 ? 0 : -1;
}

#ifdef CAPY_HAVE_ZLIB
#include <zlib.h>
int capy_plat_inflate(uint8_t *dst, size_t *dst_len,
                      const uint8_t *src, size_t src_len) {
  uLongf dl;
  if (!dst || !dst_len || !src) return -1;
  dl = (uLongf)*dst_len;
  if (uncompress(dst, &dl, src, (uLong)src_len) != Z_OK) return -1;
  *dst_len = (size_t)dl;
  return 0;
}
int capy_plat_decompress_gzip(const uint8_t *s, size_t sl, size_t m, uint8_t **o, size_t *ol) {
  z_stream zs;
  uint8_t *buf;
  size_t cap = m ? m : (sl * 4u + 1024u);
  if (!s || !o || !ol) return -1;
  if (cap > 64u * 1024u * 1024u) cap = 64u * 1024u * 1024u;
  buf = (uint8_t *)malloc(cap);
  if (!buf) return -1;
  memset(&zs, 0, sizeof(zs));
  zs.next_in = (Bytef *)(uintptr_t)s; zs.avail_in = (uInt)sl;
  zs.next_out = buf; zs.avail_out = (uInt)cap;
  if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) { free(buf); return -1; }
  {
    int rc = inflate(&zs, Z_FINISH);
    inflateEnd(&zs);
    if (rc != Z_STREAM_END) { free(buf); return -1; }
  }
  *o = buf; *ol = zs.total_out;
  return 0;
}
#else
int capy_plat_inflate(uint8_t *dst, size_t *dst_len,
                      const uint8_t *src, size_t src_len) {
  (void)dst; (void)dst_len; (void)src; (void)src_len;
  return -1; /* Optional: link zlib on Windows CMake build for PNG decode. */
}
int capy_plat_decompress_gzip(const uint8_t *s, size_t sl, size_t m, uint8_t **o, size_t *ol) {
  (void)s; (void)sl; (void)m; (void)o; (void)ol;
  return -1; /* HTTP gzip/deflate handled by WINHTTP_OPTION_DECOMPRESSION. */
}
#endif
int capy_plat_decompress_brotli(const uint8_t *s, size_t sl, size_t m, uint8_t **o, size_t *ol) {
  (void)s; (void)sl; (void)m; (void)o; (void)ol; return -1;
}

int capy_plat_download_dir(char *out, size_t cap) {
  PWSTR wp = NULL;
  if (!out || cap == 0u) return -1;
  if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_Downloads, 0, NULL, &wp)) && wp) {
    WideCharToMultiByte(CP_UTF8, 0, wp, -1, out, (int)cap, NULL, NULL);
    out[cap - 1u] = '\0';
    CoTaskMemFree(wp);
    return 0;
  }
  strncpy(out, ".", cap - 1u);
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
    if (c < 0x20u || c == 0x7Fu || c == ':') continue;
    safe[o++] = (char)c;
  }
  safe[o] = '\0';
  if (o == 0u || strcmp(safe, ".") == 0 || strcmp(safe, "..") == 0)
    snprintf(safe, sizeof(safe), "download");
  snprintf(full, sizeof(full), "%s\\%s", dir, safe);
  fp = fopen(full, "wb");
  if (!fp) return -1;
  if (len > 0u && fwrite(data, 1u, len, fp) != len) { fclose(fp); return -1; }
  if (fclose(fp) != 0) return -1;
  if (out_path && out_cap > 0u) snprintf(out_path, out_cap, "%s", full);
  return 0;
}

#endif /* _WIN32 */
