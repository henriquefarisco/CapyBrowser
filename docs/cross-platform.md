# CapyBrowser Cross-Platform Desktop Architecture

CapyBrowser is structured so the pure C11 browser core (`src/`) and standalone
media decoders (`../CapyCodecs/src/`) compile unchanged across CapyOS, Linux,
Windows, and macOS behind a single Platform Abstraction Layer (`platform/capy_platform.h`).

## Architecture

```mermaid
flowchart TB
  Shell["app/ (capybrowser_app, runtime, chrome, render, svg)"] --> Core["src/ (HTML5, CSS3, layout_px, CapyJS 2.0, forms, session, url)"]
  Shell --> Codecs["../CapyCodecs/src/image/ (BMP/PNG/JPEG/QOI/ICO/GIF/WebP)"]
  Shell --> PAL["platform/capy_platform.h (PAL ABI v1)"]
  PAL --> Linux["platform/linux/ (GTK3/Cairo, FreeType2, OpenSSL TLS 1.3, nghttp2, Brotli, zlib)"]
  PAL --> Win["platform/windows/ (Win32 GDI, WinHTTP/Schannel, BCrypt)"]
  PAL --> Mac["platform/macos/ (Cocoa/CoreGraphics, NSURLSession, CommonCrypto)"]
  PAL --> CapyOS["CapyOS/userland/bin/capygfx/ (freestanding ring-3 host)"]
```

## Platform Abstraction Layer (`platform/capy_platform.h`)

- **Framebuffer format:** 32-bit packed `ARGB32` (`0xAARRGGBB`, host-endian, top-left origin, row-major). Matches `CapyCodecs` and Cairo `CAIRO_FORMAT_ARGB32` on little-endian CPUs.
- **Window & Events:** open/close/resize/title/cursor/present, queued events (`QUIT`, `RESIZE`, `MOUSE_MOVE`, `MOUSE_DOWN`, `MOUSE_UP`, `WHEEL`, `KEY_DOWN`, `KEY_UP`, `TEXT`), clipboard get/set, monotonic millisecond clock.
- **Fonts & Shaping:** UTF-8 measurement, line height, ascent, glyph rasterization with clipping/bold/italic/mono/password masking, and `capy_text_shape_run` bidi/NFC/grapheme integration.
- **Transport:** `capy_plat_http_fetch` with fail-closed TLS verification, HTTP/1.1 + HTTP/2 (ALPN `h2`/`http/1.1`), gzip/deflate/Brotli decoding, redirects, custom headers (`Range`, `If-Range`), and cooperative mid-stream abort callbacks (`is_aborted`, `on_wait_tick`).
- **Crypto & Compression:** `capy_plat_sha256` (wired to Web Crypto `crypto.subtle.digest("SHA-256", ...)`), `capy_plat_inflate` (wired to `CapyCodecs` PNG decoding), `capy_plat_decompress_gzip`, `capy_plat_decompress_brotli`.
- **Storage & Downloads:** origin-scoped persistent KV storage (`XDG_DATA_HOME/capybrowser/storage` on Linux) with hash-collision guards, hex-encoded keys/values, and ephemeral mode that never writes to disk. `capy_plat_save_file` strips directory separators and rejects traversal.
- **Audio Sink:** `capy_plat_audio_open/write/close` (honestly returns `-1` when compiled without optional PulseAudio/ALSA headers).
- **Headless PNG Export:** `capy_plat_write_png` enables automated visual comparison without an X11/Wayland display server.

## Desktop Shell (`app/`)

- **`capybrowser_chrome.{h,c}`:** light/dark themes, rounded tab strip (up to 8 tabs with `+`, `x`, truncated title, favicon color dot), hairline pill URL bar with clickable HTTPS lock/TLS popover, circular SDF vector icon buttons (zero tofu), privacy shield popover (ephemeral mode, block third-party), downloads popover, overflow menu popover, smart collapsible status banner, find-in-page bar, and thin rounded scrollbar.
- **`capybrowser_render.{h,c}` + `capybrowser_svg.{h,c}`:** CSS3 `capy_dl_px` rasterizer (rounded rects, shadows, linear gradients, CSS filters, `background-image` cover/contain/stretch, transforms, z-index stacking, clip rects, inline `<svg>`, `<img>` via `CapyCodecs`, `<video>` poster/controls, `<canvas>`, `<input>`/`<button>` controls, find-in-page highlights).
- **`capybrowser_runtime.c`:** HTML5 parsing, inline & external CSS, classic `<script>` + ES `<script type="module">` graph (`j2_run_page_modules`), Web Workers, `fetch_ex` with `AbortController` mid-stream timer pumping, session cookie jar honoring `HttpOnly`/`Secure`, image/`data:` URI prefetch cache, and zoom-aware relayout.
- **`capybrowser_app.c`:** tab lifecycle, history/bookmarks/downloads, `capy://newtab` / `capy://bookmarks` / `capy://history`, keyboard shortcuts (`Ctrl+T`, `Ctrl+W`, `Ctrl+Tab`, `Ctrl+Shift+Tab`, `Ctrl+L`, `Ctrl+F`, `Ctrl+R`/`F5`, `Ctrl+D`, `Ctrl+=`/`-`/`0`, `Esc`, `PageUp`/`PageDown`/`Home`/`End`), interactive loop, and `--headless-png`.

## Building on Linux

### Prerequisites

```sh
sudo apt install build-essential cmake ninja-build pkg-config \
  libgtk-3-dev libcairo2-dev libfreetype6-dev libssl-dev \
  libbrotli-dev zlib1g-dev libnghttp2-dev fonts-noto-core fonts-noto-cjk
```

### GNU Make (`platform.mk`)

```sh
make -C CapyBrowser -f platform.mk desktop       # release-like build (-Wall -Wextra -Werror)
make -C CapyBrowser -f platform.mk test-desktop  # ASan + UBSan desktop test suite
make -C CapyBrowser -f platform.mk dist-linux    # tarball + .desktop + SVG icon
```

### CMake + Ninja

```sh
cmake -B CapyBrowser/build-cmake -S CapyBrowser -G Ninja -DCAPY_ENABLE_ASAN=ON
cmake --build CapyBrowser/build-cmake
ctest --test-dir CapyBrowser/build-cmake --output-on-failure
```

### Running & Headless Capture

```sh
./CapyBrowser/build/capybrowser-desktop https://example.com/
./CapyBrowser/build/capybrowser-desktop --headless-png https://example.com/ out.png \
  --width 1280 --height 720 --wait-ms 2500 --theme light
```

## Building on Windows (MSVC / MinGW-w64)

```powershell
cmake -B build-win -S CapyBrowser -G Ninja -DCAPY_CODECS_ROOT=../CapyCodecs
cmake --build build-win
```

Uses Win32 GDI (`StretchDIBits`, `Segoe UI`/`Consolas`), WinHTTP (Schannel TLS 1.3, HTTP/2 opt-in, OS decompression), and BCrypt SHA-256.

> **Status:** `platform/windows/` is implemented and CMake-wired, **compile-untested on Linux host**. PNG export (`capy_plat_write_png`), `capy_plat_inflate`, and persistent disk storage on Windows still need completion/testing on a Windows host.

## Building on macOS (Xcode / Clang)

```sh
cmake -B build-mac -S CapyBrowser -G Ninja -DCAPY_CODECS_ROOT=../CapyCodecs
cmake --build build-mac
```

Uses Cocoa + CoreGraphics (`NSWindow`, `NSView`, `CGImage`), `NSURLSession` (ATS/TLS 1.3, HTTP/2, Brotli/gzip), CommonCrypto `CC_SHA256`, and `NSBitmapImageRep` PNG export.

> **Status:** `platform/macos/` is implemented and CMake-wired, **compile-untested on Linux host**. CoreText glyph rasterization, `capy_plat_inflate`, and persistent disk storage on macOS still need completion/testing on a macOS host.

## Security & Privacy Invariants

- **Fail-closed TLS:** OpenSSL uses `SSL_VERIFY_PEER`, system CA roots, SNI, and hostname verification (`SSL_set1_host`).
- **Ephemeral mode:** private tabs suppress outgoing `Cookie` headers, ignore `Set-Cookie`, and keep storage strictly in memory.
- **Third-party blocking:** Privacy Shield toggle blocks cross-origin subresources (`link`, `img`, `script`, `fetch`).
- **Path-traversal safety:** downloads strip separators/control bytes and reject `.`/`..`; storage keys and values are hex-encoded with origin hash collision verification.
- **Zero site-specific logic:** all networking, parsing, styling, scripting, and rendering follow generic web standards.
