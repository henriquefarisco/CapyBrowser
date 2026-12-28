/*
 * macOS PAL internal shared state (Cocoa + AudioQueue + storage).
 * Guarded by __APPLE__; compile-untested on Linux host.
 */
#ifndef CAPY_PLAT_MACOS_INTERNAL_H
#define CAPY_PLAT_MACOS_INTERNAL_H

#ifdef __APPLE__
#import <Cocoa/Cocoa.h>
#import <AudioToolbox/AudioToolbox.h>

#include "capy_platform.h"

#define MAC_AUDIO_BUFS 3u

@interface CapyView : NSView
@property (nonatomic, assign) struct capy_platform *plat;
@end

struct capy_mac_kv {
  char *origin;
  char *key;
  char *val;
  int is_session;
  struct capy_mac_kv *next;
};

struct capy_platform {
  NSWindow *window;
  CapyView *view;
  uint32_t *backbuf;
  size_t bb_cap;
  int32_t bb_w;
  int32_t bb_h;
  struct capy_plat_event q[256];
  size_t q_head;
  size_t q_tail;
  char data_dir[512];
  struct capy_mac_kv *mem_store;
  AudioQueueRef audio_q;
  AudioQueueBufferRef audio_bufs[MAC_AUDIO_BUFS];
  size_t audio_idx;
  uint32_t audio_sr;
  uint16_t audio_ch;
};

void plat_macos_sys_destroy(struct capy_platform *p);
#endif /* __APPLE__ */
#endif /* CAPY_PLAT_MACOS_INTERNAL_H */
