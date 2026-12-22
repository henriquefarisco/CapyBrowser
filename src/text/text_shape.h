#ifndef CAPY_TEXT_SHAPE_H
#define CAPY_TEXT_SHAPE_H

/*
 * Portable freestanding C11 Unicode decoding, PT-BR/Latin combining
 * composition (NFC), grapheme cluster segmentation (incl. UTF-16 offsets and
 * ZWJ emoji sequences), simplified UAX #9 bidi run reordering, and 26.6
 * fixed-point text shaping/hit-testing shared by layout, selection, Canvas,
 * and rasterization (Etapa 16B / P06).
 */

#include <stddef.h>
#include <stdint.h>

#include "../adapter/host_adapter.h"

#define CAPY_TEXT_DIR_LTR 0u
#define CAPY_TEXT_DIR_RTL 1u

/* Decode one UTF-8 scalar from s[*pos..len). Invalid/overlong/surrogate/
 * truncated sequences advance safely and return U+FFFD. */
uint32_t capy_utf8_decode_next(const char *s, size_t len, size_t *pos);

/* UTF-16 code unit count for a Unicode scalar value (1 BMP, 2 supplementary). */
uint32_t capy_unicode_utf16_len(uint32_t cp);

/* Return 1 if cp is a Unicode combining mark / variation selector / ZWJ. */
int capy_unicode_is_combining(uint32_t cp);
int capy_unicode_is_rtl(uint32_t cp);
int capy_unicode_is_wide(uint32_t cp);

/* Attempt canonical NFC composition of (base, comb). Returns composed scalar,
 * or 0 if no canonical precomposed pair exists in the built-in table. */
uint32_t capy_unicode_compose_pair(uint32_t base, uint32_t comb);

/* Return 1 if a glyph callback reports exact coverage, or supply advance in
 * 26.6 fixed-point pixels (1/64 px). If is_missing != NULL, set to 1 when the
 * face lacks the glyph and will render .notdef. */
typedef int32_t (*capy_glyph_advance_q6_fn)(uint32_t cp,
                                            const struct capy_font_style_desc *style,
                                            uint8_t *is_fallback,
                                            uint8_t *is_missing,
                                            void *ctx);

struct capy_text_cluster {
  uint32_t byte_off;
  uint32_t byte_len;
  uint32_t utf16_off;
  uint32_t utf16_len;
  uint32_t display_cp;  /* composed primary scalar for glyph lookup */
  uint8_t is_rtl;
  uint8_t is_combining_seq;
  uint8_t is_zwj_seq;
  uint8_t reserved;
};

/* Segment next grapheme cluster starting at *byte_pos (updating *byte_pos and
 * *utf16_pos). Returns 1 if a cluster was produced, 0 at end of input. */
int capy_text_next_cluster(const char *utf8, size_t utf8_len,
                           size_t *byte_pos, uint32_t *utf16_pos,
                           struct capy_text_cluster *out);

/* Step caret left (-1) or right (+1) by whole grapheme cluster in logical
 * byte offset. Never lands inside a combining mark or ZWJ sequence. */
size_t capy_text_cluster_step(const char *utf8, size_t utf8_len,
                              size_t byte_pos, int dir);

/* Detect paragraph base direction (0 = LTR, 1 = RTL) from first strong char. */
uint8_t capy_text_detect_base_dir(const char *utf8, size_t utf8_len);

/* Scale a CSS pixel size by integer zoom percentage (100, 125, 200, ...) to
 * 26.6 fixed-point pixels. */
uint32_t capy_text_zoom_size_q6(uint32_t css_px, uint32_t zoom_pct);

/* Shape UTF-8 text into visual-order glyphs with cluster byte/UTF-16 offsets,
 * advances in 1/64 px, bidi run reordering, and aggregate run metrics.
 * If advance_fn is NULL, uses a deterministic portable metric fallback. */
int capy_text_shape_run(const char *utf8, size_t utf8_len,
                        const struct capy_font_style_desc *style,
                        capy_glyph_advance_q6_fn advance_fn, void *adv_ctx,
                        struct capy_shaped_glyph *out_glyphs, size_t out_cap,
                        struct capy_text_run_metrics *out_metrics);

/* Hit-test visual X coordinate (in 1/64 px) against shaped glyphs, returning
 * logical byte offset snapped to the nearest cluster edge (leading or trailing
 * edge depending on which half of the cluster was clicked). */
size_t capy_text_x_to_cluster_byte(const struct capy_shaped_glyph *glyphs,
                                   size_t glyph_count, size_t utf8_len,
                                   int32_t x_q6);

/* Compute visual X coordinate (1/64 px) for the caret at logical byte_pos. */
int32_t capy_text_byte_to_x_q6(const struct capy_shaped_glyph *glyphs,
                               size_t glyph_count, size_t byte_pos);

#endif /* CAPY_TEXT_SHAPE_H */
