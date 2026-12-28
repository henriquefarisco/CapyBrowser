/*
 * Windows PAL system services: origin-scoped persistent storage under
 * %LOCALAPPDATA%\CapyBrowser (FNV-1a origin hash + collision check +
 * ephemeral in-memory map) and WinMM PCM audio sink (waveOut*).
 * Guarded by _WIN32; compile-untested on Linux host.
 */
#include "plat_win32_internal.h"

#ifdef _WIN32
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma comment(lib, "winmm.lib")

static char *w_strdup(const char *s) {
  size_t n;
  char *d;
  if (!s) s = "";
  n = strlen(s);
  d = (char *)malloc(n + 1u);
  if (d) memcpy(d, s, n + 1u);
  return d;
}

static void w_init_data_dir(struct capy_platform *p) {
  PWSTR wp = NULL;
  if (p->data_dir[0]) return;
  if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &wp)) && wp) {
    char base[480];
    WideCharToMultiByte(CP_UTF8, 0, wp, -1, base, (int)sizeof(base), NULL, NULL);
    base[sizeof(base) - 1u] = '\0';
    CoTaskMemFree(wp);
    snprintf(p->data_dir, sizeof(p->data_dir), "%s\\CapyBrowser", base);
    CreateDirectoryA(p->data_dir, NULL);
    {
      char sdir[540];
      snprintf(sdir, sizeof(sdir), "%s\\storage", p->data_dir);
      CreateDirectoryA(sdir, NULL);
    }
  } else {
    snprintf(p->data_dir, sizeof(p->data_dir), ".");
  }
}

static void w_origin_path(struct capy_platform *p, const char *origin,
                          char *out, size_t cap) {
  uint64_t h = UINT64_C(14695981039346656037);
  size_t i;
  w_init_data_dir(p);
  for (i = 0u; origin && origin[i]; ++i) {
    h ^= (unsigned char)origin[i];
    h *= UINT64_C(1099511628211);
  }
  snprintf(out, cap, "%s\\storage\\%016llx.kv",
           p->data_dir, (unsigned long long)h);
}

static void w_hex_enc(const char *in, char *out, size_t cap) {
  static const char hx[] = "0123456789abcdef";
  size_t i = 0u, o = 0u;
  while (in && in[i] && o + 3u < cap) {
    unsigned char c = (unsigned char)in[i++];
    out[o++] = hx[c >> 4];
    out[o++] = hx[c & 0x0Fu];
  }
  out[o] = '\0';
}

static void w_hex_dec(const char *in, char *out, size_t cap) {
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

static void w_mem_set(struct capy_platform *p, const char *origin,
                      int is_sess, const char *k, const char *v) {
  struct capy_win_kv *it;
  for (it = p->mem_store; it; it = it->next) {
    if (it->is_session == is_sess && strcmp(it->origin, origin) == 0 &&
        strcmp(it->key, k) == 0) {
      free(it->val);
      it->val = w_strdup(v);
      return;
    }
  }
  it = (struct capy_win_kv *)calloc(1u, sizeof(*it));
  if (!it) return;
  it->origin = w_strdup(origin);
  it->key = w_strdup(k);
  it->val = w_strdup(v);
  it->is_session = is_sess;
  it->next = p->mem_store;
  p->mem_store = it;
}

static int w_mem_get(const struct capy_platform *p, const char *origin,
                     int is_sess, const char *k, char *out, size_t cap) {
  const struct capy_win_kv *it;
  for (it = p->mem_store; it; it = it->next) {
    if (it->is_session == is_sess && strcmp(it->origin, origin) == 0 &&
        strcmp(it->key, k) == 0) {
      snprintf(out, cap, "%s", it->val ? it->val : "");
      return 1;
    }
  }
  return 0;
}

static void w_mem_del(struct capy_platform *p, const char *origin,
                      int is_sess, const char *k) {
  struct capy_win_kv **pp = &p->mem_store;
  while (*pp) {
    struct capy_win_kv *it = *pp;
    if (it->is_session == is_sess && strcmp(it->origin, origin) == 0 &&
        strcmp(it->key, k) == 0) {
      *pp = it->next;
      free(it->origin); free(it->key); free(it->val); free(it);
      return;
    }
    pp = &it->next;
  }
}

static void w_mem_clr(struct capy_platform *p, const char *origin, int is_sess) {
  struct capy_win_kv **pp = &p->mem_store;
  while (*pp) {
    struct capy_win_kv *it = *pp;
    if (it->is_session == is_sess && strcmp(it->origin, origin) == 0) {
      *pp = it->next;
      free(it->origin); free(it->key); free(it->val); free(it);
      continue;
    }
    pp = &it->next;
  }
}

static void w_disk_save(struct capy_platform *p, const char *origin) {
  char path[640], tmp[650], oh[512];
  FILE *fp;
  const struct capy_win_kv *it;
  w_origin_path(p, origin, path, sizeof(path));
  snprintf(tmp, sizeof(tmp), "%s.tmp", path);
  fp = fopen(tmp, "wb");
  if (!fp) return;
  w_hex_enc(origin, oh, sizeof(oh));
  fprintf(fp, "ORIGIN=%s\n", oh);
  for (it = p->mem_store; it; it = it->next) {
    char kh[512], vh[4096];
    if (it->is_session || strcmp(it->origin, origin) != 0) continue;
    w_hex_enc(it->key, kh, sizeof(kh));
    w_hex_enc(it->val ? it->val : "", vh, sizeof(vh));
    fprintf(fp, "%s=%s\n", kh, vh);
  }
  if (fclose(fp) == 0) MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING);
  else DeleteFileA(tmp);
}

static void w_disk_load(struct capy_platform *p, const char *origin) {
  char path[640], line[4608], dec_o[256];
  FILE *fp;
  int verified = 0;
  w_origin_path(p, origin, path, sizeof(path));
  fp = fopen(path, "rb");
  if (!fp) return;
  while (fgets(line, (int)sizeof(line), fp)) {
    char *eq, *nl = strpbrk(line, "\r\n");
    if (nl) *nl = '\0';
    if (!verified) {
      if (strncmp(line, "ORIGIN=", 7u) != 0) break;
      w_hex_dec(line + 7u, dec_o, sizeof(dec_o));
      if (strcmp(dec_o, origin) != 0) break;
      verified = 1;
      continue;
    }
    eq = strchr(line, '=');
    if (!eq) continue;
    *eq = '\0';
    {
      char k[256], v[2048];
      w_hex_dec(line, k, sizeof(k));
      w_hex_dec(eq + 1, v, sizeof(v));
      if (!w_mem_get(p, origin, 0, k, v, 1u))
        w_mem_set(p, origin, 0, k, v);
    }
  }
  fclose(fp);
}

int capy_plat_storage_get(struct capy_platform *p, const char *origin,
                          int is_session, const char *key,
                          char *out_val, size_t out_cap) {
  if (!p || !origin || !key || !out_val || out_cap == 0u) return -1;
  out_val[0] = '\0';
  if (!is_session) w_disk_load(p, origin);
  return w_mem_get(p, origin, is_session, key, out_val, out_cap) ? 0 : -1;
}

int capy_plat_storage_set(struct capy_platform *p, const char *origin,
                          int is_session, int ephemeral,
                          const char *key, const char *val) {
  if (!p || !origin || !key || !val) return -1;
  w_mem_set(p, origin, is_session, key, val);
  if (!is_session && !ephemeral) w_disk_save(p, origin);
  return 0;
}

int capy_plat_storage_del(struct capy_platform *p, const char *origin,
                          int is_session, int ephemeral, const char *key) {
  if (!p || !origin || !key) return -1;
  w_mem_del(p, origin, is_session, key);
  if (!is_session && !ephemeral) w_disk_save(p, origin);
  return 0;
}

int capy_plat_storage_clr(struct capy_platform *p, const char *origin,
                          int is_session, int ephemeral) {
  char path[640];
  if (!p || !origin) return -1;
  w_mem_clr(p, origin, is_session);
  if (!is_session && !ephemeral) {
    w_origin_path(p, origin, path, sizeof(path));
    DeleteFileA(path);
  }
  return 0;
}

int capy_plat_audio_open(struct capy_platform *p, uint32_t sr, uint16_t ch) {
  WAVEFORMATEX wf;
  if (!p || sr < 8000u || sr > 192000u || ch < 1u || ch > 2u) return -1;
  capy_plat_audio_close(p);
  memset(&wf, 0, sizeof(wf));
  wf.wFormatTag = WAVE_FORMAT_PCM;
  wf.nChannels = ch;
  wf.nSamplesPerSec = sr;
  wf.wBitsPerSample = 16;
  wf.nBlockAlign = (WORD)(ch * 2u);
  wf.nAvgBytesPerSec = sr * wf.nBlockAlign;
  if (waveOutOpen(&p->wave_out, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
    p->wave_out = NULL;
    return -1;
  }
  p->audio_sr = sr;
  p->audio_ch = ch;
  p->audio_idx = 0u;
  return 0;
}

int capy_plat_audio_write(struct capy_platform *p, const int16_t *pcm, size_t frames) {
  size_t idx, bytes;
  WAVEHDR *hdr;
  if (!p || !p->wave_out || !pcm || frames == 0u) return -1;
  idx = p->audio_idx % WIN_AUDIO_BUFS;
  hdr = &p->audio_hdr[idx];
  if (hdr->dwFlags & WHDR_PREPARED) {
    waveOutUnprepareHeader(p->wave_out, hdr, sizeof(*hdr));
    memset(hdr, 0, sizeof(*hdr));
  }
  bytes = frames * (size_t)p->audio_ch * sizeof(int16_t);
  if (bytes > p->audio_cap[idx]) {
    uint8_t *nb = (uint8_t *)realloc(p->audio_buf[idx], bytes);
    if (!nb) return -1;
    p->audio_buf[idx] = nb;
    p->audio_cap[idx] = bytes;
  }
  memcpy(p->audio_buf[idx], pcm, bytes);
  memset(hdr, 0, sizeof(*hdr));
  hdr->lpData = (LPSTR)p->audio_buf[idx];
  hdr->dwBufferLength = (DWORD)bytes;
  if (waveOutPrepareHeader(p->wave_out, hdr, sizeof(*hdr)) != MMSYSERR_NOERROR)
    return -1;
  if (waveOutWrite(p->wave_out, hdr, sizeof(*hdr)) != MMSYSERR_NOERROR) {
    waveOutUnprepareHeader(p->wave_out, hdr, sizeof(*hdr));
    return -1;
  }
  p->audio_idx = (idx + 1u) % WIN_AUDIO_BUFS;
  return 0;
}

void capy_plat_audio_close(struct capy_platform *p) {
  size_t i;
  if (!p) return;
  if (p->wave_out) {
    waveOutReset(p->wave_out);
    for (i = 0u; i < WIN_AUDIO_BUFS; ++i) {
      if (p->audio_hdr[i].dwFlags & WHDR_PREPARED)
        waveOutUnprepareHeader(p->wave_out, &p->audio_hdr[i], sizeof(WAVEHDR));
      memset(&p->audio_hdr[i], 0, sizeof(WAVEHDR));
    }
    waveOutClose(p->wave_out);
    p->wave_out = NULL;
  }
  for (i = 0u; i < WIN_AUDIO_BUFS; ++i) {
    free(p->audio_buf[i]);
    p->audio_buf[i] = NULL;
    p->audio_cap[i] = 0u;
  }
}

void plat_win32_sys_destroy(struct capy_platform *p) {
  struct capy_win_kv *it;
  if (!p) return;
  capy_plat_audio_close(p);
  it = p->mem_store;
  while (it) {
    struct capy_win_kv *nx = it->next;
    free(it->origin); free(it->key); free(it->val); free(it);
    it = nx;
  }
  p->mem_store = NULL;
}
#endif /* _WIN32 */
