/* P15b-2b (Etapa 16B): ES <script type="module"> runner over capy_mod_graph.
 * Freestanding C11, zero host libc malloc/stdio (uses vm->hooks.alloc/free). */
#include "capy_js2_mod_run.h"

#include <string.h>

#define MR_MAX_ENTRIES   32u
#define MR_MAX_SRC_BYTES (2u * 1024u * 1024u)
#define MR_MAX_EXPORTS   32u
#define MR_MAX_IMPORTS   32u
#define MR_MAX_OUT_EXTRA 16384u

struct mr_live_imp {
  char local[CAPY_MOD_NAME_MAX];
  char exported[CAPY_MOD_NAME_MAX];
  char url[CAPY_MOD_URL_MAX];
  uint8_t kind; /* 0 = named, 1 = default, 2 = namespace */
};

struct mr_buf {
  char *data;
  size_t len;
  size_t cap;
  struct j2_vm *vm;
  int oom;
};

struct mr_export_item {
  char local[CAPY_MOD_NAME_MAX];
  char exported[CAPY_MOD_NAME_MAX];
};

struct mr_source {
  uint8_t used;
  uint8_t failed;
  uint8_t parsed;
  uint8_t is_entry;
  char url[CAPY_MOD_URL_MAX];
  char *raw;
  size_t raw_len;
  char *xform;
  size_t xform_len;
};

struct mr_ctx {
  struct j2_vm *vm;
  struct capy_mod_graph *graph;
  j2_mod_fetch_fn fetch_fn;
  j2_mod_allow_inline_fn allow_inline_fn;
  void *cb_ctx;
  struct mr_source srcs[CAPY_MOD_MAX_MODULES];
  size_t src_count;
  size_t eval_ok;
};

static char mr_lower(char c) {
  return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int mr_eq_ci_trim(const char *s, size_t len, const char *lit) {
  size_t a = 0u, b = len, i = 0u;
  while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
  while (b > a && (s[b - 1u] == ' ' || s[b - 1u] == '\t' ||
                   s[b - 1u] == '\r' || s[b - 1u] == '\n')) b--;
  while (a + i < b && lit[i]) {
    if (mr_lower(s[a + i]) != mr_lower(lit[i])) return 0;
    i++;
  }
  return (a + i == b) && (lit[i] == '\0');
}

static int mr_is_ident_start(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$';
}
static int mr_is_ident(char c) { return mr_is_ident_start(c) || (c >= '0' && c <= '9'); }
static int mr_is_ws(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

static void mr_copy(char *dst, size_t cap, const char *src, size_t len) {
  size_t i = 0u;
  if (!dst || cap == 0u) return;
  while (i < len && i + 1u < cap) { dst[i] = src[i]; i++; }
  dst[i] = '\0';
}

static void mr_buf_init(struct mr_buf *b, struct j2_vm *vm, size_t cap) {
  b->vm = vm; b->len = 0u; b->cap = 0u; b->oom = 0;
  b->data = (char *)vm->hooks.alloc(vm->hooks.user_ctx, cap);
  if (b->data) { b->cap = cap; b->data[0] = '\0'; } else b->oom = 1;
}

static void mr_buf_free(struct mr_buf *b) {
  if (b->data) { b->vm->hooks.free(b->vm->hooks.user_ctx, b->data, b->cap); b->data = NULL; }
  b->cap = 0u; b->len = 0u;
}

static void mr_buf_append(struct mr_buf *b, const char *s, size_t len) {
  if (b->oom || len == 0u) return;
  if (b->len + len + 1u > b->cap) { b->oom = 1; return; }
  memcpy(b->data + b->len, s, len); b->len += len; b->data[b->len] = '\0';
}

static void mr_buf_str(struct mr_buf *b, const char *s) { if (s) mr_buf_append(b, s, strlen(s)); }

static void mr_buf_js_escaped(struct mr_buf *b, const char *s) {
  mr_buf_str(b, "\"");
  for (; s && *s; ++s) {
    char c = *s;
    if (c == '\\' || c == '"') { mr_buf_append(b, "\\", 1u); mr_buf_append(b, &c, 1u); }
    else if (c == '\n') mr_buf_str(b, "\\n");
    else if (c == '\r') mr_buf_str(b, "\\r");
    else mr_buf_append(b, &c, 1u);
  }
  mr_buf_str(b, "\"");
}

static struct mr_source *mr_find_src(struct mr_ctx *mc, const char *url) {
  for (size_t i = 0u; i < mc->src_count; ++i) {
    if (mc->srcs[i].used && strcmp(mc->srcs[i].url, url) == 0)
      return &mc->srcs[i];
  }
  return NULL;
}

static struct mr_source *mr_add_src(struct mr_ctx *mc, const char *url,
                                    const char *raw, size_t raw_len,
                                    int is_entry) {
  struct mr_source *ms = mr_find_src(mc, url);
  if (ms) {
    if (is_entry) ms->is_entry = 1u;
    return ms;
  }
  if (mc->src_count >= CAPY_MOD_MAX_MODULES || !url ||
      strlen(url) >= CAPY_MOD_URL_MAX || raw_len > MR_MAX_SRC_BYTES)
    return NULL;
  ms = &mc->srcs[mc->src_count++];
  memset(ms, 0, sizeof(*ms));
  ms->used = 1u;
  ms->is_entry = (uint8_t)(is_entry ? 1u : 0u);
  mr_copy(ms->url, sizeof(ms->url), url, strlen(url));
  ms->raw = (char *)mc->vm->hooks.alloc(mc->vm->hooks.user_ctx, raw_len + 1u);
  if (!ms->raw) {
    ms->failed = 1u;
    return ms;
  }
  if (raw && raw_len > 0u) memcpy(ms->raw, raw, raw_len);
  ms->raw[raw_len] = '\0';
  ms->raw_len = raw_len;
  (void)capy_mod_register(mc->graph, url);
  return ms;
}

static size_t mr_skip_ws(const char *s, size_t len, size_t p) {
  while (p < len) {
    if (mr_is_ws(s[p])) { p++; continue; }
    if (p + 1u < len && s[p] == '/' && s[p + 1u] == '/') {
      p += 2u;
      while (p < len && s[p] != '\n') p++;
      continue;
    }
    if (p + 1u < len && s[p] == '/' && s[p + 1u] == '*') {
      p += 2u;
      while (p + 1u < len && !(s[p] == '*' && s[p + 1u] == '/')) p++;
      if (p + 1u < len) p += 2u;
      continue;
    }
    break;
  }
  return p;
}

static int mr_match_kw(const char *s, size_t len, size_t p, const char *kw,
                       size_t *after) {
  size_t klen = strlen(kw);
  if (p + klen > len || memcmp(s + p, kw, klen) != 0) return 0;
  if (p + klen < len && mr_is_ident(s[p + klen])) return 0;
  if (after) *after = p + klen;
  return 1;
}

static int mr_read_str(const char *s, size_t len, size_t p,
                       char *out, size_t out_cap, size_t *after) {
  char q;
  size_t st;
  p = mr_skip_ws(s, len, p);
  if (p >= len || (s[p] != '"' && s[p] != '\'')) return 0;
  q = s[p++];
  st = p;
  while (p < len && s[p] != q && s[p] != '\n') p++;
  if (p >= len || s[p] != q) return 0;
  mr_copy(out, out_cap, s + st, p - st);
  *after = p + 1u;
  return 1;
}

static size_t mr_read_ident(const char *s, size_t len, size_t p,
                            char *out, size_t out_cap) {
  size_t st = p;
  if (p >= len || !mr_is_ident_start(s[p])) { out[0] = '\0'; return p; }
  while (p < len && mr_is_ident(s[p])) p++;
  mr_copy(out, out_cap, s + st, p - st);
  return p;
}

static void mr_push_imp(struct mr_live_imp *imps, size_t *n_imp,
                        const char *loc, const char *expn, const char *url,
                        uint8_t kind) {
  if (!imps || !n_imp || *n_imp >= MR_MAX_IMPORTS) return;
  mr_copy(imps[*n_imp].local, CAPY_MOD_NAME_MAX, loc, strlen(loc));
  mr_copy(imps[*n_imp].exported, CAPY_MOD_NAME_MAX, expn, strlen(expn));
  mr_copy(imps[*n_imp].url, CAPY_MOD_URL_MAX, url, strlen(url));
  imps[*n_imp].kind = kind;
  (*n_imp)++;
}

static int mr_emit_import(struct mr_ctx *mc, struct mr_source *ms,
                          const char *s, size_t len, size_t kw_end,
                          struct mr_buf *out, size_t *next_p,
                          struct mr_live_imp *imps, size_t *n_imp) {
  size_t p = mr_skip_ws(s, len, kw_end);
  char def_name[CAPY_MOD_NAME_MAX] = {0};
  char ns_name[CAPY_MOD_NAME_MAX] = {0};
  struct mr_export_item named[MR_MAX_EXPORTS];
  size_t n_named = 0u;
  char spec[CAPY_MOD_URL_MAX];
  char resolved[CAPY_MOD_URL_MAX];
  int has_from = 0;

  if (p < len && (s[p] == '"' || s[p] == '\'')) {
    if (!mr_read_str(s, len, p, spec, sizeof(spec), &p)) return 0;
  } else {
    if (p < len && mr_is_ident_start(s[p])) {
      p = mr_read_ident(s, len, p, def_name, sizeof(def_name));
      p = mr_skip_ws(s, len, p);
      if (p < len && s[p] == ',') p = mr_skip_ws(s, len, p + 1u);
    }
    if (p < len && s[p] == '*') {
      p = mr_skip_ws(s, len, p + 1u);
      if (!mr_match_kw(s, len, p, "as", &p)) return 0;
      p = mr_skip_ws(s, len, p);
      p = mr_read_ident(s, len, p, ns_name, sizeof(ns_name));
      if (!ns_name[0]) return 0;
      p = mr_skip_ws(s, len, p);
    } else if (p < len && s[p] == '{') {
      p = mr_skip_ws(s, len, p + 1u);
      while (p < len && s[p] != '}') {
        char imp_n[CAPY_MOD_NAME_MAX], loc_n[CAPY_MOD_NAME_MAX];
        p = mr_read_ident(s, len, p, imp_n, sizeof(imp_n));
        if (!imp_n[0]) return 0;
        mr_copy(loc_n, sizeof(loc_n), imp_n, strlen(imp_n));
        p = mr_skip_ws(s, len, p);
        if (mr_match_kw(s, len, p, "as", &p)) {
          p = mr_skip_ws(s, len, p);
          p = mr_read_ident(s, len, p, loc_n, sizeof(loc_n));
          if (!loc_n[0]) return 0;
          p = mr_skip_ws(s, len, p);
        }
        if (n_named < MR_MAX_EXPORTS) {
          mr_copy(named[n_named].exported, CAPY_MOD_NAME_MAX, imp_n, strlen(imp_n));
          mr_copy(named[n_named].local, CAPY_MOD_NAME_MAX, loc_n, strlen(loc_n));
          n_named++;
        }
        if (p < len && s[p] == ',') p = mr_skip_ws(s, len, p + 1u);
        else break;
      }
      if (p >= len || s[p] != '}') return 0;
      p = mr_skip_ws(s, len, p + 1u);
    }
    if (!mr_match_kw(s, len, p, "from", &p)) return 0;
    has_from = 1;
    if (!mr_read_str(s, len, p, spec, sizeof(spec), &p)) return 0;
  }
  p = mr_skip_ws(s, len, p);
  if (p < len && s[p] == ';') p++;
  (void)has_from;
  if (capy_mod_resolve_url(ms->url, spec, resolved, sizeof(resolved)) != 0 ||
      capy_mod_add_import(mc->graph, ms->url, spec) != 0) {
    ms->failed = 1u;
    *next_p = p;
    return 1;
  }
  if (def_name[0]) mr_push_imp(imps, n_imp, def_name, "default", resolved, 1u);
  if (ns_name[0]) mr_push_imp(imps, n_imp, ns_name, "", resolved, 2u);
  for (size_t i = 0u; i < n_named; ++i)
    mr_push_imp(imps, n_imp, named[i].local, named[i].exported, resolved, 0u);
  (void)out;
  *next_p = p;
  return 1;
}

static int mr_prev_decl_kw(const char *s, size_t id_s) {
  static const char *const kws[] = { "function", "class", "var", "let", "const" };
  size_t e = id_s, st, i;
  while (e > 0u && mr_is_ws(s[e - 1u])) e--;
  st = e;
  while (st > 0u && mr_is_ident(s[st - 1u])) st--;
  if (st == e || (st > 0u && s[st - 1u] == '.')) return 0;
  for (i = 0u; i < 5u; ++i) {
    size_t kl = strlen(kws[i]);
    if (e - st == kl && memcmp(s + st, kws[i], kl) == 0) return 1;
  }
  return 0;
}

static void mr_emit_live_ref(struct mr_buf *out, const struct mr_live_imp *im) {
  mr_buf_str(out, "__m_imp[");
  mr_buf_js_escaped(out, im->url);
  mr_buf_str(out, "]");
  if (im->kind == 1u) mr_buf_str(out, ".default");
  else if (im->kind == 0u) { mr_buf_str(out, "."); mr_buf_str(out, im->exported); }
}

/* Scan top-level `export function <name>` declarations so hoisted export slots
 * are bound immediately when the module IIFE starts (breaks cyclic call gaps). */
static void mr_emit_hoisted_exports(struct mr_buf *out, const char *s, size_t len) {
  size_t p = 0u;
  int brace = 0;
  while (p < len) {
    char c = s[p];
    if (c == '"' || c == '\'' || c == '`') {
      char q = c; p++;
      while (p < len) {
        if (s[p] == '\\' && p + 1u < len) { p += 2u; continue; }
        if (s[p++] == q) break;
      }
      continue;
    }
    if (p + 1u < len && c == '/' && s[p + 1u] == '/') {
      while (p < len && s[p] != '\n') p++;
      continue;
    }
    if (p + 1u < len && c == '/' && s[p + 1u] == '*') {
      p += 2u;
      while (p + 1u < len && !(s[p] == '*' && s[p + 1u] == '/')) p++;
      if (p + 1u < len) p += 2u;
      continue;
    }
    if (brace == 0) {
      size_t kw_end = 0u, q, after;
      int prev_ok = (p == 0u || (!mr_is_ident(s[p - 1u]) && s[p - 1u] != '.'));
      if (prev_ok && mr_match_kw(s, len, p, "export", &kw_end)) {
        q = mr_skip_ws(s, len, kw_end);
        after = q;
        if (mr_match_kw(s, len, q, "async", &after)) {
          q = mr_skip_ws(s, len, after);
          after = q;
        }
        if (mr_match_kw(s, len, q, "function", &after)) {
          char name[CAPY_MOD_NAME_MAX] = {0};
          (void)mr_read_ident(s, len, mr_skip_ws(s, len, after), name, sizeof(name));
          if (name[0]) {
            mr_buf_str(out, "__m_exp.");
            mr_buf_str(out, name);
            mr_buf_str(out, "=");
            mr_buf_str(out, name);
            mr_buf_str(out, ";");
          }
          p = after;
          continue;
        }
      }
    }
    if (c == '{') brace++;
    else if (c == '}' && brace > 0) brace--;
    p++;
  }
}

static int mr_transform_source(struct mr_ctx *mc, struct mr_source *ms) {
  struct mr_buf out;
  struct mr_export_item exps[MR_MAX_EXPORTS];
  struct mr_live_imp *imps;
  size_t n_exp = 0u, n_imp = 0u;
  const char *s = ms->raw;
  size_t len = ms->raw_len, p = 0u;
  int brace = 0;

  if (ms->parsed) return ms->failed ? -1 : 0;
  ms->parsed = 1u;
  imps = (struct mr_live_imp *)mc->vm->hooks.alloc(
      mc->vm->hooks.user_ctx, sizeof(*imps) * MR_MAX_IMPORTS);
  if (!imps) { ms->failed = 1u; return -1; }
  memset(imps, 0, sizeof(*imps) * MR_MAX_IMPORTS);
  mr_buf_init(&out, mc->vm, len + MR_MAX_OUT_EXTRA);
  if (out.oom) {
    mc->vm->hooks.free(mc->vm->hooks.user_ctx, imps, sizeof(*imps) * MR_MAX_IMPORTS);
    ms->failed = 1u;
    return -1;
  }

  mr_buf_str(&out, "(function(__m_exp,__m_imp){\"use strict\";");
  mr_emit_hoisted_exports(&out, s, len);
  while (p < len && !out.oom) {
    char c = s[p];
    if (c == '"' || c == '\'' || c == '`') {
      char q = c;
      mr_buf_append(&out, &s[p++], 1u);
      while (p < len) {
        char ch = s[p++];
        mr_buf_append(&out, &ch, 1u);
        if (ch == '\\' && p < len) { mr_buf_append(&out, &s[p++], 1u); continue; }
        if (ch == q) break;
      }
      continue;
    }
    if (p + 1u < len && c == '/' && s[p + 1u] == '/') {
      while (p < len && s[p] != '\n') mr_buf_append(&out, &s[p++], 1u);
      continue;
    }
    if (p + 1u < len && c == '/' && s[p + 1u] == '*') {
      mr_buf_append(&out, "/*", 2u);
      p += 2u;
      while (p < len) {
        if (p + 1u < len && s[p] == '*' && s[p + 1u] == '/') {
          mr_buf_append(&out, "*/", 2u);
          p += 2u;
          break;
        }
        mr_buf_append(&out, &s[p++], 1u);
      }
      continue;
    }
    if (brace == 0) {
      size_t kw_end = 0u;
      int prev_ok = (p == 0u || (!mr_is_ident(s[p - 1u]) && s[p - 1u] != '.'));
      if (prev_ok && mr_match_kw(s, len, p, "import", &kw_end)) {
        size_t q = mr_skip_ws(s, len, kw_end);
        if (q < len && s[q] != '(' && s[q] != '.') {
          size_t np = p;
          if (mr_emit_import(mc, ms, s, len, kw_end, &out, &np, imps, &n_imp)) {
            p = np;
            continue;
          }
        }
      }
      if (prev_ok && mr_match_kw(s, len, p, "export", &kw_end)) {
        size_t q = mr_skip_ws(s, len, kw_end), after = q;
        char name[CAPY_MOD_NAME_MAX] = {0};
        if (mr_match_kw(s, len, q, "default", &after)) {
          mr_buf_str(&out, "__m_exp.default=");
          p = mr_skip_ws(s, len, after);
          continue;
        }
        if (mr_match_kw(s, len, q, "const", &after) ||
            mr_match_kw(s, len, q, "let", &after) ||
            mr_match_kw(s, len, q, "var", &after) ||
            mr_match_kw(s, len, q, "function", &after) ||
            mr_match_kw(s, len, q, "class", &after)) {
          size_t np = mr_skip_ws(s, len, after);
          (void)mr_read_ident(s, len, np, name, sizeof(name));
          if (name[0] && n_exp < MR_MAX_EXPORTS) {
            mr_copy(exps[n_exp].local, CAPY_MOD_NAME_MAX, name, strlen(name));
            mr_copy(exps[n_exp].exported, CAPY_MOD_NAME_MAX, name, strlen(name));
            n_exp++;
          }
          p = q; /* drop `export ` prefix, keep declaration verbatim */
          continue;
        }
        if (mr_match_kw(s, len, q, "async", &after)) {
          size_t q2 = mr_skip_ws(s, len, after), after2 = q2;
          if (mr_match_kw(s, len, q2, "function", &after2)) {
            size_t np = mr_skip_ws(s, len, after2);
            (void)mr_read_ident(s, len, np, name, sizeof(name));
            if (name[0] && n_exp < MR_MAX_EXPORTS) {
              mr_copy(exps[n_exp].local, CAPY_MOD_NAME_MAX, name, strlen(name));
              mr_copy(exps[n_exp].exported, CAPY_MOD_NAME_MAX, name, strlen(name));
              n_exp++;
            }
            p = q;
            continue;
          }
        }
        if (q < len && s[q] == '{') {
          size_t qp = mr_skip_ws(s, len, q + 1u), n_re = 0u, from_end = 0u;
          struct mr_export_item re[MR_MAX_EXPORTS];
          char rspec[CAPY_MOD_URL_MAX], rurl[CAPY_MOD_URL_MAX];
          while (qp < len && s[qp] != '}') {
            char loc[CAPY_MOD_NAME_MAX], expn[CAPY_MOD_NAME_MAX];
            qp = mr_read_ident(s, len, qp, loc, sizeof(loc));
            if (!loc[0]) break;
            mr_copy(expn, sizeof(expn), loc, strlen(loc));
            qp = mr_skip_ws(s, len, qp);
            if (mr_match_kw(s, len, qp, "as", &qp)) {
              qp = mr_read_ident(s, len, mr_skip_ws(s, len, qp), expn, sizeof(expn));
              qp = mr_skip_ws(s, len, qp);
            }
            if (n_re < MR_MAX_EXPORTS) {
              mr_copy(re[n_re].local, CAPY_MOD_NAME_MAX, loc, strlen(loc));
              mr_copy(re[n_re].exported, CAPY_MOD_NAME_MAX, expn, strlen(expn));
              n_re++;
            }
            if (qp < len && s[qp] == ',') qp = mr_skip_ws(s, len, qp + 1u);
            else break;
          }
          if (qp < len && s[qp] == '}') qp = mr_skip_ws(s, len, qp + 1u);
          if (mr_match_kw(s, len, qp, "from", &from_end) &&
              mr_read_str(s, len, from_end, rspec, sizeof(rspec), &qp)) {
            if (capy_mod_resolve_url(ms->url, rspec, rurl, sizeof(rurl)) != 0 ||
                capy_mod_add_import(mc->graph, ms->url, rspec) != 0) ms->failed = 1u;
            else for (size_t ri = 0u; ri < n_re; ++ri) {
              mr_buf_str(&out, "__m_exp."); mr_buf_str(&out, re[ri].exported);
              mr_buf_str(&out, "=__m_imp["); mr_buf_js_escaped(&out, rurl);
              mr_buf_str(&out, "]."); mr_buf_str(&out, re[ri].local); mr_buf_str(&out, ";");
            }
          } else for (size_t ri = 0u; ri < n_re && n_exp < MR_MAX_EXPORTS; ++ri) {
            exps[n_exp++] = re[ri];
          }
          if (qp < len && s[qp] == ';') qp++;
          p = qp;
          continue;
        }
      }
    }
    if (n_imp > 0u && mr_is_ident_start(c) &&
        (p == 0u || (!mr_is_ident(s[p - 1u]) && s[p - 1u] != '.'))) {
      size_t id_s = p, id_e = p;
      size_t k, after_ws;
      while (id_e < len && mr_is_ident(s[id_e])) id_e++;
      after_ws = mr_skip_ws(s, len, id_e);
      if (!(after_ws < len && s[after_ws] == ':') && !mr_prev_decl_kw(s, id_s)) {
        for (k = 0u; k < n_imp; ++k) {
          if (strlen(imps[k].local) == id_e - id_s &&
              memcmp(imps[k].local, s + id_s, id_e - id_s) == 0) {
            mr_emit_live_ref(&out, &imps[k]);
            p = id_e;
            break;
          }
        }
        if (k < n_imp) continue;
      }
      mr_buf_append(&out, s + id_s, id_e - id_s);
      p = id_e;
      continue;
    }
    if (c == '{') brace++;
    else if (c == '}' && brace > 0) brace--;
    mr_buf_append(&out, &s[p++], 1u);
  }
  mr_buf_str(&out, "\n");
  for (size_t i = 0u; i < n_exp; ++i) {
    mr_buf_str(&out, "__m_exp."); mr_buf_str(&out, exps[i].exported);
    mr_buf_str(&out, "="); mr_buf_str(&out, exps[i].local); mr_buf_str(&out, ";");
  }
  mr_buf_str(&out, "})(window.__capy_mods[");
  mr_buf_js_escaped(&out, ms->url);
  mr_buf_str(&out, "],window.__capy_mods);");
  mc->vm->hooks.free(mc->vm->hooks.user_ctx, imps, sizeof(*imps) * MR_MAX_IMPORTS);

  if (out.oom) {
    mr_buf_free(&out);
    ms->failed = 1u;
    return -1;
  }
  ms->xform = out.data;
  ms->xform_len = out.len;
  return ms->failed ? -1 : 0;
}

static int mr_load_deps(struct mr_ctx *mc, struct mr_source *ms, int depth) {
  const struct capy_mod_entry *ge = NULL;
  if (depth > 16 || ms->failed) return -1;
  if (mr_transform_source(mc, ms) != 0) return -1;
  for (size_t i = 0u; i < mc->graph->count; ++i) {
    if (mc->graph->entries[i].used &&
        strcmp(mc->graph->entries[i].url, ms->url) == 0) {
      ge = &mc->graph->entries[i];
      break;
    }
  }
  if (!ge) return -1;
  for (size_t i = 0u; i < ge->import_count; ++i) {
    const char *durl = ge->imports[i];
    struct mr_source *ds = mr_find_src(mc, durl);
    if (!ds) {
      const char *dsrc = NULL;
      size_t dlen = 0u;
      if (!mc->fetch_fn || mc->fetch_fn(mc->cb_ctx, durl, &dsrc, &dlen) != 0 ||
          !dsrc) {
        ms->failed = 1u;
        return -1;
      }
      ds = mr_add_src(mc, durl, dsrc, dlen, 0);
      if (!ds || ds->failed) {
        ms->failed = 1u;
        return -1;
      }
      if (mr_load_deps(mc, ds, depth + 1) != 0) {
        ms->failed = 1u;
        return -1;
      }
    }
  }
  return 0;
}

static int mr_eval_cb(const char *url, void *ctx) {
  struct mr_ctx *mc = (struct mr_ctx *)ctx;
  struct mr_source *ms = mr_find_src(mc, url);
  struct j2_val rv;
  char saved_url[CAPY_URL_MAX_LEN + 1u];
  if (!ms || ms->failed || !ms->xform) return -1;
  memcpy(saved_url, mc->vm->cur_module_url, sizeof(saved_url));
  mr_copy(mc->vm->cur_module_url, sizeof(mc->vm->cur_module_url), url, strlen(url));
  mc->vm->has_error = 0;
  (void)j2_eval(mc->vm, ms->xform, ms->xform_len, &rv);
  memcpy(mc->vm->cur_module_url, saved_url, sizeof(saved_url));
  j2_drain_microtasks(mc->vm);
  if (mc->vm->has_error) return -1;
  return 0;
}

static void mr_append_u32(char *dst, size_t cap, uint32_t v) {
  char rev[16];
  size_t n = 0u, p = strlen(dst);
  if (v == 0u) {
    if (p + 1u < cap) { dst[p++] = '0'; dst[p] = '\0'; }
    return;
  }
  while (v > 0u && n < sizeof(rev)) { rev[n++] = (char)('0' + (v % 10u)); v /= 10u; }
  while (n > 0u && p + 1u < cap) dst[p++] = rev[--n];
  dst[p] = '\0';
}

static void mr_collect_dom(struct mr_ctx *mc, size_t idx, const char *base_url,
                           uint32_t *inline_seq) {
  const struct capy_dom_node *nd;
  size_t c;
  if (!mc->vm->doc || idx >= mc->vm->doc->node_count) return;
  nd = &mc->vm->doc->nodes[idx];
  if (nd->type == CAPY_DOM_ELEMENT &&
      (strcmp(nd->name, "template") == 0 || strcmp(nd->name, "noscript") == 0))
    return;
  if (nd->type == CAPY_DOM_ELEMENT && mr_eq_ci_trim(nd->name, strlen(nd->name), "script")) {
    size_t t_off = 0u, t_len = 0u, s_off = 0u, s_len = 0u;
    if (capy_dom_find_attr(mc->vm->doc, nd, "type", &t_off, &t_len) &&
        t_off <= mc->vm->doc->string_len &&
        t_len <= mc->vm->doc->string_len - t_off &&
        mr_eq_ci_trim(mc->vm->doc->strings + t_off, t_len, "module")) {
      if (capy_dom_find_attr(mc->vm->doc, nd, "src", &s_off, &s_len) &&
          s_len > 0u && s_len < CAPY_MOD_URL_MAX &&
          s_off <= mc->vm->doc->string_len &&
          s_len <= mc->vm->doc->string_len - s_off) {
        char raw_spec[CAPY_MOD_URL_MAX], resolved[CAPY_MOD_URL_MAX];
        const char *esrc = NULL;
        size_t elen = 0u;
        mr_copy(raw_spec, sizeof(raw_spec), mc->vm->doc->strings + s_off, s_len);
        if (capy_mod_resolve_url(base_url, raw_spec, resolved, sizeof(resolved)) == 0 &&
            mc->fetch_fn &&
            mc->fetch_fn(mc->cb_ctx, resolved, &esrc, &elen) == 0 && esrc) {
          struct mr_source *ms = mr_add_src(mc, resolved, esrc, elen, 1);
          if (ms) (void)mr_load_deps(mc, ms, 0);
        }
      } else if (!mc->allow_inline_fn || mc->allow_inline_fn(mc->cb_ctx)) {
        struct mr_buf inline_buf;
        mr_buf_init(&inline_buf, mc->vm, 65536u);
        c = nd->first_child;
        while (c != CAPY_DOM_NONE && c < mc->vm->doc->node_count) {
          if (mc->vm->doc->nodes[c].type == CAPY_DOM_TEXT &&
              mc->vm->doc->nodes[c].text_off <= mc->vm->doc->string_len &&
              mc->vm->doc->nodes[c].text_len <=
                  mc->vm->doc->string_len - mc->vm->doc->nodes[c].text_off) {
            mr_buf_append(&inline_buf,
                          mc->vm->doc->strings + mc->vm->doc->nodes[c].text_off,
                          mc->vm->doc->nodes[c].text_len);
          }
          c = mc->vm->doc->nodes[c].next_sibling;
        }
        if (!inline_buf.oom && inline_buf.len > 0u) {
          char murl[CAPY_MOD_URL_MAX];
          size_t blen = base_url ? strlen(base_url) : 0u;
          if (blen < sizeof(murl) - 24u) {
            struct mr_source *ms;
            mr_copy(murl, sizeof(murl), base_url ? base_url : "https://local/", blen);
            /* Keep directory prefix so relative "./foo.js" resolves properly. */
            if (blen + 16u < sizeof(murl)) {
              const char *sfx = "?__cmod=";
              size_t ml = strlen(murl);
              size_t sl = strlen(sfx);
              if (ml + sl < sizeof(murl)) {
                memcpy(murl + ml, sfx, sl + 1u);
              }
              mr_append_u32(murl, sizeof(murl), (*inline_seq)++);
            }
            ms = mr_add_src(mc, murl, inline_buf.data, inline_buf.len, 1);
            if (ms) (void)mr_load_deps(mc, ms, 0);
          }
        }
        mr_buf_free(&inline_buf);
      }
    }
    return;
  }
  c = nd->first_child;
  while (c != CAPY_DOM_NONE && c < mc->vm->doc->node_count) {
    mr_collect_dom(mc, c, base_url, inline_seq);
    c = mc->vm->doc->nodes[c].next_sibling;
  }
}

int j2_run_page_modules(struct j2_vm *vm, const char *base_url,
                        j2_mod_fetch_fn fetch_fn,
                        j2_mod_allow_inline_fn allow_inline_fn,
                        void *cb_ctx, struct capy_mod_graph *graph) {
  struct mr_ctx *mc;
  uint32_t inline_seq = 0u;
  int res = 0;

  if (!vm || !vm->doc || !graph || !vm->hooks.alloc || !vm->hooks.free)
    return -1;
  capy_mod_graph_init(graph);
  mc = (struct mr_ctx *)vm->hooks.alloc(vm->hooks.user_ctx, sizeof(*mc));
  if (!mc) return -1;
  memset(mc, 0, sizeof(*mc));
  mc->vm = vm;
  mc->graph = graph;
  mc->fetch_fn = fetch_fn;
  mc->allow_inline_fn = allow_inline_fn;
  mc->cb_ctx = cb_ctx;

  mr_collect_dom(mc, vm->doc->root, base_url ? base_url : vm->page_url,
                 &inline_seq);
  if (mc->src_count > 0u) {
    struct mr_buf init_ns;
    struct j2_val rv;
    mr_buf_init(&init_ns, vm, 4096u);
    mr_buf_str(&init_ns, "if(!window.__capy_mods)window.__capy_mods={};");
    for (size_t i = 0u; i < mc->src_count; ++i) {
      if (!mc->srcs[i].failed) {
        mr_buf_str(&init_ns, "if(!window.__capy_mods[");
        mr_buf_js_escaped(&init_ns, mc->srcs[i].url);
        mr_buf_str(&init_ns, "])window.__capy_mods[");
        mr_buf_js_escaped(&init_ns, mc->srcs[i].url);
        mr_buf_str(&init_ns, "]={};");
      }
    }
    if (!init_ns.oom) {
      (void)j2_eval(vm, init_ns.data, init_ns.len, &rv);
    }
    mr_buf_free(&init_ns);

    for (size_t i = 0u; i < mc->src_count; ++i) {
      if (mc->srcs[i].is_entry && !mc->srcs[i].failed) {
        if (capy_mod_evaluate(graph, mc->srcs[i].url, mr_eval_cb, mc) == 0) {
          mc->eval_ok++;
        }
      }
    }
    res = (int)mc->eval_ok;
  }

  for (size_t i = 0u; i < mc->src_count; ++i) {
    if (mc->srcs[i].raw)
      vm->hooks.free(vm->hooks.user_ctx, mc->srcs[i].raw, mc->srcs[i].raw_len + 1u);
    if (mc->srcs[i].xform)
      vm->hooks.free(vm->hooks.user_ctx, mc->srcs[i].xform,
                     mc->srcs[i].raw_len + MR_MAX_OUT_EXTRA);
  }
  vm->hooks.free(vm->hooks.user_ctx, mc, sizeof(*mc));
  return res;
}

void j2_mod_graph_destroy(struct j2_vm *vm) {
  if (!vm || !vm->mod_graph) return;
  vm->hooks.free(vm->hooks.user_ctx, vm->mod_graph, sizeof(*vm->mod_graph));
  vm->mod_graph = NULL;
}

/* Dynamic `import(specifier)` returning a Promise resolved with module namespace. */
struct j2_val j2_dynamic_import(struct j2_vm *vm, struct j2_val spec_val) {
  struct j2_promise *p = j2_promise_new(vm);
  struct j2_val pv;
  struct j2_str *spec;
  const char *base;
  char resolved[CAPY_MOD_URL_MAX];
  j2_ext_fetch_fn fetch_fn;
  void *fctx;
  const char *src = NULL;
  size_t src_len = 0u;
  struct mr_ctx *mc = NULL;
  struct mr_source *ms;
  int rc = -1;

  memset(&pv, 0, sizeof(pv));
  pv.kind = J2_PROMISE;
  pv.u.ptr = &p->hdr;
  fetch_fn = vm->hooks.mod_fetch;
  fctx = vm->hooks.mod_ctx ? vm->hooks.mod_ctx : vm->hooks.user_ctx;
  if (!fetch_fn) {
    j2_promise_reject(vm, p, j2_v_str(j2_str_c(vm, "Dynamic import disabled")));
    return pv;
  }
  spec = j2_to_str(vm, spec_val);
  base = vm->cur_module_url[0] ? vm->cur_module_url : vm->page_url;
  if (capy_mod_resolve_url(base, spec->data, resolved, sizeof(resolved)) != 0) {
    j2_promise_reject(vm, p, j2_v_str(j2_str_c(vm, "Invalid module specifier")));
    return pv;
  }
  if (!vm->mod_graph) {
    vm->mod_graph = (struct capy_mod_graph *)vm->hooks.alloc(
        vm->hooks.user_ctx, sizeof(*vm->mod_graph));
    if (!vm->mod_graph) {
      j2_promise_reject(vm, p, j2_v_str(j2_str_c(vm, "Module graph OOM")));
      return pv;
    }
    capy_mod_graph_init(vm->mod_graph);
  }
  /* Already evaluated? Return cached module namespace object immediately. */
  if (capy_mod_eval_count(vm->mod_graph, resolved) > 0u) {
    struct j2_val mods_obj = j2_get_prop(vm, j2_v_obj(vm->window_obj), "__capy_mods", 11u);
    if (mods_obj.kind == J2_OBJ) {
      struct j2_val ns = j2_get_prop(vm, mods_obj, resolved, strlen(resolved));
      if (ns.kind == J2_OBJ) {
        j2_promise_resolve(vm, p, ns);
        return pv;
      }
    }
  }
  if (fetch_fn(fctx, resolved, &src, &src_len) != 0 || !src) {
    j2_promise_reject(vm, p, j2_v_str(j2_str_c(vm, "Module fetch failed")));
    return pv;
  }
  mc = (struct mr_ctx *)vm->hooks.alloc(vm->hooks.user_ctx, sizeof(*mc));
  if (!mc) {
    j2_promise_reject(vm, p, j2_v_str(j2_str_c(vm, "Module loader OOM")));
    return pv;
  }
  memset(mc, 0, sizeof(*mc));
  mc->vm = vm;
  mc->graph = vm->mod_graph;
  mc->fetch_fn = fetch_fn;
  mc->allow_inline_fn = vm->hooks.mod_allow_inline;
  mc->cb_ctx = fctx;
  ms = mr_add_src(mc, resolved, src, src_len, 1);
  if (ms && mr_load_deps(mc, ms, 0) == 0) {
    struct mr_buf init_ns;
    struct j2_val rv;
    mr_buf_init(&init_ns, vm, 4096u);
    mr_buf_str(&init_ns, "if(!window.__capy_mods)window.__capy_mods={};");
    for (size_t i = 0u; i < mc->src_count; ++i) {
      if (!mc->srcs[i].failed) {
        mr_buf_str(&init_ns, "if(!window.__capy_mods[");
        mr_buf_js_escaped(&init_ns, mc->srcs[i].url);
        mr_buf_str(&init_ns, "])window.__capy_mods[");
        mr_buf_js_escaped(&init_ns, mc->srcs[i].url);
        mr_buf_str(&init_ns, "]={};");
      }
    }
    if (!init_ns.oom) (void)j2_eval(vm, init_ns.data, init_ns.len, &rv);
    mr_buf_free(&init_ns);
    rc = capy_mod_evaluate(vm->mod_graph, resolved, mr_eval_cb, mc);
  }
  for (size_t i = 0u; i < mc->src_count; ++i) {
    if (mc->srcs[i].raw)
      vm->hooks.free(vm->hooks.user_ctx, mc->srcs[i].raw, mc->srcs[i].raw_len + 1u);
    if (mc->srcs[i].xform)
      vm->hooks.free(vm->hooks.user_ctx, mc->srcs[i].xform,
                     mc->srcs[i].raw_len + MR_MAX_OUT_EXTRA);
  }
  vm->hooks.free(vm->hooks.user_ctx, mc, sizeof(*mc));
  if (rc == 0) {
    struct j2_val mods_obj = j2_get_prop(vm, j2_v_obj(vm->window_obj), "__capy_mods", 11u);
    struct j2_val ns = (mods_obj.kind == J2_OBJ)
                           ? j2_get_prop(vm, mods_obj, resolved, strlen(resolved))
                           : j2_v_undef();
    j2_promise_resolve(vm, p, ns);
  } else {
    j2_promise_reject(vm, p, j2_v_str(j2_str_c(vm, "Module evaluation failed")));
  }
  return pv;
}
