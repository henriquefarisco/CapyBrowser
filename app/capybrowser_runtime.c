/*
 * CapyBrowser desktop runtime bridge: connects CapyBrowser/src/ (HTML5, CSS3,
 * layout_px, CapyJS 2.0, ES modules, Workers, Web Crypto SHA-256, forms) and
 * CapyCodecs image decoding to the PAL network/font/storage hooks.
 */
#define _POSIX_C_SOURCE 200809L

#include "capybrowser_app.h"
#include "capybrowser_devtools.h"
#include "capybrowser_render.h"
#include "capybrowser_video.h"
#include "capy_js2_mod_run.h"
#include "session.h"
#include "url_parse.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RT_SCRIPT_MAX_STEPS 1500000u
#define RT_START_BUDGET_MS 3000u
#define RT_MAX_EXT_CSS_BYTES (1024u * 1024u)
#define RT_MAX_EXT_JS_BYTES (2u * 1024u * 1024u)

static void rt_copy(char *dst, size_t cap, const char *src) {
  size_t i = 0u;
  if (!dst || cap == 0u) return;
  if (!src) { dst[0] = '\0'; return; }
  while (src[i] && i + 1u < cap) { dst[i] = src[i]; i++; }
  dst[i] = '\0';
}

static int rt_eq_ci_n(const char *a, size_t n, const char *lit) {
  size_t i;
  for (i = 0u; i < n; ++i) {
    if (!lit[i] || tolower((unsigned char)a[i]) != tolower((unsigned char)lit[i]))
      return 0;
  }
  return lit[n] == '\0';
}

static int rt_eq_ci(const char *a, const char *b) {
  size_t i = 0u;
  if (!a || !b) return 0;
  while (a[i] && b[i]) {
    if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
    i++;
  }
  return a[i] == b[i];
}

int capy_rt_same_origin(const char *a_url, const char *b_url) {
  struct capy_url a, b;
  struct capy_url_origin oa, ob;
  if (!a_url || !b_url || !a_url[0] || !b_url[0]) return 0;
  if (capy_url_parse(a_url, NULL, &a, NULL) != CAPY_URL_OK) return 0;
  if (capy_url_parse(b_url, NULL, &b, NULL) != CAPY_URL_OK) return 0;
  if (capy_url_origin(&a, &oa) != CAPY_URL_OK) return 0;
  if (capy_url_origin(&b, &ob) != CAPY_URL_OK) return 0;
  return capy_url_origin_equal(&oa, &ob);
}

static void rt_extract_origin(const char *url, char *out, size_t cap) {
  struct capy_url u;
  out[0] = '\0';
  if (!url || cap == 0u) return;
  if (capy_url_parse(url, NULL, &u, NULL) == CAPY_URL_OK) {
    if ((strcmp(u.scheme, "https") == 0 && u.port != 443u && u.port != 0u) ||
        (strcmp(u.scheme, "http") == 0 && u.port != 80u && u.port != 0u)) {
      snprintf(out, cap, "%s://%s:%u", u.scheme, u.host, (unsigned)u.port);
    } else {
      snprintf(out, cap, "%s://%s", u.scheme, u.host);
    }
  }
}

int capy_rt_resolve_url(const char *base, const char *ref, char *out, size_t cap) {
  struct capy_url u;
  if (!ref || !ref[0]) return -1;
  if (capy_url_parse(ref, (base && base[0]) ? base : NULL, &u, NULL) != CAPY_URL_OK)
    return -1;
  return (capy_url_serialize(&u, out, cap) > 0) ? 0 : -1;
}

/* ---- Cookie Jar (RFC 6265 subset) --------------------------------------- */

void capy_rt_cookie_header(const struct capy_app *app, const char *url,
                           char *out, size_t cap) {
  struct capy_url u;
  size_t pos = 0u, i;
  int is_https;
  if (!out || cap == 0u) return;
  out[0] = '\0';
  if (!app || !url) return;
  if (capy_url_parse(url, NULL, &u, NULL) != CAPY_URL_OK) return;
  is_https = (strcmp(u.scheme, "https") == 0);
  for (i = 0u; i < CAPY_APP_MAX_COOKIES; ++i) {
    const struct capy_cookie *c = &app->cookies[i];
    size_t dl, hl;
    if (!c->used) continue;
    if (c->secure && !is_https) continue;
    dl = strlen(c->domain);
    hl = strlen(u.host);
    if (hl < dl) continue;
    if (strcmp(u.host, c->domain) != 0 &&
        !(hl > dl && u.host[hl - dl - 1u] == '.' &&
          strcmp(u.host + (hl - dl), c->domain) == 0))
      continue;
    if (pos > 0u && pos + 2u < cap) { out[pos++] = ';'; out[pos++] = ' '; }
    pos += (size_t)snprintf(out + pos, cap - pos, "%s=%s", c->name, c->value);
    if (pos + 2u >= cap) break;
  }
}

void capy_rt_store_set_cookies(struct capy_app *app, const char *url,
                               const char *raw_headers, int ephemeral) {
  struct capy_url u;
  const char *p = raw_headers;
  if (!app || !url || !raw_headers || ephemeral) return;
  if (capy_url_parse(url, NULL, &u, NULL) != CAPY_URL_OK) return;
  while (*p) {
    const char *nl = strchr(p, '\n');
    size_t ll = nl ? (size_t)(nl - p) : strlen(p);
    if (ll > 0u && p[ll - 1u] == '\r') ll--;
    if (ll > 11u && rt_eq_ci_n(p, 10u, "set-cookie") && p[10] == ':') {
      const char *vp = p + 11;
      size_t vlen = ll - 11u;
      const char *semi, *eq;
      size_t nv_len, nlen, val_len, i;
      int secure = 0, http_only = 0;
      char name[64], val[256], domain[128];
      while (vlen > 0u && (*vp == ' ' || *vp == '\t')) { vp++; vlen--; }
      semi = (const char *)memchr(vp, ';', vlen);
      nv_len = semi ? (size_t)(semi - vp) : vlen;
      eq = (const char *)memchr(vp, '=', nv_len);
      if (eq) {
        nlen = (size_t)(eq - vp);
        val_len = nv_len - nlen - 1u;
        if (nlen > 0u && nlen < sizeof(name) && val_len < sizeof(val)) {
          memcpy(name, vp, nlen); name[nlen] = '\0';
          memcpy(val, eq + 1, val_len); val[val_len] = '\0';
          rt_copy(domain, sizeof(domain), u.host);
          if (semi) {
            char attrs[512];
            size_t alen = vlen - nv_len;
            if (alen >= sizeof(attrs)) alen = sizeof(attrs) - 1u;
            memcpy(attrs, semi, alen); attrs[alen] = '\0';
            for (i = 0u; i < alen; ++i) attrs[i] = (char)tolower((unsigned char)attrs[i]);
            if (strstr(attrs, "secure")) secure = 1;
            if (strstr(attrs, "httponly")) http_only = 1;
          }
          {
            size_t slot = CAPY_APP_MAX_COOKIES;
            for (i = 0u; i < CAPY_APP_MAX_COOKIES; ++i) {
              if (app->cookies[i].used && strcmp(app->cookies[i].name, name) == 0 &&
                  strcmp(app->cookies[i].domain, domain) == 0) {
                slot = i; break;
              }
              if (!app->cookies[i].used && slot == CAPY_APP_MAX_COOKIES) slot = i;
            }
            if (slot < CAPY_APP_MAX_COOKIES) {
              app->cookies[slot].used = 1;
              rt_copy(app->cookies[slot].name, sizeof(app->cookies[slot].name), name);
              rt_copy(app->cookies[slot].value, sizeof(app->cookies[slot].value), val);
              rt_copy(app->cookies[slot].domain, sizeof(app->cookies[slot].domain), domain);
              rt_copy(app->cookies[slot].path, sizeof(app->cookies[slot].path), "/");
              app->cookies[slot].secure = secure;
              app->cookies[slot].http_only = http_only;
            }
          }
        }
      }
    }
    if (!nl) break;
    p = nl + 1;
  }
}

/* ---- JS 2.0 Hook Implementations ---------------------------------------- */

static void *rt_j2_alloc(void *ctx, size_t sz) { (void)ctx; return malloc(sz); }
static void rt_j2_free(void *ctx, void *p, size_t sz) { (void)ctx; (void)sz; free(p); }

struct wait_tick_pair {
  struct j2_vm *vm;
  int (*is_aborted)(void *);
  void *sig_ctx;
};

static void rt_wait_tick_cb(void *ctx, uint64_t now_ms) {
  struct wait_tick_pair *wp = (struct wait_tick_pair *)ctx;
  if (wp && wp->vm && !wp->vm->in_fetch_poll) {
    (void)j2_pump_timers_abort(wp->vm, now_ms);
  }
}

static int rt_fetch_ex_cb(void *ctx, const struct j2_fetch_req *req,
                          struct j2_fetch_resp *resp) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  struct capy_app *app;
  struct capy_http_request hreq;
  struct wait_tick_pair wp;
  char resolved[CAPY_APP_URL_MAX], ck[512];
  int rc;
  if (!tab || !tab->app || !req || !req->url || !resp) return -1;
  app = tab->app;
  memset(resp, 0, sizeof(*resp));
  if (capy_rt_resolve_url(tab->url, req->url, resolved, sizeof(resolved)) != 0)
    return -1;
  if (app->block_third_party && !capy_rt_same_origin(tab->url, resolved)) {
    tab->blocked_count++;
    return -1;
  }
  capy_plat_http_response_free(&tab->scratch_resp);
  memset(&tab->scratch_resp, 0, sizeof(tab->scratch_resp));
  memset(&hreq, 0, sizeof(hreq));
  hreq.method = req->method ? req->method : "GET";
  hreq.url = resolved;
  hreq.headers_raw = req->headers_raw;
  hreq.content_type = req->content_type;
  hreq.body = req->body;
  hreq.body_len = req->body_len;
  hreq.follow_redirects = 1;
  hreq.timeout_ms = 12000u;
  hreq.ephemeral = tab->is_private;
  capy_rt_cookie_header(app, resolved, ck, sizeof(ck));
  if (!tab->is_private && ck[0]) hreq.cookie_hdr = ck;
  wp.vm = tab->vm;
  wp.is_aborted = req->is_aborted;
  wp.sig_ctx = req->sig_ctx;
  if (req->is_aborted) {
    hreq.is_aborted = req->is_aborted;
    hreq.abort_ctx = req->sig_ctx;
    hreq.on_wait_tick = rt_wait_tick_cb;
    hreq.wait_ctx = &wp;
  }
  rc = capy_plat_http_fetch(app->plat, &hreq, &tab->scratch_resp);
  capy_dt_log_net(tab, hreq.method, resolved, tab->scratch_resp.status_code,
                  tab->scratch_resp.body_len, tab->scratch_resp.http_version_minor,
                  tab->scratch_resp.tls_used);
  if (tab->scratch_resp.raw_headers)
    capy_rt_store_set_cookies(app, tab->scratch_resp.final_url,
                              tab->scratch_resp.raw_headers, tab->is_private);
  resp->status = tab->scratch_resp.status_code;
  resp->aborted = tab->scratch_resp.aborted;
  resp->body = (char *)tab->scratch_resp.body;
  resp->body_len = tab->scratch_resp.body_len;
  resp->headers_raw = tab->scratch_resp.raw_headers;
  return rc;
}

static int rt_ext_fetch_cb(void *ctx, const char *url,
                           const char **out_src, size_t *out_len) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  struct capy_http_request req;
  struct capy_http_response resp;
  char resolved[CAPY_APP_URL_MAX], ck[512];
  if (!tab || !tab->app || !url) return -1;
  if (capy_rt_resolve_url(tab->url, url, resolved, sizeof(resolved)) != 0) return -1;
  if (tab->app->block_third_party && !capy_rt_same_origin(tab->url, resolved)) {
    tab->blocked_count++;
    return -1;
  }
  memset(&req, 0, sizeof(req));
  req.method = "GET";
  req.url = resolved;
  req.follow_redirects = 1;
  req.timeout_ms = 8000u;
  req.max_body_bytes = RT_MAX_EXT_JS_BYTES;
  req.ephemeral = tab->is_private;
  capy_rt_cookie_header(tab->app, resolved, ck, sizeof(ck));
  if (!tab->is_private && ck[0]) req.cookie_hdr = ck;
  if (capy_plat_http_fetch(tab->app->plat, &req, &resp) != 0 ||
      resp.status_code < 200 || resp.status_code >= 300 || !resp.body) {
    capy_dt_log_net(tab, "GET", resolved, resp.status_code, resp.body_len,
                    resp.http_version_minor, resp.tls_used);
    capy_plat_http_response_free(&resp);
    return -1;
  }
  capy_dt_log_net(tab, "GET", resolved, resp.status_code, resp.body_len,
                  resp.http_version_minor, resp.tls_used);
  free(tab->ext_fetch_buf);
  tab->ext_fetch_buf = (char *)resp.body;
  *out_src = tab->ext_fetch_buf;
  *out_len = resp.body_len;
  resp.body = NULL;
  capy_plat_http_response_free(&resp);
  return 0;
}

static int rt_allow_inline_cb(void *ctx) { (void)ctx; return 1; }

static int rt_storage_get_cb(void *ctx, int is_sess, const char *k,
                             char *out, size_t cap) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  return capy_plat_storage_get(tab->app->plat, tab->origin, is_sess, k, out, cap);
}
static void rt_storage_set_cb(void *ctx, int is_sess, const char *k, const char *v) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  (void)capy_plat_storage_set(tab->app->plat, tab->origin, is_sess,
                              tab->is_private, k, v);
}
static void rt_storage_del_cb(void *ctx, int is_sess, const char *k) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  (void)capy_plat_storage_del(tab->app->plat, tab->origin, is_sess,
                              tab->is_private, k);
}
static void rt_storage_clr_cb(void *ctx, int is_sess) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  (void)capy_plat_storage_clr(tab->app->plat, tab->origin, is_sess,
                              tab->is_private);
}

static size_t rt_query_all_cb(void *ctx, const struct capy_dom_doc *doc,
                              size_t scope, const char *sel, size_t slen,
                              size_t *out_nodes, size_t max_out) {
  (void)ctx;
  return capy_style_query_all(doc, scope, sel, slen, out_nodes, max_out);
}

static int rt_get_rect_cb(void *ctx, size_t dom_node,
                          int32_t *x, int32_t *y, int32_t *w, int32_t *h) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  size_t i;
  if (!tab || !tab->dl) return 0;
  for (i = 0u; i < tab->dl->node_count; ++i) {
    const struct capy_dl_px_node *nd = &tab->dl->nodes[i];
    if (nd->dom_node == dom_node && nd->w > 0 && nd->h > 0) {
      *x = nd->x; *y = nd->y; *w = nd->w; *h = nd->h;
      return 1;
    }
  }
  return 0;
}

static int rt_cookie_get_cb(void *ctx, char *out, size_t cap) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  struct capy_url u;
  size_t pos = 0u, i;
  out[0] = '\0';
  if (tab->is_private || capy_url_parse(tab->url, NULL, &u, NULL) != CAPY_URL_OK)
    return 0;
  for (i = 0u; i < CAPY_APP_MAX_COOKIES; ++i) {
    const struct capy_cookie *c = &tab->app->cookies[i];
    if (!c->used || c->http_only || strcmp(c->domain, u.host) != 0) continue;
    if (pos > 0u && pos + 2u < cap) { out[pos++] = ';'; out[pos++] = ' '; }
    pos += (size_t)snprintf(out + pos, cap - pos, "%s=%s", c->name, c->value);
  }
  return (int)pos;
}

static void rt_cookie_set_cb(void *ctx, const char *hdr_line) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  char tmp[600];
  snprintf(tmp, sizeof(tmp), "Set-Cookie: %s\r\n", hdr_line ? hdr_line : "");
  capy_rt_store_set_cookies(tab->app, tab->url, tmp, tab->is_private);
}

static int rt_computed_style_cb(void *ctx, size_t dom_node,
                                j2_style_emit_fn emit, void *emit_ctx) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  if (!tab || !tab->styles || dom_node >= tab->styles->node_count) return 0;
  capy_style_emit_computed(&tab->styles->styles[dom_node], emit, emit_ctx);
  return 1;
}

static int rt_sha256_cb(void *ctx, const uint8_t *data, size_t len,
                        uint8_t out[32]) {
  (void)ctx;
  return capy_plat_sha256(data, len, out);
}

struct measure_ctx {
  struct capy_platform *plat;
};

static uint32_t rt_measure_text(const char *text, size_t len,
                                uint32_t font_size, int bold, void *ctx) {
  struct measure_ctx *mc = (struct measure_ctx *)ctx;
  return capy_plat_font_measure_px(mc->plat, text, len, font_size, bold, 0);
}

static void collect_styles(struct capy_app *app, struct capy_tab *tab) {
  size_t i;
  for (i = 0u; i < tab->dom->node_count; ++i) {
    const struct capy_dom_node *nd = &tab->dom->nodes[i];
    if (nd->type != CAPY_DOM_ELEMENT || capy_dom_in_template(tab->dom, i))
      continue;
    if (rt_eq_ci(nd->name, "style")) {
      size_t ch;
      for (ch = nd->first_child; ch != CAPY_DOM_NONE; ch = tab->dom->nodes[ch].next_sibling) {
        const struct capy_dom_node *tn = &tab->dom->nodes[ch];
        if (tn->type == CAPY_DOM_TEXT && tn->text_len > 0u) {
          (void)capy_style_parse(tab->sheet,
                                 capy_dom_string(tab->dom, tn->text_off),
                                 tn->text_len);
        }
      }
    } else if (rt_eq_ci(nd->name, "link")) {
      size_t roff = 0u, rlen = 0u, hoff = 0u, hlen = 0u;
      if (capy_dom_find_attr(tab->dom, nd, "rel", &roff, &rlen) &&
          capy_dom_find_attr(tab->dom, nd, "href", &hoff, &hlen) && hlen > 0u) {
        char rel[64], href[CAPY_APP_URL_MAX], resolved[CAPY_APP_URL_MAX];
        size_t rn = rlen < sizeof(rel) - 1u ? rlen : sizeof(rel) - 1u;
        size_t hn = hlen < sizeof(href) - 1u ? hlen : sizeof(href) - 1u;
        memcpy(rel, capy_dom_string(tab->dom, roff), rn); rel[rn] = '\0';
        memcpy(href, capy_dom_string(tab->dom, hoff), hn); href[hn] = '\0';
        if (strstr(rel, "stylesheet") &&
            capy_rt_resolve_url(tab->url, href, resolved, sizeof(resolved)) == 0) {
          struct capy_http_request req;
          struct capy_http_response resp;
          if (app->block_third_party && !capy_rt_same_origin(tab->url, resolved)) {
            tab->blocked_count++;
            continue;
          }
          memset(&req, 0, sizeof(req));
          req.method = "GET";
          req.url = resolved;
          req.follow_redirects = 1;
          req.timeout_ms = 6000u;
          req.max_body_bytes = RT_MAX_EXT_CSS_BYTES;
          req.ephemeral = tab->is_private;
          if (capy_plat_http_fetch(app->plat, &req, &resp) == 0 &&
              resp.status_code >= 200 && resp.status_code < 300 && resp.body) {
            (void)capy_style_parse(tab->sheet, (const char *)resp.body, resp.body_len);
          }
          capy_plat_http_response_free(&resp);
        }
      }
    }
  }
}

static void rt_record_vm_error(struct capy_tab *tab) {
  if (tab && tab->vm && tab->vm->has_error && tab->vm->last_error[0])
    capy_dt_log_error(tab, tab->vm->last_error);
}

static void run_classic_scripts(struct capy_app *app, struct capy_tab *tab) {
  uint64_t t_start = capy_plat_now_ms();
  size_t i;
  for (i = 0u; i < tab->dom->node_count; ++i) {
    const struct capy_dom_node *nd = &tab->dom->nodes[i];
    size_t toff = 0u, tlen = 0u, soff = 0u, slen = 0u;
    if (nd->type != CAPY_DOM_ELEMENT || !rt_eq_ci(nd->name, "script")) continue;
    if (capy_dom_in_template(tab->dom, i)) continue;
    if (capy_plat_now_ms() - t_start >= RT_START_BUDGET_MS) break;
    if (capy_dom_find_attr(tab->dom, nd, "type", &toff, &tlen) && tlen > 0u) {
      const char *ts = capy_dom_string(tab->dom, toff);
      if (rt_eq_ci_n(ts, tlen, "module")) continue;
      if (!rt_eq_ci_n(ts, tlen, "text/javascript") &&
          !rt_eq_ci_n(ts, tlen, "application/javascript") &&
          !rt_eq_ci_n(ts, tlen, "text/ecmascript"))
        continue;
    }
    tab->vm->steps = 0u;
    tab->vm->flow = 0;
    tab->vm->has_error = 0;
    tab->vm->max_steps = RT_SCRIPT_MAX_STEPS;
    if (capy_dom_find_attr(tab->dom, nd, "src", &soff, &slen) && slen > 0u) {
      char sbuf[CAPY_APP_URL_MAX];
      const char *src = NULL;
      size_t src_len = 0u;
      size_t n = slen < sizeof(sbuf) - 1u ? slen : sizeof(sbuf) - 1u;
      memcpy(sbuf, capy_dom_string(tab->dom, soff), n); sbuf[n] = '\0';
      if (rt_ext_fetch_cb(tab, sbuf, &src, &src_len) == 0 && src && src_len > 0u) {
        struct j2_val out;
        (void)j2_eval(tab->vm, src, src_len, &out);
        j2_drain_microtasks(tab->vm);
        rt_record_vm_error(tab);
      }
      (void)app;
    } else {
      size_t ch;
      for (ch = nd->first_child; ch != CAPY_DOM_NONE; ch = tab->dom->nodes[ch].next_sibling) {
        const struct capy_dom_node *tn = &tab->dom->nodes[ch];
        if (tn->type == CAPY_DOM_TEXT && tn->text_len > 0u) {
          struct j2_val out;
          (void)j2_eval(tab->vm, capy_dom_string(tab->dom, tn->text_off),
                        tn->text_len, &out);
          j2_drain_microtasks(tab->vm);
          rt_record_vm_error(tab);
        }
      }
    }
  }
}

void capy_rt_populate_location(struct j2_vm *vm, const char *url) {
  struct capy_url u;
  char orig[400], host_p[320], proto[40], search[2060], hash[2060];
  if (!vm || !vm->location_obj || !url ||
      capy_url_parse(url, NULL, &u, NULL) != CAPY_URL_OK)
    return;
  snprintf(proto, sizeof(proto), "%s:", u.scheme);
  if ((strcmp(u.scheme, "https") == 0 && u.port != 443u && u.port != 0u) ||
      (strcmp(u.scheme, "http") == 0 && u.port != 80u && u.port != 0u)) {
    snprintf(host_p, sizeof(host_p), "%s:%u", u.host, (unsigned)u.port);
  } else {
    rt_copy(host_p, sizeof(host_p), u.host);
  }
  snprintf(orig, sizeof(orig), "%s://%s", u.scheme, host_p);
  if (u.has_query) snprintf(search, sizeof(search), "?%s", u.query);
  else search[0] = '\0';
  if (u.has_fragment) snprintf(hash, sizeof(hash), "#%s", u.fragment);
  else hash[0] = '\0';
  j2_obj_set_c(vm, vm->location_obj, "origin", j2_v_str(j2_str_c(vm, orig)));
  j2_obj_set_c(vm, vm->location_obj, "protocol", j2_v_str(j2_str_c(vm, proto)));
  j2_obj_set_c(vm, vm->location_obj, "host", j2_v_str(j2_str_c(vm, host_p)));
  j2_obj_set_c(vm, vm->location_obj, "hostname", j2_v_str(j2_str_c(vm, u.host)));
  j2_obj_set_c(vm, vm->location_obj, "pathname",
               j2_v_str(j2_str_c(vm, u.path[0] ? u.path : "/")));
  j2_obj_set_c(vm, vm->location_obj, "search", j2_v_str(j2_str_c(vm, search)));
  j2_obj_set_c(vm, vm->location_obj, "hash", j2_v_str(j2_str_c(vm, hash)));
}

void capy_rt_free_tab_data(struct capy_tab *tab) {
  if (!tab) return;
  capy_dt_free(tab);
  capy_video_free_all(tab);
  capy_iframe_free_all(tab);
  if (tab->vm) {
    j2_destroy(tab->vm);
    free(tab->vm);
    tab->vm = NULL;
  }
  free(tab->mod_graph); tab->mod_graph = NULL;
  free(tab->dl); tab->dl = NULL;
  free(tab->styles); tab->styles = NULL;
  free(tab->sheet); tab->sheet = NULL;
  free(tab->dom); tab->dom = NULL;
  free(tab->ext_fetch_buf); tab->ext_fetch_buf = NULL;
  capy_plat_http_response_free(&tab->scratch_resp);
  capy_rt_free_tab_images(tab);
}

int capy_rt_relayout(struct capy_app *app, struct capy_tab *tab,
                     int32_t viewport_w, int32_t viewport_h) {
  struct measure_ctx mc;
  uint32_t z = tab->zoom_pct ? tab->zoom_pct : 100u;
  int32_t eff_w = (int32_t)(((int64_t)viewport_w * 100) / (int64_t)z);
  int32_t eff_h = (int32_t)(((int64_t)viewport_h * 100) / (int64_t)z);
  if (eff_w < 200) eff_w = 200;
  if (eff_h < 160) eff_h = 160;
  if (!tab->dom || !tab->sheet || !tab->styles || !tab->dl) return -1;
  mc.plat = app->plat;
  (void)capy_style_compute(tab->dom, tab->sheet, tab->styles);
  (void)capy_layout_px_ex(tab->dom, tab->styles, tab->url, eff_w, eff_h,
                          rt_measure_text, &mc, capy_rt_img_size_lookup, tab, tab->dl);
  return 0;
}

int capy_rt_load_html(struct capy_app *app, struct capy_tab *tab,
                      const char *base_url, const char *html, size_t html_len) {
  struct j2_hooks hooks;
  int32_t vh = app->content_only ? app->win_h
                                 : (app->win_h - CAPY_CHROME_TABBAR_H - CAPY_CHROME_TOOLBAR_H);
  if (vh < 200) vh = 600;
  capy_rt_free_tab_data(tab);
  tab->app = app;
  tab->focused_input_node = CAPY_DOM_NONE;
  tab->scroll_y = 0;
  tab->blocked_count = 0u;
  rt_copy(tab->url, sizeof(tab->url), base_url ? base_url : "");
  rt_extract_origin(tab->url, tab->origin, sizeof(tab->origin));

  tab->dom = (struct capy_dom_doc *)calloc(1u, sizeof(*tab->dom));
  tab->sheet = (struct capy_style_sheet *)calloc(1u, sizeof(*tab->sheet));
  tab->styles = (struct capy_style_tree *)calloc(1u, sizeof(*tab->styles));
  tab->dl = (struct capy_dl_px *)calloc(1u, sizeof(*tab->dl));
  tab->vm = (struct j2_vm *)calloc(1u, sizeof(*tab->vm));
  tab->mod_graph = (struct capy_mod_graph *)calloc(1u, sizeof(*tab->mod_graph));
  if (!tab->dom || !tab->sheet || !tab->styles || !tab->dl || !tab->vm || !tab->mod_graph)
    return -1;

  (void)capy_html_parse_mode(html ? html : "", html_len, tab->dom, 1);
  capy_style_sheet_init(tab->sheet, (uint32_t)app->win_w, (uint32_t)vh,
                        app->theme == CAPY_THEME_DARK);
  collect_styles(app, tab);
  (void)capy_style_compute(tab->dom, tab->sheet, tab->styles);

  memset(&hooks, 0, sizeof(hooks));
  hooks.alloc = rt_j2_alloc;
  hooks.free = rt_j2_free;
  hooks.fetch_ex = rt_fetch_ex_cb;
  hooks.storage_get = rt_storage_get_cb;
  hooks.storage_set = rt_storage_set_cb;
  hooks.storage_del = rt_storage_del_cb;
  hooks.storage_clr = rt_storage_clr_cb;
  hooks.query_all = rt_query_all_cb;
  hooks.get_rect = rt_get_rect_cb;
  hooks.cookie_get = rt_cookie_get_cb;
  hooks.cookie_set = rt_cookie_set_cb;
  hooks.get_computed_style = rt_computed_style_cb;
  hooks.mod_fetch = rt_ext_fetch_cb;
  hooks.mod_allow_inline = rt_allow_inline_cb;
  hooks.worker_fetch = rt_ext_fetch_cb;
  hooks.sha256 = rt_sha256_cb;
  hooks.media_can_play = capy_video_can_play_cb;
  hooks.media_get_state = capy_video_get_state_cb;
  hooks.mse_create = capy_video_mse_create_cb;
  hooks.mse_is_supported = capy_video_mse_is_supported_cb;
  hooks.mse_add_buf = capy_video_mse_add_buf_cb;
  hooks.mse_append = capy_video_mse_append_cb;
  hooks.mse_end = capy_video_mse_end_cb;
  hooks.mse_revoke = capy_video_mse_revoke_cb;
  hooks.iframe_post_message = capy_iframe_post_message_cb;
  hooks.user_ctx = tab;
  hooks.mod_ctx = tab;

  if (j2_init(tab->vm, tab->dom, tab->url, &hooks) == 0) {
    capy_rt_populate_location(tab->vm, tab->url);
    tab->vm->now_ms = capy_plat_now_ms();
    tab->vm->vp_w = (uint32_t)app->win_w;
    tab->vm->vp_h = (uint32_t)vh;
    tab->vm->max_steps = RT_SCRIPT_MAX_STEPS;
    j2_set_stylesheet(tab->vm, tab->sheet, tab->styles);
    run_classic_scripts(app, tab);
    (void)j2_run_page_modules(tab->vm, tab->url, rt_ext_fetch_cb,
                              rt_allow_inline_cb, tab, tab->mod_graph);
    j2_drain_microtasks(tab->vm);
    rt_record_vm_error(tab);
    (void)j2_dispatch_simple(tab->vm, "DOMContentLoaded", CAPY_DOM_NONE);
    rt_record_vm_error(tab);
    (void)j2_dispatch_simple(tab->vm, "load", CAPY_DOM_NONE);
    j2_drain_microtasks(tab->vm);
    rt_record_vm_error(tab);
    capy_iframe_sync(app, tab);
    capy_video_sync(app, tab);
  }

  (void)capy_style_compute(tab->dom, tab->sheet, tab->styles);
  capy_rt_prefetch_images(app, tab);
  (void)capy_rt_relayout(app, tab, app->win_w, vh);
  capy_rt_prefetch_images(app, tab);
  if (capy_dom_get_title(tab->dom, tab->title, sizeof(tab->title)) == 0u) {
    rt_copy(tab->title, sizeof(tab->title), tab->url[0] ? tab->url : "New Tab");
  }
  return 0;
}

int capy_rt_load_url(struct capy_app *app, struct capy_tab *tab, const char *url) {
  struct capy_http_request req;
  struct capy_http_response resp;
  char ck[512];
  int rc;
  tab->loading = 1;
  tab->show_status = 0;
  tab->status_is_error = 0;
  memset(&req, 0, sizeof(req));
  req.method = "GET";
  req.url = url;
  req.follow_redirects = 1;
  req.timeout_ms = 15000u;
  req.ephemeral = tab->is_private;
  capy_rt_cookie_header(app, url, ck, sizeof(ck));
  if (!tab->is_private && ck[0]) req.cookie_hdr = ck;
  rc = capy_plat_http_fetch(app->plat, &req, &resp);
  capy_dt_log_net(tab, "GET", resp.final_url[0] ? resp.final_url : url,
                  resp.status_code, resp.body_len, resp.http_version_minor,
                  resp.tls_used);
  tab->loading = 0;
  tab->is_https = resp.tls_used;
  tab->cert_verified = resp.cert_verified;
  tab->http_version_minor = resp.http_version_minor;
  rt_copy(tab->tls_version, sizeof(tab->tls_version), resp.tls_version);
  rt_copy(tab->tls_cipher, sizeof(tab->tls_cipher), resp.tls_cipher);
  rt_copy(tab->alpn_proto, sizeof(tab->alpn_proto), resp.alpn_proto);
  rt_copy(tab->cert_subject, sizeof(tab->cert_subject), resp.cert_subject);
  rt_copy(tab->cert_issuer, sizeof(tab->cert_issuer), resp.cert_issuer);

  if (rc != 0 || !resp.body) {
    char err_html[1024];
    snprintf(tab->status_text, sizeof(tab->status_text),
             "Load failed: %s", resp.error_msg[0] ? resp.error_msg : "network error");
    tab->status_is_error = 1;
    tab->show_status = 1;
    snprintf(err_html, sizeof(err_html),
             "<!doctype html><html><head><title>Connection Error</title>"
             "<style>body{font-family:sans-serif;background:#f8fafc;color:#0f172a;padding:48px;}"
             ".card{max-width:560px;margin:0 auto;background:#fff;border:1px solid #e2e8f0;"
             "border-radius:12px;padding:28px;}h1{margin:0 0 10px;color:#dc2626;font-size:22px;}"
             "p{color:#475569;font-size:14px;}</style></head>"
             "<body><div class='card'><h1>Unable to load page</h1>"
             "<p>%s</p><p>URL: %s</p></div></body></html>",
             resp.error_msg[0] ? resp.error_msg : "Connection failed", url);
    capy_plat_http_response_free(&resp);
    return capy_rt_load_html(app, tab, url, err_html, strlen(err_html));
  }

  if (resp.raw_headers)
    capy_rt_store_set_cookies(app, resp.final_url, resp.raw_headers, tab->is_private);
  if (resp.content_disposition[0] && strstr(resp.content_disposition, "attachment") &&
      app->download_count < CAPY_APP_MAX_DOWNLOADS) {
    char dir[512], saved[768];
    if (capy_plat_download_dir(dir, sizeof(dir)) == 0 &&
        capy_plat_save_file(dir, "download.bin", resp.body, resp.body_len,
                            saved, sizeof(saved)) == 0) {
      struct capy_dl_record *d = &app->downloads[app->download_count++];
      rt_copy(d->filename, sizeof(d->filename), "download.bin");
      rt_copy(d->url, sizeof(d->url), resp.final_url);
      rt_copy(d->status, sizeof(d->status), "Saved");
      d->bytes = resp.body_len;
    }
  }
  rc = capy_rt_load_html(app, tab, resp.final_url[0] ? resp.final_url : url,
                         (const char *)resp.body, resp.body_len);
  capy_plat_http_response_free(&resp);
  return rc;
}

int capy_rt_tick(struct capy_app *app, struct capy_tab *tab, uint64_t now_ms) {
  char redir[CAPY_APP_URL_MAX];
  int need_paint = 0;
  if (!tab || !tab->vm) return 0;
  tab->vm->steps = 0u;
  tab->vm->max_steps = RT_SCRIPT_MAX_STEPS;
  (void)j2_tick(tab->vm, now_ms);
  j2_worker_pump(tab->vm);
  capy_iframe_sync(app, tab);
  if (tab->vm->media_dirty) {
    capy_video_sync(app, tab);
    tab->vm->media_dirty = 0;
  }
  if (capy_video_tick(app, tab, now_ms)) need_paint = 1;
  j2_drain_microtasks(tab->vm);
  if (j2_take_redirect(tab->vm, redir, sizeof(redir))) {
    char resolved[CAPY_APP_URL_MAX];
    if (capy_rt_resolve_url(tab->url, redir, resolved, sizeof(resolved)) == 0) {
      (void)capy_app_navigate(app, tab, resolved, 1);
      return 1;
    }
  }
  if (tab->vm->dom_dirty || tab->vm->style_dirty || tab->vm->canvas_dirty) {
    int32_t vh = app->content_only ? app->win_h
                                   : (app->win_h - CAPY_CHROME_TABBAR_H - CAPY_CHROME_TOOLBAR_H);
    if (tab->vm->dom_dirty || tab->vm->style_dirty) {
      (void)capy_rt_relayout(app, tab, app->win_w, vh);
      (void)capy_dom_get_title(tab->dom, tab->title, sizeof(tab->title));
    }
    tab->vm->dom_dirty = 0;
    tab->vm->style_dirty = 0;
    tab->vm->canvas_dirty = 0;
    need_paint = 1;
  }
  return need_paint;
}
