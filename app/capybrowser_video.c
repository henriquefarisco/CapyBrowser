/*
 * Portable multi-frame <video> decoder, playback clock, seek scrubber, and
 * generic MediaSource (MSE) buffer store powered by CapyCodecs.
 */
#define _POSIX_C_SOURCE 200809L

#include "capybrowser_video.h"
#include "capybrowser_app.h"
#include "capy_video.h"
#ifdef CAPYOS_HAVE_CAPYCODECS_AAC
#include "aac_decode.h"
#define VID_AAC_MASK CAPY_VIDEO_EXT_AUDIO_AAC_LC
#else
#define VID_AAC_MASK 0u
#endif
#ifdef CAPYOS_HAVE_CAPYCODECS_WEBM_VORBIS
#define VID_WEBM_VORBIS_MASK CAPY_VIDEO_EXT_AUDIO_VORBIS_WEBM
#else
#define VID_WEBM_VORBIS_MASK 0u
#endif
#define VID_EXTRA_AUDIO_MASK (VID_AAC_MASK | VID_WEBM_VORBIS_MASK)
#include "display_list.h"
#include "url_parse.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VID_MAX_PLAYERS 4u
#define VID_MAX_MSE 4u
#define VID_MAX_BYTES (16u * 1024u * 1024u)
#define VID_MAX_AUDIO_WAV_BYTES (2u * 1024u * 1024u)
#define VID_MAX_AUDIO_SECONDS 12u

struct capy_vid_player {
  int used;
  int failed;
  int playing;
  int ended;
  int owns_bytes;
  int has_frame;
  size_t dom_node;
  uint32_t media_flags;
  char url[CAPY_APP_URL_MAX];
  uint8_t *bytes;
  size_t len;
  struct capy_video_session *sess;
  struct capy_video_info info;
  struct capy_video_frame frame;
  uint64_t last_tick_ms;
  uint32_t frame_delay_ms;
  double duration_sec;
  double current_sec;
  int16_t *audio_pcm;
  size_t audio_frames;
  size_t audio_cursor;
  uint32_t audio_sr;
  uint16_t audio_ch;
  int audio_open;
};

struct capy_mse_slot {
  int active;
  int ended;
  uint32_t id;
  char url[64];
  char mime[128];
  uint8_t *bytes;
  size_t len;
  size_t cap;
  double duration_sec;
  uint32_t width;
  uint32_t height;
};

struct capy_video_state {
  struct capy_vid_player players[VID_MAX_PLAYERS];
  struct capy_mse_slot mse[VID_MAX_MSE];
  uint32_t next_mse_id;
};

static void *v_alloc(size_t sz, void *ud) { (void)ud; return malloc(sz); }
static void v_free(void *p, void *ud) { (void)ud; free(p); }

static void v_copy(char *dst, size_t cap, const char *src) {
  size_t i = 0u;
  if (!dst || cap == 0u) return;
  if (!src) { dst[0] = '\0'; return; }
  while (src[i] && i + 1u < cap) { dst[i] = src[i]; i++; }
  dst[i] = '\0';
}

static int v_eq_ci(const char *a, const char *b) {
  size_t i = 0u;
  if (!a || !b) return 0;
  while (a[i] && b[i]) {
    if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
    i++;
  }
  return a[i] == b[i];
}

static struct capy_video_state *v_ensure(struct capy_tab *tab) {
  if (!tab->video) {
    tab->video = (struct capy_video_state *)calloc(1u, sizeof(*tab->video));
    if (tab->video) tab->video->next_mse_id = 1u;
  }
  return tab->video;
}

static void v_player_reset(struct capy_vid_player *p) {
  if (!p) return;
  if (p->has_frame) capy_video_frame_free(&p->frame);
  if (p->sess) capy_video_session_close(p->sess);
  if (p->owns_bytes) free(p->bytes);
  free(p->audio_pcm);
  memset(p, 0, sizeof(*p));
}

static uint16_t v_le16(const uint8_t *p) {
  return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t v_le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int capy_video_decode_mp4_aac(const uint8_t *mp4, size_t mp4_len,
                              uint32_t max_seconds, int16_t **out_pcm,
                              size_t *out_frames, uint32_t *out_sr,
                              uint16_t *out_ch) {
  if (out_pcm) *out_pcm = NULL;
  if (out_frames) *out_frames = 0u;
  if (out_sr) *out_sr = 0u;
  if (out_ch) *out_ch = 0u;
#ifdef CAPYOS_HAVE_CAPYCODECS_AAC
  if (!mp4 || mp4_len == 0u || !out_pcm || !out_frames || !out_sr || !out_ch)
    return -1;
  {
    struct capy_aac_dec *dec = (struct capy_aac_dec *)calloc(1u, sizeof(*dec));
    uint8_t *wav = (uint8_t *)malloc(VID_MAX_AUDIO_WAV_BYTES);
    size_t wav_len = 0u;
    uint32_t sec = (max_seconds > 0u && max_seconds <= VID_MAX_AUDIO_SECONDS)
                       ? max_seconds
                       : VID_MAX_AUDIO_SECONDS;
    int rc;
    if (!dec || !wav) { free(dec); free(wav); return -1; }
    rc = capy_aac_decode_mp4_to_wav(dec, mp4, mp4_len, wav,
                                    VID_MAX_AUDIO_WAV_BYTES, &wav_len, sec);
    free(dec);
    if (rc != CAPY_AAC_OK || wav_len < 46u ||
        memcmp(wav, "RIFF", 4u) != 0 || memcmp(wav + 8u, "WAVE", 4u) != 0 ||
        memcmp(wav + 36u, "data", 4u) != 0) {
      free(wav);
      return -1;
    }
    {
      uint16_t ch = v_le16(wav + 22u);
      uint32_t sr = v_le32(wav + 24u);
      uint32_t data_bytes = v_le32(wav + 40u);
      size_t avail = wav_len - 44u, frames, s, samples;
      int16_t *pcm;
      if (data_bytes > avail) data_bytes = (uint32_t)avail;
      if ((ch != 1u && ch != 2u) || sr < 7350u || sr > 96000u) {
        free(wav);
        return -1;
      }
      frames = (size_t)data_bytes / ((size_t)ch * 2u);
      samples = frames * (size_t)ch;
      if (frames == 0u) { free(wav); return -1; }
      pcm = (int16_t *)malloc(samples * sizeof(int16_t));
      if (!pcm) { free(wav); return -1; }
      for (s = 0u; s < samples; ++s)
        pcm[s] = (int16_t)v_le16(wav + 44u + s * 2u);
      free(wav);
      *out_pcm = pcm;
      *out_frames = frames;
      *out_sr = sr;
      *out_ch = ch;
      return 0;
    }
  }
#else
  (void)mp4; (void)mp4_len; (void)max_seconds;
  return -1;
#endif
}

static void v_sync_audio_cursor(struct capy_vid_player *p) {
  if (!p->audio_pcm || p->audio_frames == 0u || p->audio_sr == 0u) return;
  {
    size_t pos = (size_t)(p->current_sec * (double)p->audio_sr);
    p->audio_cursor = (pos < p->audio_frames) ? pos : p->audio_frames;
  }
}

static void v_pump_audio(struct capy_app *app, struct capy_vid_player *p) {
  size_t target, avail, chunk;
  if (!app || !app->plat || app->headless || !p->playing ||
      (p->media_flags & CAPY_DL_MEDIA_MUTED) || !p->audio_pcm ||
      p->audio_frames == 0u || p->audio_sr == 0u)
    return;
  if (!p->audio_open) {
    if (capy_plat_audio_open(app->plat, p->audio_sr, p->audio_ch) == 0)
      p->audio_open = 1;
    else
      return;
  }
  target = (size_t)((p->current_sec + 0.08) * (double)p->audio_sr);
  if (target > p->audio_frames) target = p->audio_frames;
  if (target <= p->audio_cursor) return;
  avail = target - p->audio_cursor;
  chunk = (avail > 2048u) ? 2048u : avail;
  if (capy_plat_audio_write(app->plat,
                            p->audio_pcm + p->audio_cursor * p->audio_ch,
                            chunk) == 0) {
    p->audio_cursor += chunk;
  }
}

void capy_video_free_all(struct capy_tab *tab) {
  size_t i;
  if (!tab || !tab->video) return;
  for (i = 0u; i < VID_MAX_PLAYERS; ++i) v_player_reset(&tab->video->players[i]);
  for (i = 0u; i < VID_MAX_MSE; ++i) {
    free(tab->video->mse[i].bytes);
    tab->video->mse[i].bytes = NULL;
  }
  free(tab->video);
  tab->video = NULL;
}

static struct capy_mse_slot *v_find_mse_url(struct capy_video_state *st,
                                            const char *url) {
  size_t i;
  if (!st || !url || !url[0]) return NULL;
  for (i = 0u; i < VID_MAX_MSE; ++i) {
    if (st->mse[i].active && strcmp(st->mse[i].url, url) == 0)
      return &st->mse[i];
  }
  return NULL;
}

static struct capy_mse_slot *v_find_mse_id(struct capy_video_state *st,
                                           uint32_t id) {
  size_t i;
  if (!st || id == 0u) return NULL;
  for (i = 0u; i < VID_MAX_MSE; ++i) {
    if (st->mse[i].active && st->mse[i].id == id) return &st->mse[i];
  }
  return NULL;
}

static double v_calc_duration(const struct capy_video_info *info) {
  if (!info || info->frame_count == 0u) return 0.0;
  if (info->fps_num > 0u && info->fps_den > 0u)
    return ((double)info->frame_count * (double)info->fps_den) / (double)info->fps_num;
  if (info->default_delay_ms > 0u)
    return ((double)info->frame_count * (double)info->default_delay_ms) / 1000.0;
  return 0.0;
}

static uint32_t v_calc_delay_ms(const struct capy_video_info *info) {
  if (info && info->fps_num > 0u && info->fps_den > 0u) {
    uint32_t ms = (uint32_t)(((uint64_t)info->fps_den * 1000u) / info->fps_num);
    if (ms >= 16u && ms <= 500u) return ms;
  }
  if (info && info->default_delay_ms >= 16u && info->default_delay_ms <= 500u)
    return info->default_delay_ms;
  return 40u;
}

static int v_open_player_bytes(struct capy_vid_player *p, uint8_t *bytes,
                               size_t len, int owns_bytes, uint64_t now_ms) {
  struct capy_image_allocator al = {v_alloc, v_free, NULL};
  struct capy_video_limits lim;
  struct capy_video_info info;
  struct capy_video_session *sess = NULL;
  struct capy_video_frame fr;
  if (!bytes || len == 0u) return -1;
  capy_video_default_limits(&lim);
  memset(&info, 0, sizeof(info));
  if (capy_video_session_open(bytes, len, &al, &lim, &info, &sess) != CAPY_VIDEO_OK ||
      !sess)
    return -1;
  memset(&fr, 0, sizeof(fr));
  if (capy_video_session_next_frame(sess, &fr) != CAPY_VIDEO_OK || !fr.pixels) {
    capy_video_session_close(sess);
    return -1;
  }
  if (p->has_frame) capy_video_frame_free(&p->frame);
  if (p->sess) capy_video_session_close(p->sess);
  if (p->owns_bytes && p->bytes != bytes) free(p->bytes);
  free(p->audio_pcm);
  p->audio_pcm = NULL;
  p->audio_frames = 0u;
  p->audio_cursor = 0u;
  p->audio_sr = 0u;
  p->audio_ch = 0u;
  p->audio_open = 0;
  p->bytes = bytes;
  p->len = len;
  p->owns_bytes = owns_bytes;
  p->sess = sess;
  p->info = info;
  p->frame = fr;
  p->has_frame = 1;
  p->frame_delay_ms = v_calc_delay_ms(&info);
  p->duration_sec = v_calc_duration(&info);
  p->current_sec = 0.0;
  p->last_tick_ms = now_ms;
  p->ended = 0;
  p->failed = 0;
  if (info.format == CAPY_VIDEO_FORMAT_MP4_H264 ||
      info.format == CAPY_VIDEO_FORMAT_MP4_MJPEG) {
    (void)capy_video_decode_mp4_aac(bytes, len, VID_MAX_AUDIO_SECONDS,
                                    &p->audio_pcm, &p->audio_frames,
                                    &p->audio_sr, &p->audio_ch);
  }
  return 0;
}

static uint32_t v_node_flags(const struct capy_dom_doc *dom,
                             const struct capy_dom_node *nd) {
  uint32_t f = 0u;
  size_t off = 0u, len = 0u;
  if (capy_dom_find_attr(dom, nd, "controls", &off, &len)) f |= CAPY_DL_MEDIA_CONTROLS;
  if (capy_dom_find_attr(dom, nd, "autoplay", &off, &len)) f |= CAPY_DL_MEDIA_AUTOPLAY;
  if (capy_dom_find_attr(dom, nd, "loop", &off, &len)) f |= CAPY_DL_MEDIA_LOOP;
  if (capy_dom_find_attr(dom, nd, "muted", &off, &len)) f |= CAPY_DL_MEDIA_MUTED;
  return f;
}

static int v_get_video_src(const struct capy_dom_doc *dom, size_t idx,
                           char *out, size_t cap) {
  const struct capy_dom_node *nd = &dom->nodes[idx];
  size_t off = 0u, len = 0u, ch;
  if (capy_dom_find_attr(dom, nd, "src", &off, &len) && len > 0u) {
    size_t n = len < cap - 1u ? len : cap - 1u;
    memcpy(out, capy_dom_string(dom, off), n);
    out[n] = '\0';
    return 1;
  }
  for (ch = nd->first_child; ch != CAPY_DOM_NONE; ch = dom->nodes[ch].next_sibling) {
    const struct capy_dom_node *cn = &dom->nodes[ch];
    if (cn->type == CAPY_DOM_ELEMENT && v_eq_ci(cn->name, "source") &&
        capy_dom_find_attr(dom, cn, "src", &off, &len) && len > 0u) {
      size_t n = len < cap - 1u ? len : cap - 1u;
      memcpy(out, capy_dom_string(dom, off), n);
      out[n] = '\0';
      return 1;
    }
  }
  return 0;
}

void capy_video_sync(struct capy_app *app, struct capy_tab *tab) {
  struct capy_video_state *st;
  size_t i;
  uint64_t now;
  if (!app || !tab || !tab->dom) return;
  st = v_ensure(tab);
  if (!st) return;
  now = capy_plat_now_ms();
  for (i = 0u; i < tab->dom->node_count; ++i) {
    const struct capy_dom_node *nd = &tab->dom->nodes[i];
    char raw[CAPY_APP_URL_MAX], resolved[CAPY_APP_URL_MAX];
    struct capy_vid_player *slot = NULL;
    size_t k;
    uint32_t flags;
    if (nd->type != CAPY_DOM_ELEMENT || !v_eq_ci(nd->name, "video")) continue;
    if (capy_dom_in_template(tab->dom, i)) continue;
    if (!v_get_video_src(tab->dom, i, raw, sizeof(raw))) continue;
    flags = v_node_flags(tab->dom, nd);
    if (strncmp(raw, "blob:capy-mse/", 14u) == 0) {
      v_copy(resolved, sizeof(resolved), raw);
    } else {
      struct capy_url u;
      if (capy_url_parse(raw, tab->url[0] ? tab->url : NULL, &u, NULL) != CAPY_URL_OK)
        continue;
      if (strcmp(u.scheme, "http") != 0 && strcmp(u.scheme, "https") != 0)
        continue;
      if (capy_url_serialize(&u, resolved, sizeof(resolved)) <= 0) continue;
    }
    for (k = 0u; k < VID_MAX_PLAYERS; ++k) {
      if (st->players[k].used && st->players[k].dom_node == i) {
        slot = &st->players[k]; break;
      }
      if (!st->players[k].used && !slot) slot = &st->players[k];
    }
    if (!slot) continue;
    if (slot->used && slot->dom_node == i && strcmp(slot->url, resolved) == 0) {
      slot->media_flags = flags;
      if (strncmp(resolved, "blob:capy-mse/", 14u) == 0 && !slot->sess) {
        struct capy_mse_slot *ms = v_find_mse_url(st, resolved);
        if (ms && ms->bytes && ms->len > 0u)
          (void)v_open_player_bytes(slot, ms->bytes, ms->len, 0, now);
      }
      continue;
    }
    v_player_reset(slot);
    slot->used = 1;
    slot->dom_node = i;
    slot->media_flags = flags;
    v_copy(slot->url, sizeof(slot->url), resolved);
    if (strncmp(resolved, "blob:capy-mse/", 14u) == 0) {
      struct capy_mse_slot *ms = v_find_mse_url(st, resolved);
      if (ms && ms->bytes && ms->len > 0u) {
        if (v_open_player_bytes(slot, ms->bytes, ms->len, 0, now) == 0 &&
            (flags & CAPY_DL_MEDIA_AUTOPLAY))
          slot->playing = 1;
      }
    } else {
      struct capy_http_request req;
      struct capy_http_response resp;
      memset(&req, 0, sizeof(req));
      req.method = "GET";
      req.url = resolved;
      req.follow_redirects = 1;
      req.timeout_ms = 10000u;
      req.max_body_bytes = VID_MAX_BYTES;
      req.ephemeral = tab->is_private;
      memset(&resp, 0, sizeof(resp));
      if (capy_plat_http_fetch(app->plat, &req, &resp) == 0 &&
          resp.status_code >= 200 && resp.status_code < 300 &&
          resp.body && resp.body_len > 0u) {
        if (v_open_player_bytes(slot, resp.body, resp.body_len, 1, now) == 0) {
          resp.body = NULL;
          if (flags & CAPY_DL_MEDIA_AUTOPLAY) slot->playing = 1;
        } else {
          slot->failed = 1;
        }
      } else {
        slot->failed = 1;
      }
      capy_plat_http_response_free(&resp);
    }
  }
}

int capy_video_tick(struct capy_app *app, struct capy_tab *tab, uint64_t now_ms) {
  size_t i;
  int dirty = 0;
  (void)app;
  if (!tab || !tab->video) return 0;
  for (i = 0u; i < VID_MAX_PLAYERS; ++i) {
    struct capy_vid_player *p = &tab->video->players[i];
    if (!p->used || !p->playing || !p->sess) continue;
    if (p->last_tick_ms == 0u) { p->last_tick_ms = now_ms; continue; }
    if (now_ms - p->last_tick_ms < p->frame_delay_ms) continue;
    p->last_tick_ms = now_ms;
    {
      struct capy_video_frame nf;
      memset(&nf, 0, sizeof(nf));
      int rc = capy_video_session_next_frame(p->sess, &nf);
      if (rc == CAPY_VIDEO_OK && nf.pixels) {
        if (p->has_frame) capy_video_frame_free(&p->frame);
        p->frame = nf;
        p->has_frame = 1;
        if (p->info.fps_num > 0u && p->info.fps_den > 0u)
          p->current_sec = ((double)nf.index * (double)p->info.fps_den) / (double)p->info.fps_num;
        else
          p->current_sec += (double)p->frame_delay_ms / 1000.0;
        v_pump_audio(app, p);
        dirty = 1;
      } else if (rc == CAPY_VIDEO_ERR_EOF) {
        if (p->media_flags & CAPY_DL_MEDIA_LOOP) {
          if (capy_video_session_seek(p->sess, 0u) == CAPY_VIDEO_OK) {
            memset(&nf, 0, sizeof(nf));
            if (capy_video_session_next_frame(p->sess, &nf) == CAPY_VIDEO_OK && nf.pixels) {
              if (p->has_frame) capy_video_frame_free(&p->frame);
              p->frame = nf;
              p->has_frame = 1;
              p->current_sec = 0.0;
              p->audio_cursor = 0u;
              dirty = 1;
            }
          }
        } else {
          p->playing = 0;
          p->ended = 1;
          if (p->audio_open) {
            capy_plat_audio_close(app->plat);
            p->audio_open = 0;
          }
          dirty = 1;
        }
      }
    }
  }
  return dirty;
}

int capy_video_handle_click(struct capy_app *app, struct capy_tab *tab,
                            size_t dom_node, int32_t lx, int32_t ly,
                            int32_t w, int32_t h) {
  int32_t bar_h = (h >= 40) ? 36 : 0;
  int32_t ch = h - bar_h;
  size_t i;
  (void)app;
  if (!tab || !tab->video || bar_h == 0 || ly < ch) return 0;
  for (i = 0u; i < VID_MAX_PLAYERS; ++i) {
    struct capy_vid_player *p = &tab->video->players[i];
    if (!p->used || p->dom_node != dom_node || !p->sess) continue;
    if (lx >= 8 && lx < 68) {
      p->playing = !p->playing;
      p->last_tick_ms = capy_plat_now_ms();
      if (!p->playing && p->audio_open && app && app->plat) {
        capy_plat_audio_close(app->plat);
        p->audio_open = 0;
      } else if (p->playing) {
        v_sync_audio_cursor(p);
      }
      return 1;
    }
    if (lx >= 78 && lx < w - 112 && p->info.frame_count > 1u) {
      int32_t track_w = w - 190;
      uint32_t target = (uint32_t)(((int64_t)(lx - 78) * p->info.frame_count) / track_w);
      if (target >= p->info.frame_count) target = p->info.frame_count - 1u;
      if (capy_video_session_seek(p->sess, target) == CAPY_VIDEO_OK) {
        struct capy_video_frame nf;
        memset(&nf, 0, sizeof(nf));
        if (capy_video_session_next_frame(p->sess, &nf) == CAPY_VIDEO_OK && nf.pixels) {
          if (p->has_frame) capy_video_frame_free(&p->frame);
          p->frame = nf;
          p->has_frame = 1;
          p->current_sec = (p->info.fps_num > 0u)
                               ? ((double)nf.index * p->info.fps_den) / p->info.fps_num
                               : 0.0;
          v_sync_audio_cursor(p);
        }
      }
      return 1;
    }
    return 1;
  }
  return 0;
}

int capy_video_resolve_render(void *ctx, const char *url, size_t url_len,
                              size_t dom_node, uint32_t media_flags,
                              const uint32_t **out_px, uint32_t *out_w,
                              uint32_t *out_h, int *out_playing,
                              uint32_t *out_fidx, uint32_t *out_fcnt,
                              uint32_t *out_cur_sec, uint32_t *out_dur_sec) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  size_t i;
  (void)url; (void)url_len; (void)media_flags;
  if (!tab || !tab->video) return 0;
  for (i = 0u; i < VID_MAX_PLAYERS; ++i) {
    const struct capy_vid_player *p = &tab->video->players[i];
    if (!p->used || p->dom_node != dom_node || !p->has_frame || !p->frame.pixels)
      continue;
    *out_px = p->frame.pixels;
    *out_w = p->frame.width;
    *out_h = p->frame.height;
    if (out_playing) *out_playing = p->playing;
    if (out_fidx) *out_fidx = p->frame.index;
    if (out_fcnt) *out_fcnt = p->info.frame_count;
    if (out_cur_sec) *out_cur_sec = (uint32_t)(p->current_sec >= 0.0 ? p->current_sec : 0.0);
    if (out_dur_sec) *out_dur_sec = (uint32_t)(p->duration_sec >= 0.0 ? p->duration_sec : 0.0);
    return 1;
  }
  return 0;
}

const char *capy_video_can_play_cb(void *ctx, const char *mime) {
  int r;
  (void)ctx;
  r = capy_audio_can_play_extra(mime);
  if (r < 0) r = capy_video_can_play_mime_ex(mime, NULL, VID_EXTRA_AUDIO_MASK);
  if (r >= 2) return "probably";
  if (r == 1) return "maybe";
  return "";
}

int capy_video_get_state_cb(void *ctx, uint32_t node_id, const char *src,
                            struct j2_media_state *out) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  size_t i;
  if (!out) return 0;
  memset(out, 0, sizeof(*out));
  if (!tab || !tab->video) return 0;
  for (i = 0u; i < VID_MAX_PLAYERS; ++i) {
    const struct capy_vid_player *p = &tab->video->players[i];
    if (!p->used || p->dom_node != (size_t)node_id) continue;
    if (p->has_frame) {
      out->ready_state = 4;
      out->current_time = p->current_sec;
      out->duration = p->duration_sec;
      out->video_width = (int)p->info.width;
      out->video_height = (int)p->info.height;
      out->buffered_start = 0.0;
      out->buffered_end = p->duration_sec;
      out->has_buffered = (p->duration_sec > 0.0) ? 1 : 0;
      return 1;
    }
    if (p->failed) { out->error_code = 4; return 1; }
  }
  if (src && strncmp(src, "blob:capy-mse/", 14u) == 0) {
    struct capy_mse_slot *ms = v_find_mse_url(tab->video, src);
    if (ms && ms->bytes && ms->len > 0u) {
      out->ready_state = 2;
      out->duration = ms->duration_sec;
      out->video_width = (int)ms->width;
      out->video_height = (int)ms->height;
      out->buffered_start = 0.0;
      out->buffered_end = ms->duration_sec;
      out->has_buffered = (ms->duration_sec > 0.0) ? 1 : 0;
      return 1;
    }
  }
  return 0;
}

int capy_video_mse_create_cb(void *ctx, uint32_t *out_id,
                             char *out_url, size_t url_cap) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  struct capy_video_state *st;
  size_t i;
  if (!tab || !out_id || !out_url || url_cap < 24u) return -1;
  st = v_ensure(tab);
  if (!st) return -1;
  for (i = 0u; i < VID_MAX_MSE; ++i) {
    if (!st->mse[i].active) {
      struct capy_mse_slot *ms = &st->mse[i];
      memset(ms, 0, sizeof(*ms));
      ms->active = 1;
      ms->id = st->next_mse_id++;
      snprintf(ms->url, sizeof(ms->url), "blob:capy-mse/%u", (unsigned)ms->id);
      *out_id = ms->id;
      v_copy(out_url, url_cap, ms->url);
      return 0;
    }
  }
  return -1;
}

int capy_video_mse_is_supported_cb(void *ctx, const char *mime) {
  int r;
  (void)ctx;
  r = capy_audio_can_play_extra(mime);
  if (r < 0) r = capy_video_can_play_mime_ex(mime, NULL, VID_EXTRA_AUDIO_MASK);
  return r > 0;
}

int capy_video_mse_add_buf_cb(void *ctx, uint32_t src_id, const char *mime,
                              int *out_sb_idx) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  struct capy_mse_slot *ms;
  if (!tab || !tab->video || !out_sb_idx) return -1;
  ms = v_find_mse_id(tab->video, src_id);
  if (!ms) return -1;
  v_copy(ms->mime, sizeof(ms->mime), mime ? mime : "");
  *out_sb_idx = 0;
  return 0;
}

int capy_video_mse_append_cb(void *ctx, uint32_t src_id, int sb_idx,
                             const uint8_t *data, size_t len) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  struct capy_mse_slot *ms;
  struct capy_video_limits lim;
  struct capy_video_info info;
  (void)sb_idx;
  if (!tab || !tab->video || (!data && len > 0u)) return -1;
  ms = v_find_mse_id(tab->video, src_id);
  if (!ms || ms->len + len < ms->len || ms->len + len > VID_MAX_BYTES) return -1;
  if (ms->len + len > ms->cap) {
    size_t nc = ms->cap ? ms->cap * 2u : 65536u;
    uint8_t *nb;
    while (nc < ms->len + len) nc *= 2u;
    if (nc > VID_MAX_BYTES) nc = VID_MAX_BYTES;
    nb = (uint8_t *)realloc(ms->bytes, nc);
    if (!nb) return -1;
    ms->bytes = nb;
    ms->cap = nc;
  }
  if (len > 0u) memcpy(ms->bytes + ms->len, data, len);
  ms->len += len;
  capy_video_default_limits(&lim);
  memset(&info, 0, sizeof(info));
  if (capy_video_probe_memory(ms->bytes, ms->len, &lim, &info) == CAPY_VIDEO_OK &&
      info.frame_count > 0u) {
    ms->width = info.width;
    ms->height = info.height;
    ms->duration_sec = v_calc_duration(&info);
  }
  if (tab->vm) tab->vm->media_dirty = 1;
  return 0;
}

int capy_video_mse_end_cb(void *ctx, uint32_t src_id) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  struct capy_mse_slot *ms = (tab && tab->video) ? v_find_mse_id(tab->video, src_id) : NULL;
  if (!ms) return -1;
  ms->ended = 1;
  return 0;
}

int capy_video_mse_revoke_cb(void *ctx, const char *blob_url) {
  struct capy_tab *tab = (struct capy_tab *)ctx;
  struct capy_mse_slot *ms = (tab && tab->video) ? v_find_mse_url(tab->video, blob_url) : NULL;
  if (!ms) return -1;
  free(ms->bytes);
  memset(ms, 0, sizeof(*ms));
  return 0;
}
