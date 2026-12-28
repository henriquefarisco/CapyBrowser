/*
 * Linux PAL system services: monotonic clock, origin-scoped persistent
 * storage (XDG data dir + ephemeral in-memory map), safe file saving,
 * and honest PCM audio sink stub (PulseAudio/ALSA optional at build time).
 */
#define _POSIX_C_SOURCE 200809L

#include "plat_linux_internal.h"

#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define STORAGE_MAX_ORIGINS_LEN 256u
#define STORAGE_MAX_LINE 4096u

static void ensure_dir_recursive(const char *path) {
  char tmp[512];
  size_t len, i;
  if (!path || !path[0]) return;
  len = strlen(path);
  if (len >= sizeof(tmp)) return;
  memcpy(tmp, path, len + 1u);
  for (i = 1u; i < len; ++i) {
    if (tmp[i] == '/') {
      tmp[i] = '\0';
      (void)mkdir(tmp, 0700);
      tmp[i] = '/';
    }
  }
  (void)mkdir(tmp, 0700);
}

static void init_data_dir(struct capy_platform *plat) {
  const char *xdg = getenv("XDG_DATA_HOME");
  const char *home = getenv("HOME");
  if (xdg && xdg[0] == '/') {
    snprintf(plat->data_dir, sizeof(plat->data_dir),
             "%s/capybrowser/storage", xdg);
  } else if (home && home[0] == '/') {
    snprintf(plat->data_dir, sizeof(plat->data_dir),
             "%s/.local/share/capybrowser/storage", home);
  } else {
    snprintf(plat->data_dir, sizeof(plat->data_dir),
             "/tmp/capybrowser-%lu/storage", (unsigned long)getuid());
  }
}

static void fnv1a_origin_file(const struct capy_platform *plat,
                              const char *origin, char *out, size_t cap) {
  uint64_t h = 14695981039346656037ULL;
  size_t i = 0u;
  const char *s = origin ? origin : "null";
  while (s[i] && i < STORAGE_MAX_ORIGINS_LEN) {
    h ^= (unsigned char)s[i];
    h *= 1099511628211ULL;
    i++;
  }
  snprintf(out, cap, "%s/%016llx.kv", plat->data_dir,
           (unsigned long long)h);
}

static char *dup_str(const char *s) {
  size_t n = s ? strlen(s) : 0u;
  char *p = (char *)malloc(n + 1u);
  if (!p) return NULL;
  if (n > 0u) memcpy(p, s, n);
  p[n] = '\0';
  return p;
}

static void mem_kv_free_all(struct capy_mem_kv *head) {
  while (head) {
    struct capy_mem_kv *next = head->next;
    free(head->origin);
    free(head->key);
    free(head->val);
    free(head);
    head = next;
  }
}

static int mem_kv_get(const struct capy_platform *plat, const char *origin,
                      int is_session, const char *key,
                      char *out, size_t cap) {
  const struct capy_mem_kv *it = plat->mem_store;
  while (it) {
    if (it->is_session == is_session &&
        strcmp(it->origin, origin) == 0 &&
        strcmp(it->key, key) == 0) {
      size_t n = strlen(it->val);
      if (n >= cap) n = cap - 1u;
      memcpy(out, it->val, n);
      out[n] = '\0';
      return 1;
    }
    it = it->next;
  }
  return 0;
}

static int mem_kv_set(struct capy_platform *plat, const char *origin,
                      int is_session, const char *key, const char *val) {
  struct capy_mem_kv *it = plat->mem_store;
  while (it) {
    if (it->is_session == is_session &&
        strcmp(it->origin, origin) == 0 &&
        strcmp(it->key, key) == 0) {
      char *nv = dup_str(val);
      if (!nv) return -1;
      free(it->val);
      it->val = nv;
      return 0;
    }
    it = it->next;
  }
  it = (struct capy_mem_kv *)calloc(1u, sizeof(*it));
  if (!it) return -1;
  it->origin = dup_str(origin);
  it->key = dup_str(key);
  it->val = dup_str(val);
  it->is_session = is_session;
  if (!it->origin || !it->key || !it->val) {
    free(it->origin); free(it->key); free(it->val); free(it);
    return -1;
  }
  it->next = plat->mem_store;
  plat->mem_store = it;
  return 0;
}

static void mem_kv_del(struct capy_platform *plat, const char *origin,
                       int is_session, const char *key) {
  struct capy_mem_kv **pp = &plat->mem_store;
  while (*pp) {
    struct capy_mem_kv *cur = *pp;
    if (cur->is_session == is_session &&
        strcmp(cur->origin, origin) == 0 &&
        strcmp(cur->key, key) == 0) {
      *pp = cur->next;
      free(cur->origin); free(cur->key); free(cur->val); free(cur);
      return;
    }
    pp = &cur->next;
  }
}

static void mem_kv_clr(struct capy_platform *plat, const char *origin,
                       int is_session) {
  struct capy_mem_kv **pp = &plat->mem_store;
  while (*pp) {
    struct capy_mem_kv *cur = *pp;
    if (cur->is_session == is_session && strcmp(cur->origin, origin) == 0) {
      *pp = cur->next;
      free(cur->origin); free(cur->key); free(cur->val); free(cur);
    } else {
      pp = &cur->next;
    }
  }
}

/* Hex encode/decode so keys & values with tabs/newlines stay intact. */
static void hex_encode(const char *in, FILE *fp) {
  static const char hex[] = "0123456789abcdef";
  const unsigned char *p = (const unsigned char *)in;
  while (*p) {
    unsigned char c = *p++;
    fputc(hex[(c >> 4) & 0xFu], fp);
    fputc(hex[c & 0xFu], fp);
  }
}

static int hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static int hex_decode(const char *in, size_t n, char *out, size_t cap) {
  size_t i, o = 0u;
  if ((n & 1u) != 0u) return -1;
  for (i = 0u; i < n; i += 2u) {
    int hi = hex_val(in[i]), lo = hex_val(in[i + 1u]);
    if (hi < 0 || lo < 0) return -1;
    if (o + 1u >= cap) break;
    out[o++] = (char)((hi << 4) | lo);
  }
  out[o] = '\0';
  return (int)o;
}

static void disk_load_origin(struct capy_platform *plat, const char *origin) {
  char path[640], line[STORAGE_MAX_LINE];
  FILE *fp;
  fnv1a_origin_file(plat, origin, path, sizeof(path));
  fp = fopen(path, "r");
  if (!fp) return;
  while (fgets(line, (int)sizeof(line), fp)) {
    char *sep, *nl, *sep2;
    char d_orig[320], d_key[512], d_val[2048];
    nl = strchr(line, '\n');
    if (nl) *nl = '\0';
    sep = strchr(line, '\t');
    if (!sep) continue;
    *sep = '\0';
    sep2 = strchr(sep + 1, '\t');
    if (!sep2) continue;
    *sep2 = '\0';
    if (hex_decode(line, strlen(line), d_orig, sizeof(d_orig)) < 0) continue;
    if (strcmp(d_orig, origin) != 0) continue; /* hash collision guard */
    if (hex_decode(sep + 1, strlen(sep + 1), d_key, sizeof(d_key)) < 0) continue;
    if (hex_decode(sep2 + 1, strlen(sep2 + 1), d_val, sizeof(d_val)) < 0) continue;
    (void)mem_kv_set(plat, origin, 0, d_key, d_val);
  }
  fclose(fp);
}

static void disk_save_origin(const struct capy_platform *plat,
                             const char *origin) {
  char path[640], tmp[656];
  FILE *fp;
  const struct capy_mem_kv *it;
  int fd;
  ensure_dir_recursive(plat->data_dir);
  fnv1a_origin_file(plat, origin, path, sizeof(path));
  snprintf(tmp, sizeof(tmp), "%s.XXXXXX", path);
  fd = mkstemp(tmp);
  if (fd < 0) return;
  fp = fdopen(fd, "w");
  if (!fp) { close(fd); unlink(tmp); return; }
  for (it = plat->mem_store; it; it = it->next) {
    if (it->is_session != 0 || strcmp(it->origin, origin) != 0) continue;
    hex_encode(it->origin, fp);
    fputc('\t', fp);
    hex_encode(it->key, fp);
    fputc('\t', fp);
    hex_encode(it->val, fp);
    fputc('\n', fp);
  }
  if (fclose(fp) == 0) {
    (void)rename(tmp, path);
  } else {
    unlink(tmp);
  }
}

struct capy_platform *capy_plat_create(void) {
  struct capy_platform *plat =
      (struct capy_platform *)calloc(1u, sizeof(*plat));
  if (!plat) return NULL;
  plat->audio_fd = -1;
  init_data_dir(plat);
  return plat;
}

void capy_plat_destroy(struct capy_platform *plat) {
  if (!plat) return;
  capy_plat_audio_close(plat);
  if (plat->win) {
    plat_linux_win_destroy(plat->win);
    plat->win = NULL;
  }
  if (plat->font) {
    plat_linux_font_destroy(plat->font);
    plat->font = NULL;
  }
  plat_linux_net_destroy(plat);
  mem_kv_free_all(plat->mem_store);
  plat->mem_store = NULL;
  free(plat);
}

uint64_t capy_plat_now_ms(void) {
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0u;
  return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

int capy_plat_storage_get(struct capy_platform *plat, const char *origin,
                          int is_session, const char *key,
                          char *out_val, size_t out_cap) {
  if (!plat || !origin || !key || !out_val || out_cap == 0u) return -1;
  out_val[0] = '\0';
  if (mem_kv_get(plat, origin, is_session, key, out_val, out_cap)) return 1;
  if (!is_session) {
    disk_load_origin(plat, origin);
    if (mem_kv_get(plat, origin, 0, key, out_val, out_cap)) return 1;
  }
  return 0;
}

int capy_plat_storage_set(struct capy_platform *plat, const char *origin,
                          int is_session, int ephemeral,
                          const char *key, const char *val) {
  int rc;
  if (!plat || !origin || !key || !val) return -1;
  if (!is_session && !ephemeral) {
    char dummy[8];
    if (!mem_kv_get(plat, origin, 0, key, dummy, sizeof(dummy)))
      disk_load_origin(plat, origin);
  }
  rc = mem_kv_set(plat, origin, is_session, key, val);
  if (rc == 0 && !is_session && !ephemeral) disk_save_origin(plat, origin);
  return rc;
}

int capy_plat_storage_del(struct capy_platform *plat, const char *origin,
                          int is_session, int ephemeral, const char *key) {
  if (!plat || !origin || !key) return -1;
  if (!is_session && !ephemeral) disk_load_origin(plat, origin);
  mem_kv_del(plat, origin, is_session, key);
  if (!is_session && !ephemeral) disk_save_origin(plat, origin);
  return 0;
}

int capy_plat_storage_clr(struct capy_platform *plat, const char *origin,
                          int is_session, int ephemeral) {
  if (!plat || !origin) return -1;
  mem_kv_clr(plat, origin, is_session);
  if (!is_session && !ephemeral) {
    char path[640];
    fnv1a_origin_file(plat, origin, path, sizeof(path));
    (void)unlink(path);
  }
  return 0;
}

int capy_plat_download_dir(char *out, size_t cap) {
  const char *xdg, *home;
  if (!out || cap == 0u) return -1;
  xdg = getenv("XDG_DOWNLOAD_DIR");
  home = getenv("HOME");
  if (xdg && xdg[0] == '/') {
    snprintf(out, cap, "%s", xdg);
  } else if (home && home[0] == '/') {
    snprintf(out, cap, "%s/Downloads", home);
  } else {
    snprintf(out, cap, "/tmp");
  }
  return 0;
}

int capy_plat_save_file(const char *dir, const char *sanitized_name,
                        const uint8_t *data, size_t len,
                        char *out_path, size_t out_cap) {
  char safe[256], full[768];
  const char *base;
  size_t i = 0u, o = 0u;
  FILE *fp;
  if (!dir || !sanitized_name || (!data && len > 0u)) return -1;
  base = sanitized_name;
  for (i = 0u; sanitized_name[i]; ++i) {
    if (sanitized_name[i] == '/' || sanitized_name[i] == '\\')
      base = sanitized_name + i + 1u;
  }
  i = 0u;
  while (base[i] && o + 1u < sizeof(safe)) {
    unsigned char c = (unsigned char)base[i++];
    if (c < 0x20u || c == 0x7Fu) continue;
    safe[o++] = (char)c;
  }
  safe[o] = '\0';
  if (o == 0u || strcmp(safe, ".") == 0 || strcmp(safe, "..") == 0)
    snprintf(safe, sizeof(safe), "download");
  ensure_dir_recursive(dir);
  snprintf(full, sizeof(full), "%s/%s", dir, safe);
  fp = fopen(full, "wb");
  if (!fp) return -1;
  if (len > 0u && fwrite(data, 1u, len, fp) != len) {
    fclose(fp);
    (void)unlink(full);
    return -1;
  }
  if (fclose(fp) != 0) return -1;
  if (out_path && out_cap > 0u) {
    snprintf(out_path, out_cap, "%s", full);
  }
  return 0;
}

struct capy_pa_sample_spec {
  int format;
  uint32_t rate;
  uint8_t channels;
};

int capy_plat_audio_open(struct capy_platform *plat, uint32_t sample_rate,
                         uint16_t channels) {
  void *dl, *sym;
  if (!plat || sample_rate < 8000u || sample_rate > 192000u ||
      channels < 1u || channels > 2u)
    return -1;
  capy_plat_audio_close(plat);

  /* Try PulseAudio / PipeWire-pulse simple API first (zero dev-header req). */
  dl = dlopen("libpulse-simple.so.0", RTLD_LAZY | RTLD_LOCAL);
  if (dl) {
    void *(*pa_new)(const char *, const char *, int, const char *, const char *,
                    const struct capy_pa_sample_spec *, const void *,
                    const void *, int *) = NULL;
    int (*pa_write)(void *, const void *, size_t, int *) = NULL;
    void (*pa_free)(void *) = NULL;
    sym = dlsym(dl, "pa_simple_new");
    if (sym) memcpy(&pa_new, &sym, sizeof(pa_new));
    sym = dlsym(dl, "pa_simple_write");
    if (sym) memcpy(&pa_write, &sym, sizeof(pa_write));
    sym = dlsym(dl, "pa_simple_free");
    if (sym) memcpy(&pa_free, &sym, sizeof(pa_free));
    if (pa_new && pa_write && pa_free) {
      struct capy_pa_sample_spec ss;
      int err = 0;
      void *h;
      ss.format = 3; /* PA_SAMPLE_S16LE */
      ss.rate = sample_rate;
      ss.channels = (uint8_t)channels;
      h = pa_new(NULL, "CapyBrowser", 1 /* PA_STREAM_PLAYBACK */, NULL,
                 "Media", &ss, NULL, NULL, &err);
      if (h) {
        plat->audio_dl = dl;
        plat->audio_handle = h;
        plat->audio_kind = 1;
        plat->audio_sr = sample_rate;
        plat->audio_ch = channels;
        plat->pa_write = pa_write;
        plat->pa_free = pa_free;
        return 0;
      }
    }
    dlclose(dl);
  }

  /* Fallback: ALSA runtime library (libasound.so.2). */
  dl = dlopen("libasound.so.2", RTLD_LAZY | RTLD_LOCAL);
  if (dl) {
    int (*snd_open)(void **, const char *, int, int) = NULL;
    int (*snd_set_params)(void *, int, int, unsigned int, unsigned int,
                          int, unsigned int) = NULL;
    long (*snd_writei)(void *, const void *, unsigned long) = NULL;
    int (*snd_recover)(void *, int, int) = NULL;
    int (*snd_close)(void *) = NULL;
    sym = dlsym(dl, "snd_pcm_open");
    if (sym) memcpy(&snd_open, &sym, sizeof(snd_open));
    sym = dlsym(dl, "snd_pcm_set_params");
    if (sym) memcpy(&snd_set_params, &sym, sizeof(snd_set_params));
    sym = dlsym(dl, "snd_pcm_writei");
    if (sym) memcpy(&snd_writei, &sym, sizeof(snd_writei));
    sym = dlsym(dl, "snd_pcm_recover");
    if (sym) memcpy(&snd_recover, &sym, sizeof(snd_recover));
    sym = dlsym(dl, "snd_pcm_close");
    if (sym) memcpy(&snd_close, &sym, sizeof(snd_close));
    if (snd_open && snd_set_params && snd_writei && snd_close) {
      void *pcm = NULL;
      if (snd_open(&pcm, "default", 0 /* PLAYBACK */, 0) == 0 && pcm) {
        if (snd_set_params(pcm, 2 /* S16_LE */, 3 /* RW_INTERLEAVED */,
                           channels, sample_rate, 1, 100000u) == 0) {
          plat->audio_dl = dl;
          plat->audio_handle = pcm;
          plat->audio_kind = 2;
          plat->audio_sr = sample_rate;
          plat->audio_ch = channels;
          plat->alsa_writei = snd_writei;
          plat->alsa_recover = snd_recover;
          plat->alsa_close = snd_close;
          return 0;
        }
        snd_close(pcm);
      }
    }
    dlclose(dl);
  }
  return -1;
}

int capy_plat_audio_write(struct capy_platform *plat, const int16_t *pcm_s16,
                          size_t frame_count) {
  if (!plat || !pcm_s16 || frame_count == 0u || !plat->audio_handle) return -1;
  if (plat->audio_kind == 1 && plat->pa_write) {
    int err = 0;
    size_t bytes = frame_count * (size_t)plat->audio_ch * sizeof(int16_t);
    return (plat->pa_write(plat->audio_handle, pcm_s16, bytes, &err) >= 0) ? 0 : -1;
  }
  if (plat->audio_kind == 2 && plat->alsa_writei) {
    long w = plat->alsa_writei(plat->audio_handle, pcm_s16, (unsigned long)frame_count);
    if (w < 0 && plat->alsa_recover) {
      if (plat->alsa_recover(plat->audio_handle, (int)w, 1) == 0)
        w = plat->alsa_writei(plat->audio_handle, pcm_s16, (unsigned long)frame_count);
    }
    return (w >= 0) ? 0 : -1;
  }
  return -1;
}

void capy_plat_audio_close(struct capy_platform *plat) {
  if (!plat) return;
  if (plat->audio_handle) {
    if (plat->audio_kind == 1 && plat->pa_free) plat->pa_free(plat->audio_handle);
    else if (plat->audio_kind == 2 && plat->alsa_close) plat->alsa_close(plat->audio_handle);
    plat->audio_handle = NULL;
  }
  plat->audio_kind = 0;
  plat->pa_write = NULL;
  plat->pa_free = NULL;
  plat->alsa_writei = NULL;
  plat->alsa_recover = NULL;
  plat->alsa_close = NULL;
  if (plat->audio_dl) {
    dlclose(plat->audio_dl);
    plat->audio_dl = NULL;
  }
  if (plat->audio_fd >= 0) {
    close(plat->audio_fd);
    plat->audio_fd = -1;
  }
}
