#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/text/text_shape.h"

static int g_failures = 0;

#define CHECK(cond, msg)                                                      \
  do {                                                                        \
    if (!(cond)) {                                                            \
      fprintf(stderr, "FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__);       \
      g_failures++;                                                           \
    }                                                                         \
  } while (0)

int main(void) {
  struct capy_shaped_glyph g_comp[64], g_decomp[64], g_ar[64], g_em[64];
  struct capy_text_run_metrics m_comp, m_decomp, m_ar, m_cjk;
  struct capy_font_style_desc st;

  memset(&st, 0, sizeof(st));
  st.size_q6 = capy_text_zoom_size_q6(14u, 100u);
  st.weight = 400u;

  /* 1. PT-BR composed vs decomposed ("ação → café" == "ação → café"). */
  {
    const char *comp = "a\xC3\xA7\xC3\xA3o \xE2\x86\x92 caf\xC3\xA9";
    const char *decomp = "ac\xCC\xA7" "a\xCC\x83o \xE2\x86\x92 cafe\xCC\x81";
    CHECK(capy_text_shape_run(comp, strlen(comp), &st, NULL, NULL,
                              g_comp, 64u, &m_comp) == 0,
          "shape composed PT-BR");
    CHECK(capy_text_shape_run(decomp, strlen(decomp), &st, NULL, NULL,
                              g_decomp, 64u, &m_decomp) == 0,
          "shape decomposed PT-BR");
    CHECK(m_comp.glyph_count == m_decomp.glyph_count,
          "composed and decomposed have identical cluster count");
    CHECK(m_comp.width_q6 == m_decomp.width_q6,
          "composed and decomposed have identical width_q6");
    for (uint32_t i = 0u; i < m_comp.glyph_count; ++i) {
      CHECK(g_comp[i].codepoint == g_decomp[i].codepoint,
            "composed and decomposed codepoints match (incl. &rarr; U+2192)");
    }
    /* Arrow U+2192 is present as glyph index 5. */
    CHECK(g_comp[5].codepoint == 0x2192u, "right arrow U+2192 preserved");
    /* Cursor step over decomposed "c\u0327" jumps the whole cluster. */
    CHECK(capy_text_cluster_step(decomp, strlen(decomp), 1u, 1) == 4u,
          "cluster step forward skips base + combining cedilla");
    CHECK(capy_text_cluster_step(decomp, strlen(decomp), 4u, -1) == 1u,
          "cluster step backward lands before base of combining cluster");
  }

  /* 2. Arabic RTL paragraph with embedded ASCII digits ("مرحبا 42"). */
  {
    const char *ar = "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 42";
    CHECK(capy_text_shape_run(ar, strlen(ar), &st, NULL, NULL,
                              g_ar, 64u, &m_ar) == 0,
          "shape Arabic RTL");
    CHECK(m_ar.base_direction == CAPY_TEXT_DIR_RTL && m_ar.has_rtl == 1u,
          "Arabic base direction is RTL");
    /* Visual order: digits '4' '2' stay left-to-right at left side, Arabic reversed. */
    CHECK(g_ar[0].codepoint == '4' && g_ar[1].codepoint == '2',
          "embedded digits keep LTR order on left side of RTL line");
    CHECK(g_ar[m_ar.glyph_count - 1u].codepoint == 0x0645u,
          "first logical Arabic letter appears on rightmost visual edge");
  }

  /* 3. CJK wide characters advance >= Latin. */
  {
    const char *cjk = "\xE4\xB8\xAD\xE6\x96\x87";
    CHECK(capy_text_shape_run(cjk, strlen(cjk), &st, NULL, NULL,
                              g_em, 64u, &m_cjk) == 0,
          "shape CJK");
    CHECK(m_cjk.glyph_count == 2u &&
              m_cjk.width_q6 == (int32_t)(2u * st.size_q6),
          "CJK wide glyphs advance 1em each");
  }

  /* 4. Emoji ZWJ sequence grouped as 1 cluster with UTF-16 length = 2+1+2 = 5. */
  {
    const char *em = "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x92\xBB!";
    size_t bpos = 0u;
    uint32_t u16 = 0u;
    struct capy_text_cluster c1, c2;
    CHECK(capy_text_next_cluster(em, strlen(em), &bpos, &u16, &c1) == 1,
          "segment ZWJ emoji cluster");
    CHECK(c1.is_zwj_seq == 1u && c1.utf16_off == 0u && c1.utf16_len == 5u,
          "ZWJ emoji sequence has utf16_len=5");
    CHECK(capy_text_next_cluster(em, strlen(em), &bpos, &u16, &c2) == 1,
          "segment trailing ASCII after ZWJ emoji");
    CHECK(c2.utf16_off == 5u && c2.utf16_len == 1u,
          "ASCII after ZWJ emoji starts at utf16_off=5");
    CHECK(capy_text_cluster_step(em, strlen(em), 0u, 1) == strlen(em) - 1u,
          "caret steps cleanly across entire ZWJ emoji");
  }

  /* 5. Zoom 100%, 125%, 200% fractional q6 scaling & hit-test symmetry. */
  {
    const char *s = "Capy";
    struct capy_text_run_metrics m100, m125, m200;
    struct capy_shaped_glyph g[8];
    st.size_q6 = capy_text_zoom_size_q6(14u, 100u);
    capy_text_shape_run(s, 4u, &st, NULL, NULL, g, 8u, &m100);
    st.size_q6 = capy_text_zoom_size_q6(14u, 125u);
    capy_text_shape_run(s, 4u, &st, NULL, NULL, g, 8u, &m125);
    st.size_q6 = capy_text_zoom_size_q6(14u, 200u);
    capy_text_shape_run(s, 4u, &st, NULL, NULL, g, 8u, &m200);
    CHECK(m100.width_q6 < m125.width_q6 && m125.width_q6 < m200.width_q6,
          "zoom 100 < 125 < 200 monotonic");
    CHECK(abs((int)(m200.width_q6 - 2 * m100.width_q6)) <= 64,
          "200% zoom within <= 1px CSS of 2x 100%");
    /* Hit-test both sides of first glyph cluster. */
    CHECK(capy_text_x_to_cluster_byte(g, 4u, 4u, 1) == 0u,
          "left half of cluster 0 hits byte 0");
    CHECK(capy_text_x_to_cluster_byte(g, 4u, 4u, g[0].advance_q6 - 1) == 1u,
          "right half of cluster 0 hits byte 1");
    CHECK(capy_text_byte_to_x_q6(g, 4u, 2u) == g[0].advance_q6 + g[1].advance_q6,
          "byte_to_x matches sum of cluster advances");
  }

  /* 6. Invalid UTF-8 bytes produce U+FFFD without out-of-bounds read. */
  {
    const char bad[] = {'A', (char)0xC0, (char)0xAF, (char)0xE0, 'B'};
    size_t pos = 0u;
    CHECK(capy_utf8_decode_next(bad, sizeof(bad), &pos) == 'A', "valid A");
    CHECK(capy_utf8_decode_next(bad, sizeof(bad), &pos) == 0xFFFDu,
          "overlong 2-byte rejected as FFFD");
  }

  printf("[test_text_shape] failures=%d\n", g_failures);
  return g_failures ? 1 : 0;
}
