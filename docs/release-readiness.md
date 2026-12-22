# CapyBrowser release readiness

Snapshot: 2026-12-21. Current release: `0.8.1`, pinned to CapyOS
`0.16.1+20261221`.

## Completion

| Scope | Completion | Meaning |
|---|---:|---|
| `0.8.0` baseline (Etapas 6, 7, 12, 12B) | 100% | Source, unit/pipeline tests, HTTPS-linked host, deterministic packages, `CapyJS` v1 and `<video>`/`data:image/` pass. |
| Autonomous 1.0 architecture & contracts | 100% | Clean OS vs. generic web-standards separation, lifted 8 MiB package gate (`256 MiB`), disk-backed `CapyFS v3` ELF model, and Firefox reference boundary (`/home/henrique/src/firefox-ref`) documented. |
| Full HTML5 / CSS3 / `CapyJS 2.0` / Office editing (M4–M5) | Active (Etapa 16B) | HTML5 tree builder, CSS3 Flexbox/Grid/Vars/Fonts, ES6+/TS-compat JS, Observers, `fetch()`/CORS, `contentEditable`/Range/Selection, Canvas 2D, SVG. |
| Streaming A/V, Auth/Cookies & 1.0 VM Parity (M6–M7) | Active (Etapa 16B) | fMP4/WebM streaming (`CapyCodecs`), PCM ring-buffer audio, RFC 6265 cookies/OAuth2, per-origin `capy-container-v1` tabs, and `>= 2048 MiB` QEMU/VMware parity gates. |

## Implemented and gated (`0.8.0`)

- Production pipelines `capy_page_render()` and `capy_page_render_with_js()` compose HTML parse, CSS parse/cascade, layout, `CapyJS` execution, and display-list emission (`CAPY_DL_VIDEO` + `CAPY_DL_PX`).
- Pure URL, HTML-to-text fallback (`CapyBrowse Text`), image codec adapter (`capy-codec-image`), download decision/sanitization, session privacy, and form submission cores are host-testable and allocation-clean.
- `tools/release_gate.py` enforces `CapyOS/VERSION.yaml` active-channel pin alignment (`0.16.1+20261221`) and supports streaming-scale packages (`MAX_PACKAGE_BYTES = 256 MiB`, lifting the legacy 8 MiB monolithic cap).
- Zero site-specific files, UAs, or CAPTCHA bypasses; zero Linux/macOS/Windows runtime dependencies.

## Etapa 16B / 1.0 Readiness Checklist

1. **Code layout hygiene:** keep every `.c` file in `CapyBrowser/{src,include,tests}`, `CapyCodecs/{src,include,tests}`, and `CapyOS/{src,include,tests,tools,userland}` `<= 900` lines (`audit_source_layout.py --strict`).
2. **HTML5 & CSS3 parity (M4):** complete HTML5 tree builder, Flexbox, Grid, positioning, `@media`, `@font-face`, CSS variables, and `CAPY_DL_PX` clip/scroll/SVG/editing support against Firefox reference fixtures.
3. **`CapyJS 2.0` & Web APIs (M5):** full ES6+/TS-compat runtime, DOM `Event` capture/bubble, `MutationObserver`/`ResizeObserver`/`IntersectionObserver`, `fetch()`/CORS/XHR, `Range`/`Selection`/`contentEditable`, clipboard, and `CanvasRenderingContext2D`.
4. **Disk-backed runtime & streaming media/auth (M3/M6):** run `/system/bin/capybrowser.elf` + `/system/share/fonts/noto_sans.bin` from encrypted `CapyFS v3` using demand-paged `capy_mmap` arenas (no monolithic `.bss` or 8 MiB / `0x04000000` caps), progressive/fMP4/WebM streaming with continuous PCM audio, and persistent RFC 6265 cookies + BearSSL TLS.
5. **End-to-end parity & VM acceptance (M7):** pass `make -C CapyBrowser validate release-check`, `CapyCodecs`/`CapyUI`/`CapyOS` suites, `compare_firefox_capy.py` (`>= 2048 MiB` RAM), and VMware + UEFI + E1000 gates covering Acid Web Test, real search/image/streaming-video/SPA thermometer sites, controlled OAuth/cookie login, and Office-style rich editing.

## Release commands

```sh
make validate
make test-net
make release-check
make release-check-remote \
  MODULES_INDEX_URL=https://example.invalid/versioned/modules-index.txt
```
