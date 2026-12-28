/*
 * Portable multi-frame <video> playback & MediaSource (MSE) bridge consuming
 * CapyCodecs (`../CapyCodecs/src/video/capy_video.h`) directly.
 */
#ifndef CAPYBROWSER_VIDEO_H
#define CAPYBROWSER_VIDEO_H

#include <stddef.h>
#include <stdint.h>

#include "capy_js2.h"

struct capy_app;
struct capy_tab;
struct capy_video_state;

void capy_video_free_all(struct capy_tab *tab);
void capy_video_sync(struct capy_app *app, struct capy_tab *tab);
int capy_video_tick(struct capy_app *app, struct capy_tab *tab, uint64_t now_ms);
int capy_video_handle_click(struct capy_app *app, struct capy_tab *tab,
                            size_t dom_node, int32_t lx, int32_t ly,
                            int32_t w, int32_t h);
int capy_video_resolve_render(void *ctx, const char *url, size_t url_len,
                              size_t dom_node, uint32_t media_flags,
                              const uint32_t **out_px, uint32_t *out_w,
                              uint32_t *out_h, int *out_playing,
                              uint32_t *out_fidx, uint32_t *out_fcnt,
                              uint32_t *out_cur_sec, uint32_t *out_dur_sec);

int capy_video_decode_mp4_aac(const uint8_t *mp4, size_t mp4_len,
                              uint32_t max_seconds, int16_t **out_pcm,
                              size_t *out_frames, uint32_t *out_sr,
                              uint16_t *out_ch);

/* Decoupled audio codec helpers (app/capybrowser_audio.c) */
int capy_audio_can_play_extra(const char *mime);
int capy_audio_decode_flac(const uint8_t *data, size_t len,
                           int16_t **out_pcm, size_t *out_frames,
                           uint32_t *out_sr, uint16_t *out_ch);
int capy_audio_decode_webm_vorbis(const uint8_t *data, size_t len,
                                  int16_t **out_pcm, size_t *out_frames,
                                  uint32_t *out_sr, uint16_t *out_ch);

/* CapyJS 2.0 media / MSE hooks */
const char *capy_video_can_play_cb(void *ctx, const char *mime);
int capy_video_get_state_cb(void *ctx, uint32_t node_id, const char *src,
                            struct j2_media_state *out);
int capy_video_mse_create_cb(void *ctx, uint32_t *out_id,
                             char *out_url, size_t url_cap);
int capy_video_mse_is_supported_cb(void *ctx, const char *mime);
int capy_video_mse_add_buf_cb(void *ctx, uint32_t src_id, const char *mime,
                              int *out_sb_idx);
int capy_video_mse_append_cb(void *ctx, uint32_t src_id, int sb_idx,
                             const uint8_t *data, size_t len);
int capy_video_mse_end_cb(void *ctx, uint32_t src_id);
int capy_video_mse_revoke_cb(void *ctx, const char *blob_url);

#endif /* CAPYBROWSER_VIDEO_H */
