/* P15 (Etapa 16B): ES module graph + Custom Elements registry (C11 freestanding). */
#include "capy_js2_modules.h"

#include <string.h>

static void cm_copy(char *dst, size_t cap, const char *src) {
  size_t i = 0u;
  if (!dst || cap == 0u) return;
  if (!src) { dst[0] = '\0'; return; }
  while (src[i] && i + 1u < cap) { dst[i] = src[i]; i++; }
  dst[i] = '\0';
}

static struct capy_mod_entry *cm_find(struct capy_mod_graph *g, const char *url) {
  if (!g || !url) return NULL;
  for (size_t i = 0u; i < g->count; ++i) {
    if (g->entries[i].used && strcmp(g->entries[i].url, url) == 0) {
      return &g->entries[i];
    }
  }
  return NULL;
}

static const struct capy_mod_entry *cm_cfind(const struct capy_mod_graph *g,
                                             const char *url) {
  if (!g || !url) return NULL;
  for (size_t i = 0u; i < g->count; ++i) {
    if (g->entries[i].used && strcmp(g->entries[i].url, url) == 0) {
      return &g->entries[i];
    }
  }
  return NULL;
}

void capy_mod_graph_init(struct capy_mod_graph *g) {
  if (!g) return;
  memset(g, 0, sizeof(*g));
}

static const char *cm_find_scheme(const char *s) {
  size_t i;
  if (!s) return NULL;
  for (i = 0u; s[i] && s[i + 1u] && s[i + 2u]; ++i) {
    if (s[i] == ':' && s[i + 1u] == '/' && s[i + 2u] == '/') return s + i;
  }
  return NULL;
}

int capy_mod_resolve_url(const char *base_url, const char *spec,
                         char *out_url, size_t out_cap) {
  size_t blen, slen, slash;
  char tmp[CAPY_MOD_URL_MAX];
  const char *p;
  if (!spec || !spec[0] || !out_url || out_cap < 2u) return -1;
  if (cm_find_scheme(spec) != NULL) {
    if (strlen(spec) >= out_cap) return -1;
    cm_copy(out_url, out_cap, spec);
    return 0;
  }
  if (spec[0] == '/' && spec[1] == '/') {
    const char *bs = base_url ? cm_find_scheme(base_url) : NULL;
    size_t pr = bs ? (size_t)(bs - base_url + 1) : 6u;
    const char *pfx = bs ? base_url : "https:";
    slen = strlen(spec);
    if (pr + slen >= out_cap) return -1;
    memcpy(out_url, pfx, pr);
    memcpy(out_url + pr, spec, slen + 1u);
    return 0;
  }
  if (!base_url || !base_url[0]) return -1;
  blen = strlen(base_url);
  if (blen >= sizeof(tmp)) return -1;
  if (spec[0] == '/') {
    const char *bs = cm_find_scheme(base_url);
    const char *hs = bs ? strchr(bs + 3, '/') : strchr(base_url, '/');
    size_t olen = hs ? (size_t)(hs - base_url) : blen;
    for (size_t i = 0u; i < olen; ++i)
      if (base_url[i] == '?' || base_url[i] == '#') { olen = i; break; }
    slen = strlen(spec);
    if (olen + slen >= out_cap) return -1;
    memcpy(out_url, base_url, olen);
    memcpy(out_url + olen, spec, slen + 1u);
    return 0;
  }
  slash = blen;
  for (size_t i = 0u; i < blen; ++i) {
    if (base_url[i] == '?' || base_url[i] == '#') break;
    if (base_url[i] == '/') slash = i + 1u;
  }
  if (slash > sizeof(tmp) - 1u) return -1;
  memcpy(tmp, base_url, slash);
  tmp[slash] = '\0';

  p = spec;
  while (p[0] == '.') {
    if (p[1] == '/') {
      p += 2;
      continue;
    }
    if (p[1] == '.' && (p[2] == '/' || p[2] == '\0')) {
      size_t proto_end = 0u;
      const char *scheme = cm_find_scheme(tmp);
      if (scheme) {
        const char *host_slash = strchr(scheme + 3, '/');
        proto_end = host_slash ? (size_t)(host_slash - tmp + 1) : slash;
      }
      if (slash > proto_end) {
        slash--;
        while (slash > proto_end && tmp[slash - 1u] != '/') slash--;
        tmp[slash] = '\0';
      }
      p += (p[2] == '/') ? 3 : 2;
      continue;
    }
    break;
  }
  slen = strlen(p);
  if (slash + slen >= out_cap) return -1;
  memcpy(out_url, tmp, slash);
  memcpy(out_url + slash, p, slen + 1u);
  return 0;
}

int capy_mod_register(struct capy_mod_graph *g, const char *url) {
  struct capy_mod_entry *e;
  if (!g || !url || !url[0] || strlen(url) >= CAPY_MOD_URL_MAX) return -1;
  if (cm_find(g, url) != NULL) return 0;
  if (g->count >= CAPY_MOD_MAX_MODULES) return -1;
  e = &g->entries[g->count++];
  memset(e, 0, sizeof(*e));
  e->used = 1u;
  e->state = CAPY_MOD_NEW;
  cm_copy(e->url, sizeof(e->url), url);
  return 0;
}

int capy_mod_add_import(struct capy_mod_graph *g, const char *url,
                        const char *dep_spec) {
  struct capy_mod_entry *e = cm_find(g, url);
  char resolved[CAPY_MOD_URL_MAX];
  if (!e || !dep_spec) return -1;
  if (capy_mod_resolve_url(url, dep_spec, resolved, sizeof(resolved)) != 0) {
    return -1;
  }
  for (size_t i = 0u; i < e->import_count; ++i) {
    if (strcmp(e->imports[i], resolved) == 0) return 0;
  }
  if (e->import_count >= CAPY_MOD_MAX_IMPORTS) return -1;
  cm_copy(e->imports[e->import_count++], CAPY_MOD_URL_MAX, resolved);
  return 0;
}

int capy_mod_set_export(struct capy_mod_graph *g, const char *url,
                        const char *name, const char *value) {
  struct capy_mod_entry *e = cm_find(g, url);
  if (!e || !name || !name[0] || !value) return -1;
  for (size_t i = 0u; i < e->export_count; ++i) {
    if (strcmp(e->exports[i].name, name) == 0) {
      cm_copy(e->exports[i].value, CAPY_MOD_VAL_MAX, value);
      return 0;
    }
  }
  if (e->export_count >= CAPY_MOD_MAX_EXPORTS) return -1;
  e->exports[e->export_count].used = 1u;
  cm_copy(e->exports[e->export_count].name, CAPY_MOD_NAME_MAX, name);
  cm_copy(e->exports[e->export_count].value, CAPY_MOD_VAL_MAX, value);
  e->export_count++;
  return 0;
}

const char *capy_mod_get_export(const struct capy_mod_graph *g,
                                const char *url, const char *name) {
  const struct capy_mod_entry *e = cm_cfind(g, url);
  if (!e || !name) return NULL;
  for (size_t i = 0u; i < e->export_count; ++i) {
    if (e->exports[i].used && strcmp(e->exports[i].name, name) == 0) {
      return e->exports[i].value;
    }
  }
  return NULL;
}

int capy_mod_evaluate(struct capy_mod_graph *g, const char *url,
                      capy_mod_eval_fn eval_cb, void *ctx) {
  struct capy_mod_entry *e = cm_find(g, url);
  if (!e) return -1;
  if (e->state == CAPY_MOD_EVALUATED) return 0;
  if (e->state == CAPY_MOD_ERROR) return -1;
  if (e->state == CAPY_MOD_EVALUATING) return 0; /* break cycle per ES spec */

  e->state = CAPY_MOD_EVALUATING;
  for (size_t i = 0u; i < e->import_count; ++i) {
    if (capy_mod_evaluate(g, e->imports[i], eval_cb, ctx) != 0) {
      e->state = CAPY_MOD_ERROR;
      e->error_code = -1;
      return -1;
    }
  }
  if (eval_cb && eval_cb(e->url, ctx) != 0) {
    e->state = CAPY_MOD_ERROR;
    e->error_code = -2;
    return -1;
  }
  e->eval_count++;
  e->state = CAPY_MOD_EVALUATED;
  return 0;
}

uint16_t capy_mod_eval_count(const struct capy_mod_graph *g, const char *url) {
  const struct capy_mod_entry *e = cm_cfind(g, url);
  return e ? e->eval_count : 0u;
}

void capy_ce_init(struct capy_ce_registry *r) {
  if (!r) return;
  memset(r, 0, sizeof(*r));
}

int capy_ce_define(struct capy_ce_registry *r, const char *tag) {
  if (!r || !tag || !tag[0] || strchr(tag, '-') == NULL || tag[0] == '-') {
    return -1; /* custom element names MUST contain a hyphen */
  }
  if (strlen(tag) >= CAPY_MOD_NAME_MAX) return -1;
  for (size_t i = 0u; i < r->count; ++i) {
    if (r->defs[i].used && strcmp(r->defs[i].tag, tag) == 0) return -1;
  }
  if (r->count >= CAPY_CE_MAX_DEFS) return -1;
  r->defs[r->count].used = 1u;
  cm_copy(r->defs[r->count].tag, CAPY_MOD_NAME_MAX, tag);
  r->count++;
  return 0;
}

int capy_ce_is_defined(const struct capy_ce_registry *r, const char *tag) {
  if (!r || !tag) return 0;
  for (size_t i = 0u; i < r->count; ++i) {
    if (r->defs[i].used && strcmp(r->defs[i].tag, tag) == 0) return 1;
  }
  return 0;
}

int capy_ce_notify_connected(struct capy_ce_registry *r, const char *tag) {
  if (!r || !tag) return -1;
  for (size_t i = 0u; i < r->count; ++i) {
    if (r->defs[i].used && strcmp(r->defs[i].tag, tag) == 0) {
      r->defs[i].connected_calls++;
      return 0;
    }
  }
  return -1;
}

int capy_ce_notify_disconnected(struct capy_ce_registry *r, const char *tag) {
  if (!r || !tag) return -1;
  for (size_t i = 0u; i < r->count; ++i) {
    if (r->defs[i].used && strcmp(r->defs[i].tag, tag) == 0) {
      r->defs[i].disconnected_calls++;
      return 0;
    }
  }
  return -1;
}

uint32_t capy_ce_connected_count(const struct capy_ce_registry *r, const char *tag) {
  if (!r || !tag) return 0u;
  for (size_t i = 0u; i < r->count; ++i) {
    if (r->defs[i].used && strcmp(r->defs[i].tag, tag) == 0) {
      return r->defs[i].connected_calls;
    }
  }
  return 0u;
}
