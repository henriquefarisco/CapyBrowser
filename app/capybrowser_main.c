/*
 * CapyBrowser desktop executable entry point.
 *
 * Usage:
 *   capybrowser-desktop [url] [--theme light|dark] [--width W] [--height H]
 *   capybrowser-desktop --headless-png <url> <out.png> [--width W] [--height H]
 *                       [--wait-ms MS] [--theme light|dark]
 */
#include "capybrowser_app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_usage(const char *prog) {
  fprintf(stderr,
          "Usage:\n"
          "  %s [url] [--theme light|dark] [--width W] [--height H]\n"
          "  %s --headless-png <url> <out.png> [--width W] [--height H] "
          "[--wait-ms MS] [--theme light|dark]\n"
          "  %s --headless-content-png <url> <out.png> [--width W] [--height H] "
          "[--wait-ms MS] [--theme light|dark]\n"
          "  %s --headless-devtools-png <url> <out.png> [--width W] [--height H] "
          "[--wait-ms MS] [--theme light|dark]\n",
          prog, prog, prog, prog);
}

int main(int argc, char **argv) {
  const char *url = NULL;
  const char *out_png = NULL;
  int headless = 0;
  int content_only = 0;
  int open_devtools = 0;
  int32_t width = 1280;
  int32_t height = 720;
  uint32_t wait_ms = 2500u;
  enum capy_theme_mode theme = CAPY_THEME_LIGHT;
  struct capy_platform *plat;
  struct capy_app *app;
  int i, rc;

  for (i = 1; i < argc; ++i) {
    if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
      print_usage(argv[0]);
      return 0;
    } else if (strcmp(argv[i], "--headless-png") == 0 && i + 2 < argc) {
      headless = 1;
      content_only = 0;
      url = argv[++i];
      out_png = argv[++i];
    } else if (strcmp(argv[i], "--headless-content-png") == 0 && i + 2 < argc) {
      headless = 1;
      content_only = 1;
      open_devtools = 0;
      url = argv[++i];
      out_png = argv[++i];
    } else if (strcmp(argv[i], "--headless-devtools-png") == 0 && i + 2 < argc) {
      headless = 1;
      content_only = 0;
      open_devtools = 1;
      url = argv[++i];
      out_png = argv[++i];
    } else if (strcmp(argv[i], "--width") == 0 && i + 1 < argc) {
      width = atoi(argv[++i]);
    } else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc) {
      height = atoi(argv[++i]);
    } else if (strcmp(argv[i], "--wait-ms") == 0 && i + 1 < argc) {
      long v = atol(argv[++i]);
      wait_ms = (v >= 0) ? (uint32_t)v : 0u;
    } else if (strcmp(argv[i], "--theme") == 0 && i + 1 < argc) {
      const char *tm = argv[++i];
      theme = (strcmp(tm, "dark") == 0) ? CAPY_THEME_DARK : CAPY_THEME_LIGHT;
    } else if (argv[i][0] != '-' && !url) {
      url = argv[i];
    } else {
      print_usage(argv[0]);
      return 2;
    }
  }

  if (width < 320) width = 320;
  if (height < 240) height = 240;

  plat = capy_plat_create();
  if (!plat) {
    fprintf(stderr, "capybrowser: failed to initialize platform backend\n");
    return 1;
  }
  app = capy_app_create(plat, width, height, theme);
  if (!app) {
    capy_plat_destroy(plat);
    fprintf(stderr, "capybrowser: failed to initialize browser app\n");
    return 1;
  }

  if (headless) {
    if (open_devtools)
      rc = capy_app_headless_devtools_png(app, url, out_png, wait_ms);
    else if (content_only)
      rc = capy_app_headless_content_png(app, url, out_png, wait_ms);
    else
      rc = capy_app_headless_png(app, url, out_png, wait_ms);
    if (rc != 0)
      fprintf(stderr, "capybrowser: headless capture failed (%s -> %s)\n",
              url, out_png);
  } else {
    rc = capy_app_run_interactive(app, url);
  }

  capy_app_destroy(app);
  capy_plat_destroy(plat);
  return (rc == 0) ? 0 : 1;
}
