/*
 * Desktop FLAC (RFC 9639) and WebM/Matroska A_VORBIS audio decode bridges
 * consuming CapyCodecs/src/audio/ directly (zero src/video -> src/audio link).
 */
#include "capybrowser_video.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "capy_audio.h"
#ifdef CAPYOS_HAVE_CAPYCODECS_FLAC
#include "flac_decode.h"
#endif
#ifdef CAPYOS_HAVE_CAPYCODECS_WEBM_VORBIS
#include "webm_vorbis.h"
#endif

static void *aud_alloc(size_t sz, void *ud) { (void)ud; return malloc(sz); }
static void aud_free(void *p, void *ud) { (void)ud; free(p); }

static int aud_eq_ci_n(const char *a, size_t alen, const char *lit) {
  size_t i = 0u;
  while (lit[i]) {
    if (i >= alen || tolower((unsigned char)a[i]) != tolower((unsigned char)lit[i]))
      return 0;
    i++;
  }
  return i == alen;
}

static const char *aud_skip_ws(const char *s) {
  while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
  return s;
}

static size_t aud_tok_len(const char *s, char stop1, char stop2) {
  size_t n = 0u;
  while (s[n] && s[n] != stop1 && s[n] != stop2) n++;
  while (n > 0u && (s[n - 1u] == ' ' || s[n - 1u] == '\t' || s[n - 1u] == '"')) n--;
  return n;
}

static int pcm_to_s16(const struct capy_audio_pcm *src, int16_t **out_pcm,
                      size_t *out_frames, uint32_t *out_sr, uint16_t *out_ch) {
  size_t frames, samples, i;
  uint16_t ch;
  int16_t *dst;
  if (!src || !src->samples || src->metadata.frame_count == 0u) return -1;
  ch = src->metadata.channels;
  if (ch < 1u || ch > 2u || src->metadata.sample_rate < 8000u) return -1;
  frames = (size_t)src->metadata.frame_count;
  samples = frames * (size_t)ch;
  dst = (int16_t *)malloc(samples * sizeof(int16_t));
  if (!dst) return -1;
  if (src->metadata.sample_format == CAPY_AUDIO_SAMPLE_S16_LE &&
      src->metadata.pcm_bytes >= samples * 2u) {
    for (i = 0u; i < samples; ++i) {
      uint16_t v = (uint16_t)src->samples[i * 2u] |
                   ((uint16_t)src->samples[i * 2u + 1u] << 8);
      dst[i] = (int16_t)v;
    }
  } else if (src->metadata.sample_format == CAPY_AUDIO_SAMPLE_S24_LE_PACKED &&
             src->metadata.pcm_bytes >= samples * 3u) {
    for (i = 0u; i < samples; ++i) {
      int32_t v = (int32_t)((uint32_t)src->samples[i * 3u] |
                            ((uint32_t)src->samples[i * 3u + 1u] << 8) |
                            ((uint32_t)src->samples[i * 3u + 2u] << 16));
      if (v & 0x800000) v |= ~0xFFFFFF;
      dst[i] = (int16_t)(v >> 8);
    }
  } else if (src->metadata.sample_format == CAPY_AUDIO_SAMPLE_S32_LE &&
             src->metadata.pcm_bytes >= samples * 4u) {
    for (i = 0u; i < samples; ++i) {
      uint32_t u = (uint32_t)src->samples[i * 4u] |
                   ((uint32_t)src->samples[i * 4u + 1u] << 8) |
                   ((uint32_t)src->samples[i * 4u + 2u] << 16) |
                   ((uint32_t)src->samples[i * 4u + 3u] << 24);
      dst[i] = (int16_t)((int32_t)u >> 16);
    }
  } else {
    free(dst);
    return -1;
  }
  *out_pcm = dst;
  *out_frames = frames;
  *out_sr = src->metadata.sample_rate;
  *out_ch = ch;
  return 0;
}

int capy_audio_can_play_extra(const char *mime) {
  const char *p, *cptr = NULL;
  size_t mlen, clen;
  int is_flac = 0, is_webm_a = 0;
  if (!mime) return -1;
  p = aud_skip_ws(mime);
  mlen = aud_tok_len(p, ';', '\0');
  if (aud_eq_ci_n(p, mlen, "audio/flac") || aud_eq_ci_n(p, mlen, "audio/x-flac"))
    is_flac = 1;
  else if (aud_eq_ci_n(p, mlen, "audio/webm"))
    is_webm_a = 1;
  else
    return -1; /* Defer to capy_video_can_play_mime_ex */

  if (p[mlen] == ';') {
    const char *q = aud_skip_ws(p + mlen + 1u);
    if (aud_eq_ci_n(q, 6u, "codecs") || (q[0] && strchr(q, '='))) {
      while (*q && *q != '=') q++;
      if (*q == '=') {
        q = aud_skip_ws(q + 1u);
        if (*q == '"') q++;
        cptr = q;
      }
    }
  }
  if (is_flac) {
#ifdef CAPYOS_HAVE_CAPYCODECS_FLAC
    if (!cptr || !*aud_skip_ws(cptr) || *aud_skip_ws(cptr) == '"') return 1;
    clen = aud_tok_len(cptr, ',', '"');
    return aud_eq_ci_n(cptr, clen, "flac") ? 2 : 0;
#else
    return 0;
#endif
  }
  if (is_webm_a) {
#ifdef CAPYOS_HAVE_CAPYCODECS_WEBM_VORBIS
    if (!cptr || !*aud_skip_ws(cptr) || *aud_skip_ws(cptr) == '"') return 1;
    clen = aud_tok_len(cptr, ',', '"');
    return aud_eq_ci_n(cptr, clen, "vorbis") ? 2 : 0;
#else
    return 0;
#endif
  }
  return 0;
}

int capy_audio_decode_flac(const uint8_t *data, size_t len,
                           int16_t **out_pcm, size_t *out_frames,
                           uint32_t *out_sr, uint16_t *out_ch) {
  if (out_pcm) *out_pcm = NULL;
  if (out_frames) *out_frames = 0u;
  if (out_sr) *out_sr = 0u;
  if (out_ch) *out_ch = 0u;
#ifdef CAPYOS_HAVE_CAPYCODECS_FLAC
  if (!data || len == 0u || !out_pcm || !out_frames || !out_sr || !out_ch)
    return -1;
  {
    struct capy_audio_allocator al = {aud_alloc, aud_free, NULL};
    struct capy_audio_limits lim;
    struct capy_audio_pcm pcm;
    int rc;
    capy_audio_default_limits(&lim);
    memset(&pcm, 0, sizeof(pcm));
    rc = capy_flac_decode_memory(data, len, &al, &lim, &pcm);
    if (rc != CAPY_AUDIO_OK) { capy_audio_pcm_free(&pcm); return -1; }
    rc = pcm_to_s16(&pcm, out_pcm, out_frames, out_sr, out_ch);
    capy_audio_pcm_free(&pcm);
    return rc;
  }
#else
  (void)data; (void)len;
  return -1;
#endif
}

int capy_audio_decode_webm_vorbis(const uint8_t *data, size_t len,
                                  int16_t **out_pcm, size_t *out_frames,
                                  uint32_t *out_sr, uint16_t *out_ch) {
  if (out_pcm) *out_pcm = NULL;
  if (out_frames) *out_frames = 0u;
  if (out_sr) *out_sr = 0u;
  if (out_ch) *out_ch = 0u;
#ifdef CAPYOS_HAVE_CAPYCODECS_WEBM_VORBIS
  if (!data || len == 0u || !out_pcm || !out_frames || !out_sr || !out_ch)
    return -1;
  {
    struct capy_audio_allocator al = {aud_alloc, aud_free, NULL};
    struct capy_audio_limits lim;
    struct capy_audio_pcm pcm;
    int rc;
    capy_audio_default_limits(&lim);
    memset(&pcm, 0, sizeof(pcm));
    rc = capy_webm_vorbis_decode_memory(data, len, &al, &lim, &pcm);
    if (rc != CAPY_AUDIO_OK) { capy_audio_pcm_free(&pcm); return -1; }
    rc = pcm_to_s16(&pcm, out_pcm, out_frames, out_sr, out_ch);
    capy_audio_pcm_free(&pcm);
    return rc;
  }
#else
  (void)data; (void)len;
  return -1;
#endif
}
