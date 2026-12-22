#include "text_shape.h"

#include <string.h>

#define TS_FFFD 0xFFFDu
#define TS_ZWJ  0x200Du
#define TS_MAX_STACK_CLUSTERS 128u

uint32_t capy_utf8_decode_next(const char *s, size_t len, size_t *pos) {
  uint8_t c0;
  if (!s || !pos || *pos >= len) return 0u;
  c0 = (uint8_t)s[(*pos)++];
  if (c0 < 0x80u) return c0;
  if ((c0 & 0xE0u) == 0xC0u) {
    if (*pos >= len) return TS_FFFD;
    uint8_t c1 = (uint8_t)s[*pos];
    if ((c1 & 0xC0u) != 0x80u) return TS_FFFD;
    uint32_t cp = ((uint32_t)(c0 & 0x1Fu) << 6) | (uint32_t)(c1 & 0x3Fu);
    if (cp < 0x80u) return TS_FFFD;
    (*pos)++;
    return cp;
  }
  if ((c0 & 0xF0u) == 0xE0u) {
    if (*pos + 1u >= len) return TS_FFFD;
    uint8_t c1 = (uint8_t)s[*pos];
    uint8_t c2 = (uint8_t)s[*pos + 1u];
    if ((c1 & 0xC0u) != 0x80u || (c2 & 0xC0u) != 0x80u) return TS_FFFD;
    uint32_t cp = ((uint32_t)(c0 & 0x0Fu) << 12) |
                  ((uint32_t)(c1 & 0x3Fu) << 6) | (uint32_t)(c2 & 0x3Fu);
    if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) return TS_FFFD;
    (*pos) += 2u;
    return cp;
  }
  if ((c0 & 0xF8u) == 0xF0u) {
    if (*pos + 2u >= len) return TS_FFFD;
    uint8_t c1 = (uint8_t)s[*pos];
    uint8_t c2 = (uint8_t)s[*pos + 1u];
    uint8_t c3 = (uint8_t)s[*pos + 2u];
    if ((c1 & 0xC0u) != 0x80u || (c2 & 0xC0u) != 0x80u ||
        (c3 & 0xC0u) != 0x80u) {
      return TS_FFFD;
    }
    uint32_t cp = ((uint32_t)(c0 & 0x07u) << 18) |
                  ((uint32_t)(c1 & 0x3Fu) << 12) |
                  ((uint32_t)(c2 & 0x3Fu) << 6) | (uint32_t)(c3 & 0x3Fu);
    if (cp < 0x10000u || cp > 0x10FFFFu) return TS_FFFD;
    (*pos) += 3u;
    return cp;
  }
  return TS_FFFD;
}

uint32_t capy_unicode_utf16_len(uint32_t cp) {
  return cp >= 0x10000u ? 2u : 1u;
}

int capy_unicode_is_combining(uint32_t cp) {
  if (cp >= 0x0300u && cp <= 0x036Fu) return 1;
  if (cp >= 0x0483u && cp <= 0x0489u) return 1;
  if (cp >= 0x0591u && cp <= 0x05BDu) return 1;
  if (cp >= 0x0610u && cp <= 0x061Au) return 1;
  if (cp >= 0x064Bu && cp <= 0x065Fu) return 1;
  if (cp == 0x0670u) return 1;
  if (cp >= 0x1AB0u && cp <= 0x1AFFu) return 1;
  if (cp >= 0x1DC0u && cp <= 0x1DFFu) return 1;
  if (cp >= 0x20D0u && cp <= 0x20FFu) return 1;
  if (cp >= 0xFE00u && cp <= 0xFE0Fu) return 1; /* variation selectors */
  if (cp >= 0xFE20u && cp <= 0xFE2Fu) return 1;
  if (cp >= 0x1F3FBu && cp <= 0x1F3FFu) return 1; /* emoji skin tone modifiers */
  return 0;
}

int capy_unicode_is_rtl(uint32_t cp) {
  if (cp >= 0x0590u && cp <= 0x05FFu) return 1; /* Hebrew */
  if (cp >= 0x0600u && cp <= 0x06FFu) return 1; /* Arabic */
  if (cp >= 0x0750u && cp <= 0x077Fu) return 1; /* Arabic Supplement */
  if (cp >= 0x08A0u && cp <= 0x08FFu) return 1; /* Arabic Extended-A */
  if (cp >= 0xFB50u && cp <= 0xFDFFu) return 1; /* Arabic Pres. Forms-A */
  if (cp >= 0xFE70u && cp <= 0xFEFFu) return 1; /* Arabic Pres. Forms-B */
  return 0;
}

static int ts_is_strong_ltr(uint32_t cp) {
  if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) return 1;
  if (cp >= 0x00C0u && cp <= 0x024Fu) return 1; /* Latin Extended */
  if (cp >= 0x0370u && cp <= 0x052Fu) return 1; /* Greek / Cyrillic */
  if (cp >= 0x3040u && cp <= 0x9FFFu) return 1; /* CJK / Kana */
  if (cp >= 0xAC00u && cp <= 0xD7AFu) return 1; /* Hangul */
  return 0;
}

int capy_unicode_is_wide(uint32_t cp) {
  if (cp >= 0x1100u && cp <= 0x115Fu) return 1;
  if (cp >= 0x2E80u && cp <= 0x303Eu) return 1;
  if (cp >= 0x3040u && cp <= 0xA4CFu) return 1;
  if (cp >= 0xAC00u && cp <= 0xD7A3u) return 1;
  if (cp >= 0xF900u && cp <= 0xFAFFu) return 1;
  if (cp >= 0xFE10u && cp <= 0xFE6Fu) return 1;
  if (cp >= 0xFF01u && cp <= 0xFF60u) return 1;
  if (cp >= 0x1F300u && cp <= 0x1FAFFu) return 1; /* Emoji */
  if (cp >= 0x20000u && cp <= 0x2FFFDu) return 1;
  return 0;
}

struct ts_compose_entry {
  uint16_t base;
  uint16_t comb;
  uint16_t out;
};

static const struct ts_compose_entry k_compose_pt[] = {
    {'A', 0x0300u, 0x00C0u}, {'A', 0x0301u, 0x00C1u}, {'A', 0x0302u, 0x00C2u},
    {'A', 0x0303u, 0x00C3u}, {'A', 0x0308u, 0x00C4u}, {'A', 0x030Au, 0x00C5u},
    {'C', 0x0327u, 0x00C7u},
    {'E', 0x0300u, 0x00C8u}, {'E', 0x0301u, 0x00C9u}, {'E', 0x0302u, 0x00CAu},
    {'E', 0x0308u, 0x00CBu},
    {'I', 0x0300u, 0x00CCu}, {'I', 0x0301u, 0x00CDu}, {'I', 0x0302u, 0x00CEu},
    {'I', 0x0308u, 0x00CFu},
    {'N', 0x0303u, 0x00D1u},
    {'O', 0x0300u, 0x00D2u}, {'O', 0x0301u, 0x00D3u}, {'O', 0x0302u, 0x00D4u},
    {'O', 0x0303u, 0x00D5u}, {'O', 0x0308u, 0x00D6u},
    {'U', 0x0300u, 0x00D9u}, {'U', 0x0301u, 0x00DAu}, {'U', 0x0302u, 0x00DBu},
    {'U', 0x0308u, 0x00DCu},
    {'Y', 0x0301u, 0x00DDu},
    {'a', 0x0300u, 0x00E0u}, {'a', 0x0301u, 0x00E1u}, {'a', 0x0302u, 0x00E2u},
    {'a', 0x0303u, 0x00E3u}, {'a', 0x0308u, 0x00E4u}, {'a', 0x030Au, 0x00E5u},
    {'c', 0x0327u, 0x00E7u},
    {'e', 0x0300u, 0x00E8u}, {'e', 0x0301u, 0x00E9u}, {'e', 0x0302u, 0x00EAu},
    {'e', 0x0308u, 0x00EBu},
    {'i', 0x0300u, 0x00ECu}, {'i', 0x0301u, 0x00EDu}, {'i', 0x0302u, 0x00EEu},
    {'i', 0x0308u, 0x00EFu},
    {'n', 0x0303u, 0x00F1u},
    {'o', 0x0300u, 0x00F2u}, {'o', 0x0301u, 0x00F3u}, {'o', 0x0302u, 0x00F4u},
    {'o', 0x0303u, 0x00F5u}, {'o', 0x0308u, 0x00F6u},
    {'u', 0x0300u, 0x00F9u}, {'u', 0x0301u, 0x00FAu}, {'u', 0x0302u, 0x00FBu},
    {'u', 0x0308u, 0x00FCu},
    {'y', 0x0301u, 0x00FDu}, {'y', 0x0308u, 0x00FFu},
};

uint32_t capy_unicode_compose_pair(uint32_t base, uint32_t comb) {
  size_t i;
  if (base > 0xFFFFu || comb > 0xFFFFu) return 0u;
  for (i = 0u; i < sizeof(k_compose_pt) / sizeof(k_compose_pt[0]); ++i) {
    if (k_compose_pt[i].base == base && k_compose_pt[i].comb == comb) {
      return k_compose_pt[i].out;
    }
  }
  return 0u;
}

int capy_text_next_cluster(const char *utf8, size_t utf8_len,
                           size_t *byte_pos, uint32_t *utf16_pos,
                           struct capy_text_cluster *out) {
  size_t start_b;
  uint32_t start_u16;
  uint32_t base;
  uint32_t display;
  uint32_t u16_len;
  uint8_t has_comb = 0u;
  uint8_t has_zwj = 0u;

  if (!utf8 || !byte_pos || !out || *byte_pos >= utf8_len) return 0;
  start_b = *byte_pos;
  start_u16 = utf16_pos ? *utf16_pos : 0u;
  base = capy_utf8_decode_next(utf8, utf8_len, byte_pos);
  display = base;
  u16_len = capy_unicode_utf16_len(base);

  while (*byte_pos < utf8_len) {
    size_t peek = *byte_pos;
    uint32_t next = capy_utf8_decode_next(utf8, utf8_len, &peek);
    if (capy_unicode_is_combining(next)) {
      uint32_t comp = capy_unicode_compose_pair(display, next);
      if (comp != 0u) display = comp;
      has_comb = 1u;
      *byte_pos = peek;
      u16_len += capy_unicode_utf16_len(next);
      continue;
    }
    if (next == TS_ZWJ && peek < utf8_len) {
      size_t peek2 = peek;
      uint32_t joined = capy_utf8_decode_next(utf8, utf8_len, &peek2);
      has_zwj = 1u;
      *byte_pos = peek2;
      u16_len += capy_unicode_utf16_len(next) + capy_unicode_utf16_len(joined);
      continue;
    }
    break;
  }

  out->byte_off = (uint32_t)start_b;
  out->byte_len = (uint32_t)(*byte_pos - start_b);
  out->utf16_off = start_u16;
  out->utf16_len = u16_len;
  out->display_cp = display;
  out->is_rtl = (uint8_t)capy_unicode_is_rtl(base);
  out->is_combining_seq = has_comb;
  out->is_zwj_seq = has_zwj;
  out->reserved = 0u;
  if (utf16_pos) *utf16_pos += u16_len;
  return 1;
}

size_t capy_text_cluster_step(const char *utf8, size_t utf8_len,
                              size_t byte_pos, int dir) {
  size_t cur = 0u;
  size_t prev = 0u;
  uint32_t u16 = 0u;
  struct capy_text_cluster cl;
  if (!utf8 || utf8_len == 0u) return 0u;
  if (byte_pos > utf8_len) byte_pos = utf8_len;
  if (dir >= 0) {
    while (capy_text_next_cluster(utf8, utf8_len, &cur, &u16, &cl)) {
      if ((size_t)cl.byte_off + cl.byte_len > byte_pos) {
        return (size_t)cl.byte_off + cl.byte_len;
      }
    }
    return utf8_len;
  }
  while (capy_text_next_cluster(utf8, utf8_len, &cur, &u16, &cl)) {
    if ((size_t)cl.byte_off >= byte_pos) return prev;
    prev = cl.byte_off;
    if ((size_t)cl.byte_off + cl.byte_len >= byte_pos) return prev;
  }
  return prev;
}

uint8_t capy_text_detect_base_dir(const char *utf8, size_t utf8_len) {
  size_t pos = 0u;
  if (!utf8) return CAPY_TEXT_DIR_LTR;
  while (pos < utf8_len) {
    uint32_t cp = capy_utf8_decode_next(utf8, utf8_len, &pos);
    if (capy_unicode_is_rtl(cp)) return CAPY_TEXT_DIR_RTL;
    if (ts_is_strong_ltr(cp)) return CAPY_TEXT_DIR_LTR;
  }
  return CAPY_TEXT_DIR_LTR;
}

uint32_t capy_text_zoom_size_q6(uint32_t css_px, uint32_t zoom_pct) {
  uint64_t sz = (css_px > 0u) ? (uint64_t)css_px : 14u;
  uint64_t z = (zoom_pct > 0u) ? (uint64_t)zoom_pct : 100u;
  uint64_t q6 = (sz * z * 64u + 50u) / 100u;
  if (q6 < 64u) q6 = 64u;
  if (q6 > 65536u) q6 = 65536u;
  return (uint32_t)q6;
}

static int32_t ts_default_adv_q6(uint32_t cp,
                                 const struct capy_font_style_desc *style,
                                 uint8_t *is_fallback, uint8_t *is_missing,
                                 void *ctx) {
  uint32_t sz_q6 = (style && style->size_q6 > 0u) ? style->size_q6 : (14u * 64u);
  int32_t base;
  (void)ctx;
  if (is_fallback) *is_fallback = 0u;
  if (is_missing) *is_missing = 0u;
  if (cp == ' ' || cp == 0xA0u) return (int32_t)((sz_q6 * 27u) / 100u);
  if (capy_unicode_is_wide(cp)) return (int32_t)sz_q6;
  if (cp == 'i' || cp == 'l' || cp == 'I' || cp == '.' || cp == ',' || cp == ':') {
    base = (int32_t)((sz_q6 * 25u) / 100u);
  } else if (cp == 'm' || cp == 'M' || cp == 'w' || cp == 'W') {
    base = (int32_t)((sz_q6 * 78u) / 100u);
  } else {
    base = (int32_t)((sz_q6 * 54u) / 100u);
  }
  if (style && style->weight >= 600u) base += (int32_t)(sz_q6 / 28u);
  return base > 0 ? base : 1;
}

static void ts_reverse_glyphs(struct capy_shaped_glyph *arr, size_t a, size_t b) {
  while (a < b) {
    struct capy_shaped_glyph tmp = arr[a];
    arr[a] = arr[b];
    arr[b] = tmp;
    a++;
    b--;
  }
}

int capy_text_shape_run(const char *utf8, size_t utf8_len,
                        const struct capy_font_style_desc *style,
                        capy_glyph_advance_q6_fn advance_fn, void *adv_ctx,
                        struct capy_shaped_glyph *out_glyphs, size_t out_cap,
                        struct capy_text_run_metrics *out_metrics) {
  struct capy_font_style_desc def_style;
  struct capy_shaped_glyph scratch[TS_MAX_STACK_CLUSTERS];
  struct capy_shaped_glyph *buf = NULL;
  size_t cap = 0u;
  size_t pos = 0u;
  uint32_t u16 = 0u;
  size_t count = 0u;
  uint8_t base_dir;
  uint8_t has_rtl = 0u;
  uint8_t used_fb = 0u;
  uint8_t missing = 0u;
  int32_t total_w = 0;

  if (!style) {
    memset(&def_style, 0, sizeof(def_style));
    def_style.size_q6 = 14u * 64u;
    def_style.weight = 400u;
    style = &def_style;
  }
  if (!advance_fn) advance_fn = ts_default_adv_q6;
  if (out_glyphs && out_cap > 0u) {
    buf = out_glyphs;
    cap = out_cap;
  } else {
    buf = scratch;
    cap = TS_MAX_STACK_CLUSTERS;
  }

  base_dir = (utf8 && utf8_len > 0u)
                 ? capy_text_detect_base_dir(utf8, utf8_len)
                 : CAPY_TEXT_DIR_LTR;

  while (utf8 && pos < utf8_len) {
    struct capy_text_cluster cl;
    uint8_t fb = 0u, miss = 0u;
    int32_t adv;
    if (!capy_text_next_cluster(utf8, utf8_len, &pos, &u16, &cl)) break;
    adv = advance_fn(cl.display_cp, style, &fb, &miss, adv_ctx);
    if (adv < 0) adv = 0;
    if (cl.is_rtl) has_rtl = 1u;
    if (fb) used_fb = 1u;
    if (miss) missing = 1u;
    total_w += adv;
    if (count < cap) {
      struct capy_shaped_glyph *g = &buf[count++];
      g->codepoint = cl.display_cp;
      g->cluster_byte = cl.byte_off;
      g->cluster_utf16 = cl.utf16_off;
      g->cluster_len_bytes = cl.byte_len;
      g->advance_q6 = adv;
      g->offset_x_q6 = 0;
      g->offset_y_q6 = 0;
      g->direction = cl.is_rtl ? CAPY_TEXT_DIR_RTL : base_dir;
      /* Neutral ASCII digits/punctuation inside LTR run stay LTR. */
      if (!cl.is_rtl && (ts_is_strong_ltr(cl.display_cp) ||
                         (cl.display_cp >= '0' && cl.display_cp <= '9'))) {
        g->direction = CAPY_TEXT_DIR_LTR;
      }
      g->is_fallback = fb;
      g->is_missing = miss;
      g->reserved = 0u;
    } else if (out_glyphs && out_cap > 0u) {
      count++;
    }
  }

  /* Simplified UAX #9 L2 visual reordering on the output slice. */
  if (has_rtl && count > 1u && count <= cap) {
    if (base_dir == CAPY_TEXT_DIR_RTL) {
      size_t i = 0u;
      ts_reverse_glyphs(buf, 0u, count - 1u);
      /* Restore embedded LTR runs (ASCII/digits) to left-to-right order. */
      while (i < count) {
        if (buf[i].direction == CAPY_TEXT_DIR_LTR) {
          size_t j = i;
          while (j + 1u < count && buf[j + 1u].direction == CAPY_TEXT_DIR_LTR) {
            j++;
          }
          if (j > i) ts_reverse_glyphs(buf, i, j);
          i = j + 1u;
        } else {
          i++;
        }
      }
    } else {
      size_t i = 0u;
      while (i < count) {
        if (buf[i].direction == CAPY_TEXT_DIR_RTL) {
          size_t j = i;
          while (j + 1u < count && buf[j + 1u].direction == CAPY_TEXT_DIR_RTL) {
            j++;
          }
          if (j > i) ts_reverse_glyphs(buf, i, j);
          i = j + 1u;
        } else {
          i++;
        }
      }
    }
  }

  if (out_metrics) {
    uint32_t sz_q6 = style->size_q6 ? style->size_q6 : (14u * 64u);
    out_metrics->width_q6 = total_w;
    out_metrics->ascent_q6 = (int32_t)((sz_q6 * 88u) / 100u);
    out_metrics->descent_q6 = (int32_t)((sz_q6 * 24u) / 100u);
    out_metrics->line_height_q6 = (int32_t)((sz_q6 * 135u) / 100u);
    out_metrics->glyph_count = (uint32_t)count;
    out_metrics->base_direction = base_dir;
    out_metrics->has_rtl = has_rtl;
    out_metrics->used_fallback = used_fb;
    out_metrics->missing_glyphs = missing;
  }
  return 0;
}

size_t capy_text_x_to_cluster_byte(const struct capy_shaped_glyph *glyphs,
                                   size_t glyph_count, size_t utf8_len,
                                   int32_t x_q6) {
  int32_t pen = 0;
  size_t i;
  if (!glyphs || glyph_count == 0u || x_q6 <= 0) return 0u;
  for (i = 0u; i < glyph_count; ++i) {
    int32_t adv = glyphs[i].advance_q6;
    int32_t mid = pen + adv / 2;
    if (x_q6 < mid) {
      return glyphs[i].direction == CAPY_TEXT_DIR_RTL
                 ? (size_t)glyphs[i].cluster_byte + glyphs[i].cluster_len_bytes
                 : (size_t)glyphs[i].cluster_byte;
    }
    if (x_q6 < pen + adv) {
      return glyphs[i].direction == CAPY_TEXT_DIR_RTL
                 ? (size_t)glyphs[i].cluster_byte
                 : (size_t)glyphs[i].cluster_byte + glyphs[i].cluster_len_bytes;
    }
    pen += adv;
  }
  return utf8_len;
}

int32_t capy_text_byte_to_x_q6(const struct capy_shaped_glyph *glyphs,
                               size_t glyph_count, size_t byte_pos) {
  int32_t pen = 0;
  size_t i;
  if (!glyphs || glyph_count == 0u) return 0;
  for (i = 0u; i < glyph_count; ++i) {
    size_t gs = glyphs[i].cluster_byte;
    size_t ge = gs + glyphs[i].cluster_len_bytes;
    if (byte_pos == gs) {
      return glyphs[i].direction == CAPY_TEXT_DIR_RTL ? (pen + glyphs[i].advance_q6) : pen;
    }
    if (byte_pos == ge) {
      return glyphs[i].direction == CAPY_TEXT_DIR_RTL ? pen : (pen + glyphs[i].advance_q6);
    }
    pen += glyphs[i].advance_q6;
  }
  return pen;
}
