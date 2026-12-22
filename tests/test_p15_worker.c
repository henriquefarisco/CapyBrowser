/*
 * tests/test_p15_worker.c — P15b-2d host ASan/UBSan test for isolated
 * Web Worker VM (DOM isolation, copy-based message passing, infinite-loop
 * step guard, and immediate leak-free terminate()).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "capy_js2_worker.h"

static void *w_alloc(void *ctx, size_t sz) { (void)ctx; return calloc(1u, sz ? sz : 1u); }
static void w_free(void *ctx, void *p, size_t sz) { (void)ctx; (void)sz; free(p); }

int main(void) {
  static struct capy_worker wk;
  struct j2_hooks hk;
  const char *src =
      "var domType = typeof document;"
      "postMessage('boot:' + domType);"
      "self.onmessage = function(e) { postMessage('echo:' + e.data + ':' + (e.data.length)); };";
  const char *spin = "while (true) {}";
  char buf[128];
  size_t len = 0u;
  int f = 0;

  memset(&hk, 0, sizeof(hk));
  hk.alloc = w_alloc;
  hk.free = w_free;

  if (capy_worker_create(&wk, "worker://echo.js", src, strlen(src), &hk) != 0) f++;
  if (capy_worker_poll_message(&wk, buf, sizeof(buf), &len) != 1 ||
      strcmp(buf, "boot:undefined") != 0) {
    printf("[FAIL] boot msg='%s'\n", buf);
    f++;
  }
  if (capy_worker_post_message(&wk, "capy'os", 7u) != 0) f++;
  if (capy_worker_poll_message(&wk, buf, sizeof(buf), &len) != 1 ||
      strcmp(buf, "echo:capy'os:7") != 0) {
    printf("[FAIL] echo msg='%s'\n", buf);
    f++;
  }
  capy_worker_terminate(&wk);
  if (wk.vm.gc_head != NULL || wk.vm.gc_bytes != 0u) f++;
  if (capy_worker_post_message(&wk, "late", 4u) != -1) f++;

  /* Runaway worker loop stops safely via CAPY_WORKER_MAX_STEPS without crash/leak. */
  if (capy_worker_create(&wk, "worker://spin.js", spin, strlen(spin), &hk) != 0) f++;
  capy_worker_terminate(&wk);
  if (wk.vm.gc_head != NULL || wk.vm.gc_bytes != 0u) f++;

  printf("[test_p15_worker] failures=%d\n", f);
  return f ? 1 : 0;
}
