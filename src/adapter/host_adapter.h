#ifndef CAPY_HOST_ADAPTER_H
#define CAPY_HOST_ADAPTER_H

/*
 * Host adapter injection surface for capy-browser-core.
 *
 * CapyBrowser is decoupled from CapyOS: anything outside pure browser-core
 * logic (network, filesystem, codecs, cache, cookies) is supplied by the host
 * integration as injected callbacks. This header declares the callbacks the
 * core consumes; CapyOS implements them (e.g. routing image decode to the
 * capy-codec-image ABI owned by CapyCodecs).
 *
 * Fase C3 introduces the image-decode part of the adapter; Fase M4d adds the
 * download sink + privacy flags. Network/cache/cookie callbacks are added
 * additively in later phases; existing fields never change meaning.
 */

#include <stddef.h>
#include <stdint.h>

/*
 * A decoded image surface. Pixels are RGBA8888, row-major, length
 * width*height, and are OWNED BY THE HOST (allocated by the codec via the host
 * adapter). CapyBrowser never frees them directly; it calls release_image.
 */
struct capy_rgba_image {
  uint32_t width;
  uint32_t height;
  const uint32_t *pixels;
};

/*
 * Shaped glyph entry in 26.6 fixed-point pixel units (1/64 px).
 * Shared contract across layout, selection/caret, Canvas, and paint (P06).
 */
struct capy_shaped_glyph {
  uint32_t codepoint;
  uint32_t cluster_byte;
  uint32_t cluster_utf16;
  uint32_t cluster_len_bytes;
  int32_t advance_q6;
  int32_t offset_x_q6;
  int32_t offset_y_q6;
  uint8_t direction;   /* 0 = LTR, 1 = RTL */
  uint8_t is_fallback; /* 1 = substituted from fallback face */
  uint8_t is_missing;  /* 1 = .notdef replacement glyph */
  uint8_t reserved;
};

struct capy_font_style_desc {
  char family[64];
  uint32_t size_q6;    /* CSS px * 64 (supports fractional sizes and zoom) */
  uint16_t weight;     /* 100..900 (400 normal, 700 bold) */
  uint8_t italic;      /* 0 normal, 1 italic/oblique */
  uint8_t reserved;
};

struct capy_text_run_metrics {
  int32_t width_q6;
  int32_t ascent_q6;
  int32_t descent_q6;
  int32_t line_height_q6;
  uint32_t glyph_count;
  uint8_t base_direction; /* 0 = LTR, 1 = RTL */
  uint8_t has_rtl;
  uint8_t used_fallback;
  uint8_t missing_glyphs;
};

/*
 * Decode encoded image bytes (PNG/JPEG/BMP/WebP/...) into RGBA via the
 * capy-codec-image ABI. Returns 0 on success (fills *out), negative on failure.
 * Must be deterministic for a given host codec and must not block on network.
 */
typedef int (*capy_host_decode_image_fn)(const uint8_t *data, size_t len,
                                         struct capy_rgba_image *out,
                                         void *user_data);

/* Release pixels previously returned by a successful decode_image call. */
typedef void (*capy_host_release_image_fn)(struct capy_rgba_image *image,
                                           void *user_data);

/*
 * Streaming download sink (Fase M4d). The host owns the filesystem; the
 * browser-core download surface (Fase M4a) has already validated the URL
 * (HTTPS-first) and produced a sanitized, path-component-free filename. The
 * host opens a destination, receives the bytes in order, then finalizes.
 *
 * Protocol: download_open returns an opaque non-NULL handle on success, or NULL
 * on failure. download_append is then called zero or more times with
 * consecutive chunks; it returns 0 to continue or negative to abort the
 * transfer. download_close finalizes (ok != 0) or discards (ok == 0) the
 * destination and releases the handle. total_size_hint is the declared length,
 * or 0 if unknown. Implementations must not block on network and must be
 * deterministic with respect to the bytes delivered.
 */
typedef void *(*capy_host_download_open_fn)(const char *filename,
                                            uint64_t total_size_hint,
                                            void *user_data);
typedef int (*capy_host_download_append_fn)(void *handle, const uint8_t *data,
                                            size_t len, void *user_data);
typedef void (*capy_host_download_close_fn)(void *handle, int ok,
                                            void *user_data);

struct capy_host_adapter {
  /*
   * Image codec hooks (capy-codec-image), injected by the host. decode_image
   * may be NULL when image rendering is disabled; the core then renders
   * placeholders. release_image may be NULL only if decode_image is too.
   */
  capy_host_decode_image_fn decode_image;
  capy_host_release_image_fn release_image;
  void *codec_user_data;

  /*
   * Image decode budget. 0 selects the built-in default
   * (CAPY_IMAGE_DEFAULT_MAX_DIM). Images exceeding the budget are rejected
   * fail-closed and rendered as placeholders.
   */
  uint32_t max_image_width;
  uint32_t max_image_height;

  /*
   * Download sink (Fase M4d), injected by the host. All three are NULL when
   * downloads are unsupported; the core then refuses a download fail-closed.
   * download_open/append/close form one transfer (see the typedefs above).
   */
  capy_host_download_open_fn download_open;
  capy_host_download_append_fn download_append;
  capy_host_download_close_fn download_close;
  void *download_user_data;

  /*
   * Privacy flags (Fase M4b) the host must honour. Default 0 = a normal,
   * non-ephemeral session with third-party loads allowed, so a zero-initialized
   * adapter preserves the prior behavior. The application's session mode sets
   * these; the host's cache/cookie/network hooks (added additively later) must
   * respect them.
   */
  int ephemeral_session; /* 1 = do not persist cookies/cache */
  int block_third_party; /* 1 = no automatic third-party loads */

  /*
   * Typography / shaping / dynamic font loading hooks (Etapa 16B / P06).
   * Additive: zero-initialized adapters keep built-in deterministic metrics.
   */
  int (*shape_text)(const char *utf8, size_t utf8_len,
                    const struct capy_font_style_desc *style,
                    struct capy_shaped_glyph *out_glyphs, size_t out_cap,
                    struct capy_text_run_metrics *out_metrics, void *user_data);
  int (*font_metrics)(const struct capy_font_style_desc *style,
                      int32_t *ascent_q6, int32_t *descent_q6,
                      int32_t *line_height_q6, void *user_data);
  int (*load_font_face)(const char *family, uint16_t weight, uint8_t italic,
                        const uint8_t *bytes, size_t len, void *user_data);
  void *font_user_data;
};

#endif /* CAPY_HOST_ADAPTER_H */
