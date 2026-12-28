/*
 * macOS PAL system services: origin-scoped persistent storage under
 * ~/Library/Application Support/CapyBrowser (FNV-1a origin hash + collision
 * check + ephemeral in-memory map) and AudioToolbox AudioQueue PCM sink.
 * Guarded by __APPLE__; compile-untested on Linux host.
 */
#include "plat_macos_internal.h"

#ifdef __APPLE__
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char *m_strdup(const char *s) {
  size_t n;
  char *d;
  if (!s) s = "";
  n = strlen(s);
  d = (char *)malloc(n + 1u);
  if (d) memcpy(d, s, n + 1u);
  return d;
}

static void m_init_data_dir(struct capy_platform *p) {
  if (p->data_dir[0]) return;
  @autoreleasepool {
    NSString *base = [NSHomeDirectory()
        stringByAppendingPathComponent:@"Library/Application Support/CapyBrowser"];
    NSString *sdir = [base stringByAppendingPathComponent:@"storage"];
    [[NSFileManager defaultManager] createDirectoryAtPath:sdir
                              withIntermediateDirectories:YES
                                               attributes:nil
                                                    error:nil];
    strncpy(p->data_dir, [base UTF8String], sizeof(p->data_dir) - 1u);
    p->data_dir[sizeof(p->data_dir) - 1u] = '\0';
  }
}

static void m_origin_path(struct capy_platform *p, const char *origin,
                          char *out, size_t cap) {
  uint64_t h = UINT64_C(14695981039346656037);
  size_t i;
  m_init_data_dir(p);
  for (i = 0u; origin && origin[i]; ++i) {
    h ^= (unsigned char)origin[i];
    h *= UINT64_C(1099511628211);
  }
  snprintf(out, cap, "%s/storage/%016llx.kv",
           p->data_dir, (unsigned long long)h);
}

static void m_hex_enc(const char *in, char *out, size_t cap) {
  static const char hx[] = "0123456789abcdef";
  size_t i = 0u, o = 0u;
  while (in && in[i] && o + 3u < cap) {
    unsigned char c = (unsigned char)in[i++];
    out[o++] = hx[c >> 4];
    out[o++] = hx[c & 0x0Fu];
  }
  out[o] = '\0';
}

static void m_hex_dec(const char *in, char *out, size_t cap) {
  size_t i = 0u, o = 0u;
  while (in && in[i] && in[i + 1u] && o + 1u < cap) {
    unsigned hi = 0u, lo = 0u;
    char a = in[i], b = in[i + 1u];
    if (a >= '0' && a <= '9') hi = (unsigned)(a - '0');
    else if (a >= 'a' && a <= 'f') hi = (unsigned)(a - 'a' + 10);
    else break;
    if (b >= '0' && b <= '9') lo = (unsigned)(b - '0');
    else if (b >= 'a' && b <= 'f') lo = (unsigned)(b - 'a' + 10);
    else break;
    out[o++] = (char)((hi << 4) | lo);
    i += 2u;
  }
  out[o] = '\0';
}

static void m_mem_set(struct capy_platform *p, const char *origin,
                      int is_sess, const char *k, const char *v) {
  struct capy_mac_kv *it;
  for (it = p->mem_store; it; it = it->next) {
    if (it->is_session == is_sess && strcmp(it->origin, origin) == 0 &&
        strcmp(it->key, k) == 0) {
      free(it->val);
      it->val = m_strdup(v);
      return;
    }
  }
  it = (struct capy_mac_kv *)calloc(1u, sizeof(*it));
  if (!it) return;
  it->origin = m_strdup(origin);
  it->key = m_strdup(k);
  it->val = m_strdup(v);
  it->is_session = is_sess;
  it->next = p->mem_store;
  p->mem_store = it;
}

static int m_mem_get(const struct capy_platform *p, const char *origin,
                     int is_sess, const char *k, char *out, size_t cap) {
  const struct capy_mac_kv *it;
  for (it = p->mem_store; it; it = it->next) {
    if (it->is_session == is_sess && strcmp(it->origin, origin) == 0 &&
        strcmp(it->key, k) == 0) {
      snprintf(out, cap, "%s", it->val ? it->val : "");
      return 1;
    }
  }
  return 0;
}

static void m_mem_del(struct capy_platform *p, const char *origin,
                      int is_sess, const char *k) {
  struct capy_mac_kv **pp = &p->mem_store;
  while (*pp) {
    struct capy_mac_kv *it = *pp;
    if (it->is_session == is_sess && strcmp(it->origin, origin) == 0 &&
        strcmp(it->key, k) == 0) {
      *pp = it->next;
      free(it->origin); free(it->key); free(it->val); free(it);
      return;
    }
    pp = &it->next;
  }
}

static void m_mem_clr(struct capy_platform *p, const char *origin, int is_sess) {
  struct capy_mac_kv **pp = &p->mem_store;
  while (*pp) {
    struct capy_mac_kv *it = *pp;
    if (it->is_session == is_sess && strcmp(it->origin, origin) == 0) {
      *pp = it->next;
      free(it->origin); free(it->key); free(it->val); free(it);
      continue;
    }
    pp = &it->next;
  }
}

static void m_disk_save(struct capy_platform *p, const char *origin) {
  char path[640], tmp[650], oh[512];
  FILE *fp;
  const struct capy_mac_kv *it;
  m_origin_path(p, origin, path, sizeof(path));
  snprintf(tmp, sizeof(tmp), "%s.tmp", path);
  fp = fopen(tmp, "wb");
  if (!fp) return;
  m_hex_enc(origin, oh, sizeof(oh));
  fprintf(fp, "ORIGIN=%s\n", oh);
  for (it = p->mem_store; it; it = it->next) {
    char kh[512], vh[4096];
    if (it->is_session || strcmp(it->origin, origin) != 0) continue;
    m_hex_enc(it->key, kh, sizeof(kh));
    m_hex_enc(it->val ? it->val : "", vh, sizeof(vh));
    fprintf(fp, "%s=%s\n", kh, vh);
  }
  if (fclose(fp) == 0) rename(tmp, path);
  else unlink(tmp);
}

static void m_disk_load(struct capy_platform *p, const char *origin) {
  char path[640], line[4608], dec_o[256];
  FILE *fp;
  int verified = 0;
  m_origin_path(p, origin, path, sizeof(path));
  fp = fopen(path, "rb");
  if (!fp) return;
  while (fgets(line, (int)sizeof(line), fp)) {
    char *eq, *nl = strpbrk(line, "\r\n");
    if (nl) *nl = '\0';
    if (!verified) {
      if (strncmp(line, "ORIGIN=", 7u) != 0) break;
      m_hex_dec(line + 7u, dec_o, sizeof(dec_o));
      if (strcmp(dec_o, origin) != 0) break;
      verified = 1;
      continue;
    }
    eq = strchr(line, '=');
    if (!eq) continue;
    *eq = '\0';
    {
      char k[256], v[2048];
      m_hex_dec(line, k, sizeof(k));
      m_hex_dec(eq + 1, v, sizeof(v));
      if (!m_mem_get(p, origin, 0, k, v, 1u))
        m_mem_set(p, origin, 0, k, v);
    }
  }
  fclose(fp);
}

int capy_plat_storage_get(struct capy_platform *p, const char *origin,
                          int is_session, const char *key,
                          char *out_val, size_t out_cap) {
  if (!p || !origin || !key || !out_val || out_cap == 0u) return -1;
  out_val[0] = '\0';
  if (!is_session) m_disk_load(p, origin);
  return m_mem_get(p, origin, is_session, key, out_val, out_cap) ? 0 : -1;
}

int capy_plat_storage_set(struct capy_platform *p, const char *origin,
                          int is_session, int ephemeral,
                          const char *key, const char *val) {
  if (!p || !origin || !key || !val) return -1;
  m_mem_set(p, origin, is_session, key, val);
  if (!is_session && !ephemeral) m_disk_save(p, origin);
  return 0;
}

int capy_plat_storage_del(struct capy_platform *p, const char *origin,
                          int is_session, int ephemeral, const char *key) {
  if (!p || !origin || !key) return -1;
  m_mem_del(p, origin, is_session, key);
  if (!is_session && !ephemeral) m_disk_save(p, origin);
  return 0;
}

int capy_plat_storage_clr(struct capy_platform *p, const char *origin,
                          int is_session, int ephemeral) {
  char path[640];
  if (!p || !origin) return -1;
  m_mem_clr(p, origin, is_session);
  if (!is_session && !ephemeral) {
    m_origin_path(p, origin, path, sizeof(path));
    unlink(path);
  }
  return 0;
}

static void aq_cb(void *ud, AudioQueueRef aq, AudioQueueBufferRef buf) {
  (void)ud; (void)aq; (void)buf;
}

int capy_plat_audio_open(struct capy_platform *p, uint32_t sr, uint16_t ch) {
  AudioStreamBasicDescription fmt;
  size_t i;
  if (!p || sr < 8000u || sr > 192000u || ch < 1u || ch > 2u) return -1;
  capy_plat_audio_close(p);
  memset(&fmt, 0, sizeof(fmt));
  fmt.mSampleRate = (Float64)sr;
  fmt.mFormatID = kAudioFormatLinearPCM;
  fmt.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
  fmt.mBytesPerPacket = (UInt32)(ch * 2u);
  fmt.mFramesPerPacket = 1u;
  fmt.mBytesPerFrame = (UInt32)(ch * 2u);
  fmt.mChannelsPerFrame = ch;
  fmt.mBitsPerChannel = 16u;
  if (AudioQueueNewOutput(&fmt, aq_cb, p, NULL, NULL, 0, &p->audio_q) != noErr) {
    p->audio_q = NULL;
    return -1;
  }
  for (i = 0u; i < MAC_AUDIO_BUFS; ++i) {
    if (AudioQueueAllocateBuffer(p->audio_q, 16384u, &p->audio_bufs[i]) != noErr) {
      capy_plat_audio_close(p);
      return -1;
    }
  }
  p->audio_sr = sr;
  p->audio_ch = ch;
  p->audio_idx = 0u;
  AudioQueueStart(p->audio_q, NULL);
  return 0;
}

int capy_plat_audio_write(struct capy_platform *p, const int16_t *pcm, size_t frames) {
  AudioQueueBufferRef buf;
  size_t bytes;
  if (!p || !p->audio_q || !pcm || frames == 0u) return -1;
  buf = p->audio_bufs[p->audio_idx % MAC_AUDIO_BUFS];
  if (!buf) return -1;
  bytes = frames * (size_t)p->audio_ch * sizeof(int16_t);
  if (bytes > buf->mAudioDataBytesCapacity) bytes = buf->mAudioDataBytesCapacity;
  memcpy(buf->mAudioData, pcm, bytes);
  buf->mAudioDataByteSize = (UInt32)bytes;
  if (AudioQueueEnqueueBuffer(p->audio_q, buf, 0, NULL) != noErr) return -1;
  p->audio_idx = (p->audio_idx + 1u) % MAC_AUDIO_BUFS;
  return 0;
}

void capy_plat_audio_close(struct capy_platform *p) {
  if (!p) return;
  if (p->audio_q) {
    AudioQueueStop(p->audio_q, true);
    AudioQueueDispose(p->audio_q, true);
    p->audio_q = NULL;
  }
  memset(p->audio_bufs, 0, sizeof(p->audio_bufs));
}

void plat_macos_sys_destroy(struct capy_platform *p) {
  struct capy_mac_kv *it;
  if (!p) return;
  capy_plat_audio_close(p);
  it = p->mem_store;
  while (it) {
    struct capy_mac_kv *nx = it->next;
    free(it->origin); free(it->key); free(it->val); free(it);
    it = nx;
  }
  p->mem_store = NULL;
}
#endif /* __APPLE__ */
