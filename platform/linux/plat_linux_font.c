/*
 * Linux PAL FreeType2 font manager & glyph rasterizer.
 *
 * Uses Noto Sans (Regular/Bold/Italic/BoldItalic), DejaVu Sans Mono, and
 * automatic script fallback faces (Arabic with contextual joining, Hebrew,
 * Devanagari, Bengali, Thai, CJK SC/JP/TC/KR, Symbols, DejaVu Sans).
 * Consumes CapyBrowser's portable UTF-8 / NFC / grapheme / bidi shaping core
 * (`src/text/text_shape.h`).
 */
#define _POSIX_C_SOURCE 200809L

#include "plat_linux_internal.h"
#include "text_shape.h"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H
#include FT_SYNTHESIS_H

#include <stdlib.h>
#include <string.h>

#define MAX_FACES 20u
#define GLYPH_CACHE_CAP 2048u

enum face_slot {
  FACE_REG = 0,
  FACE_BOLD,
  FACE_ITALIC,
  FACE_BOLD_ITALIC,
  FACE_MONO,
  FACE_MONO_BOLD,
  FACE_FALLBACK_START
};

struct glyph_entry {
  uint8_t used;
  uint8_t face_idx;
  uint16_t size_px;
  uint32_t glyph_index;
  int16_t left;
  int16_t top;
  uint16_t width;
  uint16_t rows;
  int32_t advance_q6;
  uint8_t *alpha;
};

struct capy_linux_font_state {
  FT_Library ft;
  FT_Face faces[MAX_FACES];
  uint32_t face_cur_size[MAX_FACES];
  size_t face_count;
  struct glyph_entry cache[GLYPH_CACHE_CAP];
};

static const char *const g_primary_paths[FACE_FALLBACK_START] = {
    "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
    "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",
    "/usr/share/fonts/truetype/noto/NotoSans-Italic.ttf",
    "/usr/share/fonts/truetype/noto/NotoSans-BoldItalic.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
};

static const char *const g_fallback_paths[] = {
    "/usr/share/fonts/truetype/noto/NotoNaskhArabic-Regular.ttf",
    "/usr/share/fonts/truetype/noto/NotoSansArabic-Regular.ttf",
    "/usr/share/fonts/truetype/noto/NotoSansHebrew-Regular.ttf",
    "/usr/share/fonts/truetype/noto/NotoSansDevanagari-Regular.ttf",
    "/usr/share/fonts/truetype/noto/NotoSansBengali-Regular.ttf",
    "/usr/share/fonts/truetype/noto/NotoSansThai-Regular.ttf",
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
    "/usr/share/fonts/truetype/noto/NotoSansSymbols-Regular.ttf",
    "/usr/share/fonts/truetype/noto/NotoSansSymbols2-Regular.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
};

/* Arabic Presentation Forms-B table: U+0621..U+064A -> [iso, fin, ini, med]. */
struct arabic_form {
  uint16_t iso, fin, ini, med;
};

static const struct arabic_form g_arabic_forms[0x4Au - 0x21u + 1u] = {
    {0xFE80, 0xFE80, 0x0000, 0x0000}, /* 0621 hamza */
    {0xFE81, 0xFE82, 0x0000, 0x0000}, /* 0622 alef madda */
    {0xFE83, 0xFE84, 0x0000, 0x0000}, /* 0623 alef hamza above */
    {0xFE85, 0xFE86, 0x0000, 0x0000}, /* 0624 waw hamza */
    {0xFE87, 0xFE88, 0x0000, 0x0000}, /* 0625 alef hamza below */
    {0xFE89, 0xFE8A, 0xFE8B, 0xFE8C}, /* 0626 yeh hamza */
    {0xFE8D, 0xFE8E, 0x0000, 0x0000}, /* 0627 alef */
    {0xFE8F, 0xFE90, 0xFE91, 0xFE92}, /* 0628 beh */
    {0xFE93, 0xFE94, 0x0000, 0x0000}, /* 0629 teh marbuta */
    {0xFE95, 0xFE96, 0xFE97, 0xFE98}, /* 062A teh */
    {0xFE99, 0xFE9A, 0xFE9B, 0xFE9C}, /* 062B theh */
    {0xFE9D, 0xFE9E, 0xFE9F, 0xFEA0}, /* 062C jeem */
    {0xFEA1, 0xFEA2, 0xFEA3, 0xFEA4}, /* 062D hah */
    {0xFEA5, 0xFEA6, 0xFEA7, 0xFEA8}, /* 062E khah */
    {0xFEA9, 0xFEAA, 0x0000, 0x0000}, /* 062F dal */
    {0xFEAB, 0xFEAC, 0x0000, 0x0000}, /* 0630 thal */
    {0xFEAD, 0xFEAE, 0x0000, 0x0000}, /* 0631 reh */
    {0xFEAF, 0xFEB0, 0x0000, 0x0000}, /* 0632 zain */
    {0xFEB1, 0xFEB2, 0xFEB3, 0xFEB4}, /* 0633 seen */
    {0xFEB5, 0xFEB6, 0xFEB7, 0xFEB8}, /* 0634 sheen */
    {0xFEB9, 0xFEBA, 0xFEBB, 0xFEBC}, /* 0635 sad */
    {0xFEBD, 0xFEBE, 0xFEBF, 0xFEC0}, /* 0636 dad */
    {0xFEC1, 0xFEC2, 0xFEC3, 0xFEC4}, /* 0637 tah */
    {0xFEC5, 0xFEC6, 0xFEC7, 0xFEC8}, /* 0638 zah */
    {0xFEC9, 0xFECA, 0xFECB, 0xFECC}, /* 0639 ain */
    {0xFECD, 0xFECE, 0xFECF, 0xFED0}, /* 063A ghain */
    {0x0000, 0x0000, 0x0000, 0x0000}, /* 063B */
    {0x0000, 0x0000, 0x0000, 0x0000}, /* 063C */
    {0x0000, 0x0000, 0x0000, 0x0000}, /* 063D */
    {0x0000, 0x0000, 0x0000, 0x0000}, /* 063E */
    {0x0000, 0x0000, 0x0000, 0x0000}, /* 063F */
    {0x0640, 0x0640, 0x0640, 0x0640}, /* 0640 tatweel */
    {0xFED1, 0xFED2, 0xFED3, 0xFED4}, /* 0641 feh */
    {0xFED5, 0xFED6, 0xFED7, 0xFED8}, /* 0642 qaf */
    {0xFED9, 0xFEDA, 0xFEDB, 0xFEDC}, /* 0643 kaf */
    {0xFEDD, 0xFEDE, 0xFEDF, 0xFEE0}, /* 0644 lam */
    {0xFEE1, 0xFEE2, 0xFEE3, 0xFEE4}, /* 0645 meem */
    {0xFEE5, 0xFEE6, 0xFEE7, 0xFEE8}, /* 0646 noon */
    {0xFEE9, 0xFEEA, 0xFEEB, 0xFEEC}, /* 0647 heh */
    {0xFEED, 0xFEEE, 0x0000, 0x0000}, /* 0648 waw */
    {0xFEEF, 0xFEF0, 0x0000, 0x0000}, /* 0649 alef maksura */
    {0xFEF1, 0xFEF2, 0xFEF3, 0xFEF4}, /* 064A yeh */
};

static int ar_in_table(uint32_t cp) {
  return cp >= 0x0621u && cp <= 0x064Au &&
         g_arabic_forms[cp - 0x0621u].iso != 0u;
}

static int ar_joins_left(uint32_t cp) {
  if (!ar_in_table(cp)) return 0;
  return g_arabic_forms[cp - 0x0621u].ini != 0u;
}

static int ar_joins_right(uint32_t cp) {
  if (!ar_in_table(cp)) return 0;
  return g_arabic_forms[cp - 0x0621u].fin != 0u;
}

static int is_ar_diacritic(uint32_t cp) {
  return (cp >= 0x0610u && cp <= 0x061Au) ||
         (cp >= 0x064Bu && cp <= 0x065Fu) || cp == 0x0670u;
}

static uint32_t ar_lam_alef(uint32_t alef, int join_prev) {
  if (alef == 0x0622u) return join_prev ? 0xFEF6u : 0xFEF5u;
  if (alef == 0x0623u) return join_prev ? 0xFEF8u : 0xFEF7u;
  if (alef == 0x0625u) return join_prev ? 0xFEFAu : 0xFEF9u;
  if (alef == 0x0627u) return join_prev ? 0xFEFCu : 0xFEFBu;
  return 0u;
}

static uint32_t ar_shape_cp(uint32_t cp, int join_prev, int join_next) {
  const struct arabic_form *af;
  if (!ar_in_table(cp)) return cp;
  af = &g_arabic_forms[cp - 0x0621u];
  if (join_prev && join_next && af->med) return af->med;
  if (join_next && af->ini) return af->ini;
  if (join_prev && af->fin) return af->fin;
  return af->iso;
}

/* Shape Arabic Presentation Forms-B & lam-alef ligatures inside visual RTL
 * runs (logical prev = idx+1, logical next = idx-1). Snapshots original
 * codepoints before rewriting so neighbors are never read after mutation. */
static void shape_arabic_logical(struct capy_shaped_glyph *glyphs, size_t *nio) {
  size_t n = *nio, i, w = 0u;
  uint32_t s_orig[256];
  uint8_t s_drop[256];
  uint32_t *orig = s_orig;
  uint8_t *drop = s_drop;
  int heap = 0, any_ar = 0;
  if (n == 0u) return;
  if (n > 256u) {
    orig = (uint32_t *)malloc(n * sizeof(uint32_t));
    drop = (uint8_t *)malloc(n * sizeof(uint8_t));
    if (!orig || !drop) { free(orig); free(drop); return; }
    heap = 1;
  }
  for (i = 0u; i < n; ++i) {
    orig[i] = glyphs[i].codepoint;
    drop[i] = 0u;
    if (orig[i] >= 0x0621u && orig[i] <= 0x064Au) any_ar = 1;
  }
  if (!any_ar) {
    if (heap) { free(orig); free(drop); }
    return;
  }
  i = 0u;
  while (i < n) {
    size_t s, e, k;
    if (glyphs[i].direction != CAPY_TEXT_DIR_RTL) { i++; continue; }
    s = i;
    while (i < n && glyphs[i].direction == CAPY_TEXT_DIR_RTL) i++;
    e = i - 1u;
    for (k = e + 1u; k > s; ) {
      size_t idx = --k;
      uint32_t cp = orig[idx];
      size_t prev_i = idx + 1u, next_i = idx;
      int jp = 0, jn = 0;
      if (drop[idx] || is_ar_diacritic(cp) || !ar_in_table(cp)) continue;
      while (prev_i <= e && (drop[prev_i] || is_ar_diacritic(orig[prev_i])))
        prev_i++;
      if (prev_i <= e && ar_joins_left(orig[prev_i])) jp = 1;
      while (next_i > s && is_ar_diacritic(orig[next_i - 1u])) next_i--;
      if (next_i > s && ar_joins_right(orig[next_i - 1u])) jn = 1;
      if (cp == 0x0644u && next_i > s) {
        uint32_t lig = ar_lam_alef(orig[next_i - 1u], jp);
        if (lig != 0u) {
          glyphs[idx].codepoint = lig;
          drop[next_i - 1u] = 1u;
          continue;
        }
      }
      glyphs[idx].codepoint = ar_shape_cp(cp, jp, jn);
    }
  }
  for (i = 0u; i < n; ++i) {
    if (drop[i]) continue;
    if (w != i) glyphs[w] = glyphs[i];
    w++;
  }
  *nio = w;
  if (heap) { free(orig); free(drop); }
}

void plat_linux_font_destroy(struct capy_linux_font_state *f) {
  size_t i;
  if (!f) return;
  for (i = 0u; i < GLYPH_CACHE_CAP; ++i) {
    free(f->cache[i].alpha);
    f->cache[i].alpha = NULL;
  }
  for (i = 0u; i < MAX_FACES; ++i) {
    if (f->faces[i]) {
      FT_Done_Face(f->faces[i]);
      f->faces[i] = NULL;
    }
  }
  if (f->ft) FT_Done_FreeType(f->ft);
  free(f);
}

int capy_plat_font_init(struct capy_platform *plat) {
  struct capy_linux_font_state *f;
  size_t i;
  if (!plat) return -1;
  if (plat->font) return 0;
  f = (struct capy_linux_font_state *)calloc(1u, sizeof(*f));
  if (!f) return -1;
  if (FT_Init_FreeType(&f->ft) != 0) {
    free(f);
    return -1;
  }
  for (i = 0u; i < FACE_FALLBACK_START; ++i) {
    if (FT_New_Face(f->ft, g_primary_paths[i], 0, &f->faces[i]) != 0) {
      f->faces[i] = NULL;
    }
  }
  /* If NotoSans-Regular missing, fall back to DejaVuSans as slot 0. */
  if (!f->faces[FACE_REG]) {
    if (FT_New_Face(f->ft, "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                    0, &f->faces[FACE_REG]) != 0) {
      plat_linux_font_destroy(f);
      return -1;
    }
  }
  f->face_count = FACE_FALLBACK_START;
  for (i = 0u; i < sizeof(g_fallback_paths) / sizeof(g_fallback_paths[0]); ++i) {
    if (f->face_count >= MAX_FACES) break;
    if (FT_New_Face(f->ft, g_fallback_paths[i], 0,
                    &f->faces[f->face_count]) == 0) {
      f->face_count++;
    }
  }
  plat->font = f;
  return 0;
}

static size_t pick_primary_face(const struct capy_linux_font_state *f,
                                int bold, int italic, int mono) {
  if (mono) {
    if (bold && f->faces[FACE_MONO_BOLD]) return FACE_MONO_BOLD;
    if (f->faces[FACE_MONO]) return FACE_MONO;
  }
  if (bold && italic && f->faces[FACE_BOLD_ITALIC]) return FACE_BOLD_ITALIC;
  if (bold && f->faces[FACE_BOLD]) return FACE_BOLD;
  if (italic && f->faces[FACE_ITALIC]) return FACE_ITALIC;
  return FACE_REG;
}

static int resolve_glyph(struct capy_linux_font_state *f, uint32_t cp,
                         int bold, int italic, int mono,
                         size_t *out_face, uint32_t *out_gid,
                         uint8_t *is_fallback, uint8_t *is_missing) {
  size_t pref = pick_primary_face(f, bold, italic, mono);
  uint32_t gid;
  size_t i;
  if (f->faces[pref]) {
    gid = FT_Get_Char_Index(f->faces[pref], (FT_ULong)cp);
    if (gid != 0u) {
      *out_face = pref;
      *out_gid = gid;
      if (is_fallback) *is_fallback = 0u;
      if (is_missing) *is_missing = 0u;
      return 1;
    }
  }
  if (pref != FACE_REG && f->faces[FACE_REG]) {
    gid = FT_Get_Char_Index(f->faces[FACE_REG], (FT_ULong)cp);
    if (gid != 0u) {
      *out_face = FACE_REG;
      *out_gid = gid;
      if (is_fallback) *is_fallback = 1u;
      if (is_missing) *is_missing = 0u;
      return 1;
    }
  }
  for (i = FACE_FALLBACK_START; i < f->face_count; ++i) {
    if (!f->faces[i]) continue;
    gid = FT_Get_Char_Index(f->faces[i], (FT_ULong)cp);
    if (gid != 0u) {
      *out_face = i;
      *out_gid = gid;
      if (is_fallback) *is_fallback = 1u;
      if (is_missing) *is_missing = 0u;
      return 1;
    }
  }
  /* Use replacement U+FFFD or '?' before .notdef */
  if (cp != 0xFFFDu && f->faces[FACE_REG]) {
    gid = FT_Get_Char_Index(f->faces[FACE_REG], (FT_ULong)'?');
    if (gid != 0u) {
      *out_face = FACE_REG;
      *out_gid = gid;
      if (is_fallback) *is_fallback = 1u;
      if (is_missing) *is_missing = 1u;
      return 1;
    }
  }
  *out_face = pref;
  *out_gid = 0u;
  if (is_fallback) *is_fallback = 0u;
  if (is_missing) *is_missing = 1u;
  return 0;
}

static void ensure_face_size(struct capy_linux_font_state *f, size_t idx,
                             uint32_t size_px) {
  if (size_px < 6u) size_px = 6u;
  if (size_px > 128u) size_px = 128u;
  if (f->face_cur_size[idx] != size_px) {
    (void)FT_Set_Pixel_Sizes(f->faces[idx], 0u, size_px);
    f->face_cur_size[idx] = size_px;
  }
}

static uint32_t cache_hash(size_t face_idx, uint32_t size_px, uint32_t gid) {
  uint32_t h = (uint32_t)face_idx * 2654435761u;
  h ^= size_px * 40503u;
  h ^= gid * 2246822519u;
  return h & (GLYPH_CACHE_CAP - 1u);
}

static const struct glyph_entry *get_cached_glyph(
    struct capy_linux_font_state *f, size_t face_idx, uint32_t size_px,
    uint32_t gid) {
  uint32_t slot = cache_hash(face_idx, size_px, gid);
  struct glyph_entry *e = &f->cache[slot];
  FT_GlyphSlot gs;
  if (e->used && e->face_idx == (uint8_t)face_idx &&
      e->size_px == (uint16_t)size_px && e->glyph_index == gid) {
    return e;
  }
  ensure_face_size(f, face_idx, size_px);
  if (FT_Load_Glyph(f->faces[face_idx], gid, FT_LOAD_RENDER) != 0) {
    return NULL;
  }
  gs = f->faces[face_idx]->glyph;
  free(e->alpha);
  memset(e, 0, sizeof(*e));
  e->used = 1u;
  e->face_idx = (uint8_t)face_idx;
  e->size_px = (uint16_t)size_px;
  e->glyph_index = gid;
  e->left = (int16_t)gs->bitmap_left;
  e->top = (int16_t)gs->bitmap_top;
  e->width = (uint16_t)gs->bitmap.width;
  e->rows = (uint16_t)gs->bitmap.rows;
  e->advance_q6 = (int32_t)gs->advance.x;
  if (e->width > 0u && e->rows > 0u && gs->bitmap.buffer) {
    size_t sz = (size_t)e->width * (size_t)e->rows;
    e->alpha = (uint8_t *)malloc(sz);
    if (e->alpha) {
      uint16_t r;
      for (r = 0u; r < e->rows; ++r) {
        const uint8_t *src =
            gs->bitmap.buffer + (size_t)r * (size_t)abs(gs->bitmap.pitch);
        if (gs->bitmap.pixel_mode == FT_PIXEL_MODE_GRAY) {
          memcpy(e->alpha + (size_t)r * e->width, src, e->width);
        } else if (gs->bitmap.pixel_mode == FT_PIXEL_MODE_MONO) {
          uint16_t c;
          for (c = 0u; c < e->width; ++c) {
            e->alpha[(size_t)r * e->width + c] =
                ((src[c >> 3] >> (7u - (c & 7u))) & 1u) ? 255u : 0u;
          }
        } else {
          memset(e->alpha + (size_t)r * e->width, 0, e->width);
        }
      }
    }
  }
  return e;
}

struct adv_ctx {
  struct capy_linux_font_state *f;
};

static int32_t ft_advance_cb(uint32_t cp,
                             const struct capy_font_style_desc *style,
                             uint8_t *is_fallback, uint8_t *is_missing,
                             void *ctx) {
  struct adv_ctx *ac = (struct adv_ctx *)ctx;
  uint32_t px = style->size_q6 / 64u;
  int bold = style->weight >= 600u;
  int italic = style->italic != 0u;
  int mono = (strcmp(style->family, "monospace") == 0);
  size_t fi = 0u;
  uint32_t gid = 0u;
  const struct glyph_entry *e;
  if (px < 6u) px = 14u;
  resolve_glyph(ac->f, cp, bold, italic, mono, &fi, &gid,
                is_fallback, is_missing);
  e = get_cached_glyph(ac->f, fi, px, gid);
  if (!e) return (int32_t)(px * 32u);
  return e->advance_q6;
}

uint32_t capy_plat_font_ascent_px(struct capy_platform *plat,
                                  uint32_t size_px) {
  if (size_px == 0u) size_px = 14u;
  if (plat && !plat->font) (void)capy_plat_font_init(plat);
  if (plat && plat->font && plat->font->faces[FACE_REG]) {
    ensure_face_size(plat->font, FACE_REG, size_px);
    int32_t asc = (int32_t)(plat->font->faces[FACE_REG]->size->metrics.ascender >> 6);
    if (asc > 0) return (uint32_t)asc;
  }
  return (size_t)size_px * 4u / 5u;
}

uint32_t capy_plat_font_line_height_px(struct capy_platform *plat,
                                       uint32_t size_px) {
  if (size_px == 0u) size_px = 14u;
  if (plat && !plat->font) (void)capy_plat_font_init(plat);
  if (plat && plat->font && plat->font->faces[FACE_REG]) {
    ensure_face_size(plat->font, FACE_REG, size_px);
    int32_t h = (int32_t)(plat->font->faces[FACE_REG]->size->metrics.height >> 6);
    if (h >= (int32_t)size_px) return (uint32_t)h;
  }
  return (size_px * 135u + 99u) / 100u;
}

int capy_plat_font_metrics_q6(struct capy_platform *plat,
                              const struct capy_font_style_desc *style,
                              int32_t *ascent_q6, int32_t *descent_q6,
                              int32_t *line_height_q6) {
  uint32_t px = (style && style->size_q6 >= 64u) ? (style->size_q6 / 64u) : 14u;
  if (!plat || (!plat->font && capy_plat_font_init(plat) != 0)) return -1;
  ensure_face_size(plat->font, FACE_REG, px);
  if (ascent_q6)
    *ascent_q6 = (int32_t)plat->font->faces[FACE_REG]->size->metrics.ascender;
  if (descent_q6)
    *descent_q6 = (int32_t)(-plat->font->faces[FACE_REG]->size->metrics.descender);
  if (line_height_q6)
    *line_height_q6 = (int32_t)plat->font->faces[FACE_REG]->size->metrics.height;
  return 0;
}

int capy_plat_font_shape_text(struct capy_platform *plat,
                              const char *utf8, size_t utf8_len,
                              const struct capy_font_style_desc *style,
                              struct capy_shaped_glyph *out_glyphs,
                              size_t out_cap,
                              struct capy_text_run_metrics *out_metrics) {
  struct adv_ctx ac;
  int rc;
  if (!plat || (!plat->font && capy_plat_font_init(plat) != 0)) return -1;
  ac.f = plat->font;
  rc = capy_text_shape_run(utf8, utf8_len, style, ft_advance_cb, &ac,
                           out_glyphs, out_cap, out_metrics);
  if (rc == 0 && out_glyphs && out_metrics && out_metrics->has_rtl) {
    size_t n = out_metrics->glyph_count;
    if (n > out_cap) n = out_cap;
    shape_arabic_logical(out_glyphs, &n);
    out_metrics->glyph_count = (uint32_t)n;
  }
  return rc;
}

uint32_t capy_plat_font_measure_px(struct capy_platform *plat,
                                   const char *utf8, size_t len,
                                   uint32_t size_px, int bold, int mono) {
  struct capy_font_style_desc st;
  struct capy_text_run_metrics m;
  struct adv_ctx ac;
  if (!utf8 || len == 0u) return 0u;
  if (size_px == 0u) size_px = 14u;
  if (!plat || (!plat->font && capy_plat_font_init(plat) != 0)) {
    return (uint32_t)(len * (size_px * 55u / 100u));
  }
  memset(&st, 0, sizeof(st));
  if (mono) memcpy(st.family, "monospace", 10u);
  st.size_q6 = size_px * 64u;
  st.weight = bold ? 700u : 400u;
  ac.f = plat->font;
  /* Detect Arabic/RTL bytes (0xD8..0xDB) so measure matches shaped advances. */
  {
    int has_ar = 0;
    size_t i;
    for (i = 0u; i + 1u < len; ++i) {
      unsigned char b = (unsigned char)utf8[i];
      if (b == 0xD8u || b == 0xD9u) { has_ar = 1; break; }
    }
    if (has_ar) {
      struct capy_shaped_glyph sg[256];
      struct capy_shaped_glyph *buf = sg;
      size_t cap = 256u, cnt;
      int heap = 0;
      int32_t tot_q6 = 0;
      if (len > 256u) {
        buf = (struct capy_shaped_glyph *)malloc(len * sizeof(*buf));
        if (!buf) return 0u;
        cap = len;
        heap = 1;
      }
      if (capy_text_shape_run(utf8, len, &st, ft_advance_cb, &ac, buf, cap, &m) == 0) {
        cnt = m.glyph_count > cap ? cap : m.glyph_count;
        shape_arabic_logical(buf, &cnt);
        for (i = 0u; i < cnt; ++i) {
          size_t fi = 0u;
          uint32_t gid = 0u;
          const struct glyph_entry *e;
          resolve_glyph(plat->font, buf[i].codepoint, bold, 0, mono,
                        &fi, &gid, NULL, NULL);
          e = get_cached_glyph(plat->font, fi, size_px, gid);
          tot_q6 += e ? e->advance_q6 : buf[i].advance_q6;
        }
      }
      if (heap) free(buf);
      return (uint32_t)((tot_q6 + 63) >> 6);
    }
  }
  if (capy_text_shape_run(utf8, len, &st, ft_advance_cb, &ac, NULL, 0u, &m) != 0)
    return 0u;
  return (uint32_t)((m.width_q6 + 63) >> 6);
}

static void blend_glyph_alpha(uint32_t *dst, uint32_t dst_w, uint32_t dst_h,
                              int32_t gx, int32_t gy,
                              const struct glyph_entry *e,
                              const struct capy_font_draw_opts *opts) {
  uint16_t r, c;
  uint32_t fg_r = (opts->argb >> 16) & 0xFFu;
  uint32_t fg_g = (opts->argb >> 8) & 0xFFu;
  uint32_t fg_b = opts->argb & 0xFFu;
  uint32_t base_a = (((opts->argb >> 24) & 0xFFu) * opts->opacity + 127u) / 255u;
  if (!e->alpha || base_a == 0u) return;
  for (r = 0u; r < e->rows; ++r) {
    int32_t py = gy + (int32_t)r;
    uint32_t *line;
    if (py < opts->clip_y0 || py >= opts->clip_y1 ||
        py < 0 || py >= (int32_t)dst_h)
      continue;
    line = dst + (size_t)py * dst_w;
    for (c = 0u; c < e->width; ++c) {
      int32_t px = gx + (int32_t)c;
      uint32_t ga, a, inv, d, rr, gg, bb;
      if (px < opts->clip_x0 || px >= opts->clip_x1 ||
          px < 0 || px >= (int32_t)dst_w)
        continue;
      ga = e->alpha[(size_t)r * e->width + c];
      if (ga == 0u) continue;
      a = (ga * base_a + 127u) / 255u;
      if (a == 0u) continue;
      if (a >= 255u) {
        line[px] = 0xFF000000u | (fg_r << 16) | (fg_g << 8) | fg_b;
      } else {
        d = line[px];
        inv = 255u - a;
        rr = (fg_r * a + ((d >> 16) & 0xFFu) * inv + 127u) / 255u;
        gg = (fg_g * a + ((d >> 8) & 0xFFu) * inv + 127u) / 255u;
        bb = (fg_b * a + (d & 0xFFu) * inv + 127u) / 255u;
        line[px] = 0xFF000000u | (rr << 16) | (gg << 8) | bb;
      }
    }
  }
}

int32_t capy_plat_font_draw_utf8(struct capy_platform *plat,
                                 uint32_t *dst, uint32_t dst_w, uint32_t dst_h,
                                 int32_t x, int32_t y_top,
                                 const char *utf8, size_t len,
                                 const struct capy_font_draw_opts *opts) {
  struct capy_font_style_desc st;
  struct capy_text_run_metrics m;
  struct capy_shaped_glyph stack_g[128];
  struct capy_shaped_glyph *glyphs = stack_g;
  size_t gcap = 128u, count, i;
  int heap_g = 0;
  int32_t pen_q6 = x * 64;
  int32_t baseline_y;
  uint32_t size_px;
  struct adv_ctx ac;
  if (!plat || !dst || !utf8 || len == 0u || !opts) return 0;
  if (!plat->font && capy_plat_font_init(plat) != 0) return 0;
  size_px = opts->size_px ? opts->size_px : 14u;
  baseline_y = y_top + (int32_t)capy_plat_font_ascent_px(plat, size_px);

  memset(&st, 0, sizeof(st));
  if (opts->mono) memcpy(st.family, "monospace", 10u);
  st.size_q6 = size_px * 64u;
  st.weight = opts->bold ? 700u : 400u;
  st.italic = opts->italic ? 1u : 0u;
  ac.f = plat->font;

  if (len > 100u) {
    glyphs = (struct capy_shaped_glyph *)malloc(len * sizeof(*glyphs));
    if (!glyphs) return 0;
    gcap = len;
    heap_g = 1;
  }

  if (capy_text_shape_run(utf8, len, &st, ft_advance_cb, &ac,
                          glyphs, gcap, &m) == 0) {
    count = m.glyph_count;
    if (count > gcap) count = gcap;
    if (m.has_rtl) shape_arabic_logical(glyphs, &count);
    for (i = 0u; i < count; ++i) {
      uint32_t cp = opts->mask_password ? 0x2022u : glyphs[i].codepoint;
      size_t fi = 0u;
      uint32_t gid = 0u;
      const struct glyph_entry *e;
      if (cp == 0x0Au || cp == 0x0Du || cp == 0x200Cu || cp == 0x200Du)
        continue;
      resolve_glyph(plat->font, cp, opts->bold, opts->italic, opts->mono,
                    &fi, &gid, NULL, NULL);
      e = get_cached_glyph(plat->font, fi, size_px, gid);
      if (!e) continue;
      blend_glyph_alpha(dst, dst_w, dst_h,
                        (pen_q6 >> 6) + e->left, baseline_y - e->top,
                        e, opts);
      pen_q6 += e->advance_q6;
    }
  }
  if (heap_g) free(glyphs);
  return (pen_q6 >> 6) - x;
}
