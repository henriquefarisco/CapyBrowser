/*
 * CapyBrowser desktop image cache, data: URI decoder, canvas lookup, and
 * HTML/CSS subresource image prefetcher (<img>, <video poster>, CSS
 * background-image: url(...)).
 */
#define _POSIX_C_SOURCE 200809L

#include "capybrowser_app.h"
#include "capybrowser_render.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define RT_MAX_IMG_BYTES (4u * 1024u * 1024u)

static void media_copy(char *dst, size_t cap, const char *src) {
  size_t i = 0u;
  if (!dst || cap == 0u) return;
  if (!src) { dst[0] = '\0'; return; }
  while (src[i] && i + 1u < cap) { dst[i] = src[i]; i++; }
  dst[i] = '\0';
}

static int media_eq_ci(const char *a, const char *b) {
  size_t i = 0u;
  if (!a || !b) return 0;
  while (a[i] && b[i]) {
    if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
    i++;
  }
  return a[i] == b[i];
}

static int b64_val(unsigned char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

static uint8_t *decode_data_uri(const char *uri, size_t *out_len) {
  const char *comma = strchr(uri, ',');
  size_t plen;
  if (!comma) return NULL;
  plen = strlen(comma + 1);
  if (strstr(uri, ";base64")) {
    uint8_t *buf = (uint8_t *)malloc(plen + 1u);
    size_t i = 0u, o = 0u;
    int val = 0, valb = -8;
    if (!buf) return NULL;
    for (i = 0u; i < plen; ++i) {
      unsigned char c = (unsigned char)comma[1 + i];
      int d;
      if (c == '=') break;
      d = b64_val(c);
      if (d < 0) continue;
      val = (val << 6) + d;
      valb += 6;
      if (valb >= 0) {
        buf[o++] = (uint8_t)((val >> valb) & 0xFF);
        valb -= 8;
      }
    }
    buf[o] = '\0';
    *out_len = o;
    return buf;
  }
  {
    uint8_t *buf = (uint8_t *)malloc(plen + 1u);
    if (!buf) return NULL;
    memcpy(buf, comma + 1, plen);
    buf[plen] = '\0';
    *out_len = plen;
    return buf;
  }
}

void capy_rt_free_tab_images(struct capy_tab *tab) {
  size_t i;
  if (!tab) return;
  for (i = 0u; i < tab->image_count; ++i) {
    free(tab->images[i].pixels);
    tab->images[i].pixels = NULL;
    tab->images[i].used = 0;
  }
  tab->image_count = 0u;
}

int capy_rt_resolve_image(void *ctx, const char *url, size_t url_len,
                          const uint32_t **out_px, uint32_t *out_w, uint32_t *out_h) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  size_t i;
  if (!tab || !url || url_len == 0u) return 0;
  for (i = 0u; i < tab->image_count; ++i) {
    const struct capy_img_cache_entry *e = &tab->images[i];
    if (e->used && e->pixels && strlen(e->url) == url_len &&
        memcmp(e->url, url, url_len) == 0) {
      *out_px = e->pixels;
      *out_w = e->width;
      *out_h = e->height;
      return 1;
    }
  }
  return 0;
}

int capy_rt_img_size_lookup(void *ctx, const char *src, size_t src_len,
                            uint32_t *w, uint32_t *h) {
  const uint32_t *px = NULL;
  return capy_rt_resolve_image(ctx, src, src_len, &px, w, h);
}

int capy_rt_resolve_canvas(void *ctx, size_t dom_node,
                           const uint32_t **out_px, uint32_t *out_w, uint32_t *out_h) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  const struct capy_js_canvas *cv;
  if (!tab || !tab->vm) return 0;
  cv = j2_get_canvas(tab->vm, dom_node);
  if (!cv || !cv->in_use || cv->width == 0u || cv->height == 0u) return 0;
  *out_px = cv->pixels;
  *out_w = cv->width;
  *out_h = cv->height;
  return 1;
}

static void prefetch_one_image(struct capy_app *app, struct capy_tab *tab,
                               const char *raw_url) {
  char resolved[CAPY_APP_URL_MAX];
  size_t i;
  uint32_t *px = NULL, iw = 0u, ih = 0u;
  if (!raw_url || !raw_url[0] || tab->image_count >= CAPY_APP_MAX_IMAGES) return;
  if (strncmp(raw_url, "data:", 5u) == 0) {
    size_t dlen = 0u;
    uint8_t *bytes;
    for (i = 0u; i < tab->image_count; ++i) {
      if (tab->images[i].used && strcmp(tab->images[i].url, raw_url) == 0)
        return;
    }
    bytes = decode_data_uri(raw_url, &dlen);
    if (bytes && dlen > 0u)
      (void)capy_render_decode_image(bytes, dlen, &px, &iw, &ih);
    free(bytes);
    media_copy(resolved, sizeof(resolved), raw_url);
  } else {
    struct capy_http_request req;
    struct capy_http_response resp;
    char ck[512];
    if (capy_rt_resolve_url(tab->url, raw_url, resolved, sizeof(resolved)) != 0)
      return;
    for (i = 0u; i < tab->image_count; ++i) {
      if (tab->images[i].used && strcmp(tab->images[i].url, resolved) == 0)
        return;
    }
    if (app->block_third_party && !capy_rt_same_origin(tab->url, resolved)) {
      tab->blocked_count++;
      return;
    }
    memset(&req, 0, sizeof(req));
    req.method = "GET";
    req.url = resolved;
    req.follow_redirects = 1;
    req.timeout_ms = 6000u;
    req.max_body_bytes = RT_MAX_IMG_BYTES;
    req.ephemeral = tab->is_private;
    capy_rt_cookie_header(app, resolved, ck, sizeof(ck));
    if (!tab->is_private && ck[0]) req.cookie_hdr = ck;
    if (capy_plat_http_fetch(app->plat, &req, &resp) == 0) {
      if (resp.status_code >= 200 && resp.status_code < 300 &&
          resp.body && resp.body_len > 0u) {
        (void)capy_render_decode_image(resp.body, resp.body_len, &px, &iw, &ih);
      }
      capy_plat_http_response_free(&resp);
    }
  }
  if (px && iw > 0u && ih > 0u && strlen(resolved) < sizeof(tab->images[0].url)) {
    struct capy_img_cache_entry *e = &tab->images[tab->image_count++];
    e->used = 1;
    media_copy(e->url, sizeof(e->url), resolved);
    e->pixels = px;
    e->width = iw;
    e->height = ih;
  } else {
    free(px);
  }
}

void capy_rt_prefetch_images(struct capy_app *app, struct capy_tab *tab) {
  size_t i;
  if (!tab || !tab->dom) return;
  for (i = 0u; i < tab->dom->node_count && tab->image_count < CAPY_APP_MAX_IMAGES; ++i) {
    const struct capy_dom_node *nd = &tab->dom->nodes[i];
    size_t off = 0u, len = 0u;
    if (nd->type != CAPY_DOM_ELEMENT || capy_dom_in_template(tab->dom, i))
      continue;
    if (media_eq_ci(nd->name, "img") &&
        capy_dom_find_attr(tab->dom, nd, "src", &off, &len) && len > 0u) {
      char url[CAPY_APP_URL_MAX];
      size_t n = len < sizeof(url) - 1u ? len : sizeof(url) - 1u;
      memcpy(url, capy_dom_string(tab->dom, off), n); url[n] = '\0';
      prefetch_one_image(app, tab, url);
    } else if (media_eq_ci(nd->name, "video") &&
               capy_dom_find_attr(tab->dom, nd, "poster", &off, &len) && len > 0u) {
      char url[CAPY_APP_URL_MAX];
      size_t n = len < sizeof(url) - 1u ? len : sizeof(url) - 1u;
      memcpy(url, capy_dom_string(tab->dom, off), n); url[n] = '\0';
      prefetch_one_image(app, tab, url);
    }
  }
  if (tab->styles) {
    for (i = 0u; i < tab->styles->bg_url_count && tab->image_count < CAPY_APP_MAX_IMAGES; ++i) {
      prefetch_one_image(app, tab, tab->styles->bg_urls[i]);
    }
  }
  if (tab->dl) {
    for (i = 0u; i < tab->dl->node_count && tab->image_count < CAPY_APP_MAX_IMAGES; ++i) {
      const struct capy_dl_px_node *dn = &tab->dl->nodes[i];
      if (dn->bg_image_len > 0u && dn->bg_image_off + dn->bg_image_len <= tab->dl->string_len) {
        char u[CAPY_APP_URL_MAX];
        size_t n = dn->bg_image_len < sizeof(u) - 1u ? dn->bg_image_len : sizeof(u) - 1u;
        memcpy(u, tab->dl->strings + dn->bg_image_off, n); u[n] = '\0';
        prefetch_one_image(app, tab, u);
      }
    }
  }
}
