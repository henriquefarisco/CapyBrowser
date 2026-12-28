/*
 * Windows PAL internal shared state (Win32 GDI + WinMM + storage).
 * Guarded by _WIN32; compile-untested on Linux host.
 */
#ifndef CAPY_PLAT_WIN32_INTERNAL_H
#define CAPY_PLAT_WIN32_INTERNAL_H

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

#include "capy_platform.h"

#define WIN_Q_CAP 256u
#define WIN_AUDIO_BUFS 4u

struct capy_win_kv {
  char *origin;
  char *key;
  char *val;
  int is_session;
  struct capy_win_kv *next;
};

struct capy_platform {
  HWND hwnd;
  HDC hdc;
  int32_t width;
  int32_t height;
  uint32_t *backbuf;
  size_t bb_cap;
  int32_t bb_w;
  int32_t bb_h;
  HFONT font_reg;
  HFONT font_bold;
  HFONT font_italic;
  HFONT font_mono;
  struct capy_plat_event q[WIN_Q_CAP];
  size_t q_head;
  size_t q_tail;
  char data_dir[512];
  struct capy_win_kv *mem_store;
  HWAVEOUT wave_out;
  WAVEHDR audio_hdr[WIN_AUDIO_BUFS];
  uint8_t *audio_buf[WIN_AUDIO_BUFS];
  size_t audio_cap[WIN_AUDIO_BUFS];
  size_t audio_idx;
  uint32_t audio_sr;
  uint16_t audio_ch;
};

void plat_win32_sys_destroy(struct capy_platform *p);
#endif /* _WIN32 */
#endif /* CAPY_PLAT_WIN32_INTERNAL_H */
