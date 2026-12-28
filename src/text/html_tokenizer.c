#include "html_tokenizer.h"
#include "html_entities.h"

#include <string.h>

static int tk_is_space(int c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static int tk_is_alpha(int c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int tk_is_digit(int c) { return c >= '0' && c <= '9'; }

static int tk_is_namechar(int c) {
  return tk_is_alpha(c) || tk_is_digit(c) || c == '-';
}

static char tk_lower(int c) {
  if (c >= 'A' && c <= 'Z') {
    return (char)(c - 'A' + 'a');
  }
  return (char)c;
}

/* Compare input[a..b) to a lower-case literal, case-insensitively. */
static int tk_range_eq_ci(const char *in, size_t a, size_t b, const char *lit) {
  size_t i;
  for (i = 0; a + i < b; i++) {
    if (lit[i] == '\0' || tk_lower((unsigned char)in[a + i]) != lit[i]) {
      return 0;
    }
  }
  return lit[i] == '\0';
}

static void tk_store_name(char *dst, const char *src, size_t len) {
  size_t i;
  if (len > CAPY_HTML_TAG_MAX) {
    len = CAPY_HTML_TAG_MAX;
  }
  for (i = 0; i < len; i++) {
    dst[i] = tk_lower((unsigned char)src[i]);
  }
  dst[len] = '\0';
}

void capy_html_tokenizer_init(struct capy_html_tokenizer *tk, const char *input,
                              size_t len) {
  tk->input = input;
  tk->len = len;
  tk->pos = 0;
  tk->raw_end[0] = '\0';
  tk->in_raw = 0;
}

/* Does input[j..] begin with the raw_end name followed by a tag delimiter? */
static int tk_raw_close_at(const struct capy_html_tokenizer *tk, size_t j) {
  size_t k = 0;
  while (tk->raw_end[k] != '\0') {
    if (j + k >= tk->len ||
        tk_lower((unsigned char)tk->input[j + k]) != tk->raw_end[k]) {
      return 0;
    }
    k++;
  }
  if (j + k >= tk->len) {
    return 1; /* "</name" at EOF: tolerant match */
  }
  {
    char c = tk->input[j + k];
    return tk_is_space((unsigned char)c) || c == '>' || c == '/';
  }
}

/* Parse a start or end tag beginning at tk->pos == '<'. */
static void tk_parse_tag(struct capy_html_tokenizer *tk,
                         struct capy_html_token *tok) {
  const char *in = tk->input;
  size_t len = tk->len;
  size_t p = tk->pos + 1; /* after '<' */

  if (p < len && in[p] == '!') {
    if (p + 2 < len && in[p + 1] == '-' && in[p + 2] == '-') {
      size_t i = tk->pos + 4;
      int found = 0;
      while (i + 2 < len) {
        if (in[i] == '-' && in[i + 1] == '-' && in[i + 2] == '>') {
          found = 1;
          break;
        }
        i++;
      }
      tok->type = CAPY_HTML_TOKEN_COMMENT;
      if (found) {
        tk->pos = i + 3;
      } else {
        tk->pos = len;
        tok->unclosed_comment = 1;
      }
      return;
    }
    {
      size_t i = tk->pos + 2;
      while (i < len && in[i] != '>') {
        i++;
      }
      tok->type = CAPY_HTML_TOKEN_DECL;
      tk->pos = (i < len) ? i + 1 : len;
      return;
    }
  }

  if (p < len && in[p] == '/') {
    size_t ns;
    p++;
    ns = p;
    while (p < len && tk_is_namechar((unsigned char)in[p])) {
      p++;
    }
    tk_store_name(tok->name, in + ns, p - ns);
    while (p < len && in[p] != '>') {
      p++;
    }
    tok->type = CAPY_HTML_TOKEN_END;
    if (p < len) {
      tk->pos = p + 1;
    } else {
      tk->pos = len;
      tok->unclosed_tag = 1;
    }
    return;
  }

  if (p < len && tk_is_alpha((unsigned char)in[p])) {
    size_t ns = p;
    int closed = 0;
    while (p < len && tk_is_namechar((unsigned char)in[p])) {
      p++;
    }
    tk_store_name(tok->name, in + ns, p - ns);

    while (p < len && in[p] != '>') {
      size_t as = 0;
      size_t ae = 0;
      size_t vs = 0;
      size_t ve = 0;
      int has_value = 0;

      if (in[p] == '/') {
        if (p + 1 < len && in[p + 1] == '>') {
          tok->self_closing = 1;
          p += 2;
          closed = 1;
          break;
        }
        p++;
        continue;
      }
      if (tk_is_space((unsigned char)in[p])) {
        p++;
        continue;
      }

      as = p;
      while (p < len && in[p] != '=' && in[p] != '>' && in[p] != '/' &&
             !tk_is_space((unsigned char)in[p])) {
        p++;
      }
      ae = p;
      while (p < len && tk_is_space((unsigned char)in[p])) {
        p++;
      }
      if (p < len && in[p] == '=') {
        p++;
        while (p < len && tk_is_space((unsigned char)in[p])) {
          p++;
        }
        if (p < len && (in[p] == '"' || in[p] == '\'')) {
          char q = in[p];
          p++;
          vs = p;
          while (p < len && in[p] != q) {
            p++;
          }
          ve = p;
          if (p < len) {
            p++;
          }
          has_value = 1;
        } else {
          vs = p;
          while (p < len && !tk_is_space((unsigned char)in[p]) &&
                 in[p] != '>') {
            p++;
          }
          ve = p;
          has_value = 1;
        }
      }

      if (!tok->has_href && has_value &&
          tk_range_eq_ci(in, as, ae, "href") && (ve - vs) <= CAPY_URL_MAX_LEN) {
        memcpy(tok->href, in + vs, ve - vs);
        tok->href[ve - vs] = '\0';
        tok->has_href = 1;
      }

      if (ae > as && tok->attr_count < CAPY_HTML_MAX_ATTRS) {
        struct capy_html_attr *at = &tok->attrs[tok->attr_count];
        at->name = in + as;
        at->name_len = ae - as;
        at->has_value = has_value;
        at->value = has_value ? (in + vs) : NULL;
        at->value_len = has_value ? (ve - vs) : 0;
        tok->attr_count += 1;
      }
    }

    if (!closed) {
      if (p < len && in[p] == '>') {
        p++;
      } else {
        tok->unclosed_tag = 1;
      }
    }
    tk->pos = p;
    tok->type = CAPY_HTML_TOKEN_START;

    if (!tok->self_closing &&
        (strcmp(tok->name, "script") == 0 || strcmp(tok->name, "style") == 0 ||
         strcmp(tok->name, "title") == 0 ||
         strcmp(tok->name, "textarea") == 0)) {
      strcpy(tk->raw_end, tok->name);
      tk->in_raw = 1;
    }
    return;
  }

  /* A '<' that starts neither a tag nor a comment: emit it as literal text. */
  tok->type = CAPY_HTML_TOKEN_TEXT;
  tok->text = in + tk->pos;
  tok->text_len = 1;
  tk->pos += 1;
}

int capy_html_tokenizer_next(struct capy_html_tokenizer *tk,
                             struct capy_html_token *tok) {
  memset(tok, 0, sizeof(*tok));

  if (tk->pos >= tk->len) {
    tok->type = CAPY_HTML_TOKEN_EOF;
    return 0;
  }

  if (tk->in_raw) {
    size_t start = tk->pos;
    size_t i = tk->pos;
    while (i < tk->len) {
      if (tk->input[i] == '<' && i + 1 < tk->len && tk->input[i + 1] == '/' &&
          tk_raw_close_at(tk, i + 2)) {
        break;
      }
      i++;
    }
    tk->in_raw = 0;
    if (i > start) {
      tok->type = CAPY_HTML_TOKEN_TEXT;
      tok->text = tk->input + start;
      tok->text_len = i - start;
      tk->pos = i;
      return 1;
    }
    /* close tag is right here: fall through to parse it normally */
  }

  if (tk->input[tk->pos] == '<') {
    tk_parse_tag(tk, tok);
    return 1;
  }

  {
    size_t start = tk->pos;
    size_t i = tk->pos;
    while (i < tk->len && tk->input[i] != '<') {
      i++;
    }
    tok->type = CAPY_HTML_TOKEN_TEXT;
    tok->text = tk->input + start;
    tok->text_len = i - start;
    tk->pos = i;
  }
  return 1;
}

/* ---- Incremental chunked HTML5 tokenizer (P07, Etapa 16B) ---------------- */

static void st_flush_text(struct capy_html_stream_tok *st,
                          capy_html_stream_emit_fn emit, void *ctx) {
  struct capy_html_token tok;
  if (st->text_len == 0u || !emit) {
    st->text_len = 0u;
    return;
  }
  memset(&tok, 0, sizeof(tok));
  tok.type = CAPY_HTML_TOKEN_TEXT;
  tok.text = st->text_out;
  tok.text_len = st->text_len;
  emit(ctx, &tok);
  st->text_len = 0u;
}

static void st_put_bytes(struct capy_html_stream_tok *st, const char *s,
                         size_t n, capy_html_stream_emit_fn emit, void *ctx) {
  while (n > 0u) {
    size_t avail = CAPY_HTML_STREAM_TEXT_CAP - st->text_len;
    size_t take;
    if (avail == 0u) {
      st_flush_text(st, emit, ctx);
      avail = CAPY_HTML_STREAM_TEXT_CAP;
    }
    take = n < avail ? n : avail;
    memcpy(st->text_out + st->text_len, s, take);
    st->text_len += take;
    s += take;
    n -= take;
  }
}

static int st_utf8_valid_seq(const uint8_t *b, size_t n) {
  uint32_t cp = 0u;
  if (n == 2u) {
    if (b[0] < 0xC2u || b[0] > 0xDFu) return 0;
    if ((b[1] & 0xC0u) != 0x80u) return 0;
    cp = ((uint32_t)(b[0] & 0x1Fu) << 6) | (uint32_t)(b[1] & 0x3Fu);
    return cp >= 0x80u;
  }
  if (n == 3u) {
    if (b[0] < 0xE0u || b[0] > 0xEFu) return 0;
    if ((b[1] & 0xC0u) != 0x80u || (b[2] & 0xC0u) != 0x80u) return 0;
    cp = ((uint32_t)(b[0] & 0x0Fu) << 12) | ((uint32_t)(b[1] & 0x3Fu) << 6) |
         (uint32_t)(b[2] & 0x3Fu);
    return cp >= 0x800u && !(cp >= 0xD800u && cp <= 0xDFFFu);
  }
  if (n == 4u) {
    if (b[0] < 0xF0u || b[0] > 0xF4u) return 0;
    if ((b[1] & 0xC0u) != 0x80u || (b[2] & 0xC0u) != 0x80u ||
        (b[3] & 0xC0u) != 0x80u)
      return 0;
    cp = ((uint32_t)(b[0] & 0x07u) << 18) | ((uint32_t)(b[1] & 0x3Fu) << 12) |
         ((uint32_t)(b[2] & 0x3Fu) << 6) | (uint32_t)(b[3] & 0x3Fu);
    return cp >= 0x10000u && cp <= 0x10FFFFu;
  }
  return 0;
}

static void st_put_utf8_byte(struct capy_html_stream_tok *st, uint8_t b,
                             capy_html_stream_emit_fn emit, void *ctx) {
  static const char k_fffd[3] = {'\xEF', '\xBF', '\xBD'};
  if (st->utf8_need > 0u) {
    if ((b & 0xC0u) == 0x80u) {
      st->utf8_pend[st->utf8_len++] = b;
      if (st->utf8_len == st->utf8_need) {
        if (st_utf8_valid_seq(st->utf8_pend, st->utf8_len)) {
          st_put_bytes(st, (const char *)st->utf8_pend, st->utf8_len, emit, ctx);
        } else {
          st_put_bytes(st, k_fffd, 3u, emit, ctx);
        }
        st->utf8_len = 0u;
        st->utf8_need = 0u;
      }
      return;
    }
    /* Broken sequence before expected continuation: emit U+FFFD and reprocess b. */
    st_put_bytes(st, k_fffd, 3u, emit, ctx);
    st->utf8_len = 0u;
    st->utf8_need = 0u;
  }
  if (b < 0x80u) {
    char c = (char)b;
    st_put_bytes(st, &c, 1u, emit, ctx);
  } else if (b >= 0xC2u && b <= 0xDFu) {
    st->utf8_pend[0] = b;
    st->utf8_len = 1u;
    st->utf8_need = 2u;
  } else if (b >= 0xE0u && b <= 0xEFu) {
    st->utf8_pend[0] = b;
    st->utf8_len = 1u;
    st->utf8_need = 3u;
  } else if (b >= 0xF0u && b <= 0xF4u) {
    st->utf8_pend[0] = b;
    st->utf8_len = 1u;
    st->utf8_need = 4u;
  } else {
    st_put_bytes(st, k_fffd, 3u, emit, ctx);
  }
}

static void st_flush_utf8_eof(struct capy_html_stream_tok *st,
                              capy_html_stream_emit_fn emit, void *ctx) {
  static const char k_fffd[3] = {'\xEF', '\xBF', '\xBD'};
  if (st->utf8_need > 0u) {
    st_put_bytes(st, k_fffd, 3u, emit, ctx);
    st->utf8_len = 0u;
    st->utf8_need = 0u;
  }
}

static void st_flush_entity_literal(struct capy_html_stream_tok *st,
                                    capy_html_stream_emit_fn emit, void *ctx) {
  size_t i;
  for (i = 0u; i < st->ent_len; ++i)
    st_put_utf8_byte(st, (uint8_t)st->ent_pend[i], emit, ctx);
  st->ent_len = 0u;
}

static int st_is_ent_char(unsigned char c, size_t pos) {
  if (pos == 1u && c == '#') return 1;
  return tk_is_alpha(c) || tk_is_digit(c);
}

static void st_emit_buffered_tag(struct capy_html_stream_tok *st,
                                 capy_html_stream_emit_fn emit, void *ctx) {
  struct capy_html_tokenizer tk;
  struct capy_html_token tok;
  capy_html_tokenizer_init(&tk, st->tag_pend, st->tag_len);
  while (capy_html_tokenizer_next(&tk, &tok)) {
    if (emit) emit(ctx, &tok);
    if (tok.type == CAPY_HTML_TOKEN_START && tk.in_raw) {
      strcpy(st->raw_end, tk.raw_end);
      st->in_raw = 1;
      st->state = 3;
    }
  }
  st->tag_len = 0u;
  st->tag_quote = 0;
  st->tag_overflow = 0;
}

static int st_raw_close_match(const struct capy_html_stream_tok *st,
                              const char *buf, size_t len, size_t pos,
                              size_t *end_pos) {
  size_t rl = strlen(st->raw_end);
  size_t i;
  if (pos + 2u + rl + 1u > len) return 0;
  if (buf[pos] != '<' || buf[pos + 1u] != '/') return 0;
  for (i = 0u; i < rl; ++i) {
    if (tk_lower((unsigned char)buf[pos + 2u + i]) != st->raw_end[i]) return 0;
  }
  i = pos + 2u + rl;
  if (buf[i] != '>' && buf[i] != '/' && !tk_is_space((unsigned char)buf[i]))
    return 0;
  while (i < len && buf[i] != '>') i++;
  if (i >= len) return 0;
  *end_pos = i + 1u;
  return 1;
}

static int st_raw_close_prefix(const struct capy_html_stream_tok *st,
                               const char *buf, size_t len, size_t pos) {
  size_t rl = strlen(st->raw_end), i;
  if (pos >= len || buf[pos] != '<') return 0;
  if (pos + 1u == len) return 1;
  if (buf[pos + 1u] != '/') return 0;
  for (i = 0u; i < rl; ++i) {
    if (pos + 2u + i >= len) return 1;
    if (tk_lower((unsigned char)buf[pos + 2u + i]) != st->raw_end[i]) return 0;
  }
  if (pos + 2u + rl >= len) return 1;
  {
    unsigned char d = (unsigned char)buf[pos + 2u + rl];
    return (d == '>' || d == '/' || tk_is_space(d));
  }
}

static void st_raw_scan(struct capy_html_stream_tok *st, int eof,
                        capy_html_stream_emit_fn emit, void *ctx) {
  size_t rl = strlen(st->raw_end);
  size_t keep = rl + 8u;
  size_t i = 0u;
  while (i < st->tag_len) {
    if (st->tag_pend[i] == '<') {
      size_t end_pos = 0u;
      if (st_raw_close_match(st, st->tag_pend, st->tag_len, i, &end_pos)) {
        if (i > 0u) st_put_bytes(st, st->tag_pend, i, emit, ctx);
        st_flush_text(st, emit, ctx);
        {
          struct capy_html_tokenizer tk;
          struct capy_html_token tok;
          capy_html_tokenizer_init(&tk, st->tag_pend + i, end_pos - i);
          if (capy_html_tokenizer_next(&tk, &tok) && emit) emit(ctx, &tok);
        }
        st->in_raw = 0;
        st->raw_end[0] = '\0';
        st->state = 0;
        if (end_pos < st->tag_len) {
          size_t rem = st->tag_len - end_pos;
          char rest[CAPY_HTML_STREAM_TAG_CAP];
          memcpy(rest, st->tag_pend + end_pos, rem);
          st->tag_len = 0u;
          (void)capy_html_stream_tok_feed(st, rest, rem, emit, ctx);
        } else {
          st->tag_len = 0u;
        }
        return;
      }
      if (!eof && st_raw_close_prefix(st, st->tag_pend, st->tag_len, i))
        break; /* Wait for more bytes in case </raw_end> completes. */
    }
    i++;
  }
  if (eof) {
    if (st->tag_len > 0u) st_put_bytes(st, st->tag_pend, st->tag_len, emit, ctx);
    st->tag_len = 0u;
    return;
  }
  if (i > 0u) {
    st_put_bytes(st, st->tag_pend, i, emit, ctx);
    memmove(st->tag_pend, st->tag_pend + i, st->tag_len - i);
    st->tag_len -= i;
  } else if (st->tag_len > keep) {
    /* Non-closing '<' tail exceeded raw close tag window: flush safe prefix. */
    size_t emit_n = st->tag_len - keep;
    st_put_bytes(st, st->tag_pend, emit_n, emit, ctx);
    memmove(st->tag_pend, st->tag_pend + emit_n, keep);
    st->tag_len = keep;
  }
}

int capy_html_stream_tok_init(struct capy_html_stream_tok *st) {
  if (!st) return -1;
  memset(st, 0, sizeof(*st));
  return 0;
}

int capy_html_stream_tok_feed(struct capy_html_stream_tok *st,
                              const char *chunk, size_t len,
                              capy_html_stream_emit_fn emit, void *ctx) {
  size_t i = 0u;
  if (!st || (!chunk && len > 0u)) return -1;
  while (i < len) {
    unsigned char ch = (unsigned char)chunk[i++];
    if (st->state == 3) {
      if (st->tag_len >= CAPY_HTML_STREAM_TAG_CAP - 1u)
        st_raw_scan(st, 0, emit, ctx);
      if (st->state == 3) {
        st->tag_pend[st->tag_len++] = (char)ch;
        if (ch == '>' || st->tag_len >= CAPY_HTML_STREAM_TAG_CAP - 1u)
          st_raw_scan(st, 0, emit, ctx);
      } else {
        i--; /* Reprocess current byte in normal text/tag state. */
      }
      continue;
    }
    if (st->state == 1) {
      if (st->tag_len < CAPY_HTML_STREAM_TAG_CAP - 1u) {
        st->tag_pend[st->tag_len++] = (char)ch;
      } else {
        st->tag_overflow = 1;
      }
      if (st->tag_len >= 4u && st->tag_pend[1] == '!' &&
          st->tag_pend[2] == '-' && st->tag_pend[3] == '-') {
        if (st->tag_len >= 7u && st->tag_pend[st->tag_len - 3u] == '-' &&
            st->tag_pend[st->tag_len - 2u] == '-' &&
            st->tag_pend[st->tag_len - 1u] == '>') {
          st->state = 0;
          st_emit_buffered_tag(st, emit, ctx);
        }
        continue;
      }
      if (st->tag_quote) {
        if ((int)ch == st->tag_quote) st->tag_quote = 0;
        continue;
      }
      if (ch == '"' || ch == '\'') {
        st->tag_quote = (int)ch;
        continue;
      }
      if (ch == '>') {
        st->state = 0;
        st_emit_buffered_tag(st, emit, ctx);
      }
      continue;
    }
    if (st->state == 2) {
      if (ch == ';') {
        uint32_t cp = 0u;
        size_t consumed;
        if (st->ent_len < CAPY_HTML_STREAM_ENT_CAP - 1u)
          st->ent_pend[st->ent_len++] = ';';
        consumed = capy_html_charref_at(st->ent_pend, st->ent_len, &cp);
        if (consumed == st->ent_len && cp != 0u && cp != CAPY_CP_INVALID) {
          char u8[4];
          size_t un = capy_utf8_encode(cp, u8);
          if (un > 0u) st_put_bytes(st, u8, un, emit, ctx);
          else st_flush_entity_literal(st, emit, ctx);
        } else {
          st_flush_entity_literal(st, emit, ctx);
        }
        st->ent_len = 0u;
        st->state = 0;
        continue;
      }
      if (st->ent_len < CAPY_HTML_STREAM_ENT_CAP - 2u &&
          (st_is_ent_char(ch, st->ent_len) ||
           (st->ent_len == 2u && st->ent_pend[1] == '#' &&
            (ch == 'x' || ch == 'X')))) {
        st->ent_pend[st->ent_len++] = (char)ch;
        continue;
      }
      /* Malformed/unterminated entity: emit raw bytes and reprocess ch. */
      st_flush_entity_literal(st, emit, ctx);
      st->state = 0;
      i--;
      continue;
    }
    /* state == 0 (TEXT) */
    if (ch == '<' && st->utf8_need == 0u) {
      st_flush_text(st, emit, ctx);
      st->tag_pend[0] = '<';
      st->tag_len = 1u;
      st->tag_quote = 0;
      st->tag_overflow = 0;
      st->state = 1;
      continue;
    }
    if (ch == '&' && st->utf8_need == 0u) {
      st->ent_pend[0] = '&';
      st->ent_len = 1u;
      st->state = 2;
      continue;
    }
    st_put_utf8_byte(st, ch, emit, ctx);
  }
  if (st->state == 0 && st->text_len > 0u)
    st_flush_text(st, emit, ctx);
  return 0;
}

int capy_html_stream_tok_finish(struct capy_html_stream_tok *st,
                                capy_html_stream_emit_fn emit, void *ctx) {
  if (!st) return -1;
  if (st->state == 2) {
    st_flush_entity_literal(st, emit, ctx);
    st->state = 0;
  } else if (st->state == 1) {
    st_emit_buffered_tag(st, emit, ctx);
    st->state = 0;
  } else if (st->state == 3) {
    st_raw_scan(st, 1, emit, ctx);
    st->state = 0;
    st->in_raw = 0;
  }
  st_flush_utf8_eof(st, emit, ctx);
  st_flush_text(st, emit, ctx);
  st->saw_eof = 1;
  return 0;
}
