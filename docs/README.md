# CapyBrowser documentation

CapyBrowser is the external, generic web-standards browser-core repository for CapyOS.

## CapyOS reference version

Pinned for this release: `0.16.1+20261221`. `make version-check`
enforces this value against `docs/compatibility.md`, `docs/roadmap.md` and the
sibling `CapyOS/VERSION.yaml` active channel (`channels.stable.extended`) when
that repository is available.

## Migrated content

- `docs/capyos-migration.md`
- `docs/compatibility.md`

## Planning

- `docs/roadmap.md` — short/medium/long-term autonomous 1.0 roadmap (subordinate to the contract docs above; non-authoritative for ABI/limits until reflected in `docs/compatibility.md` and the CapyOS matrix).

## Source ownership

CapyBrowser owns generic portable web-standards browser logic (URL, HTML5, CSS3, Layout, Display List, `CapyJS`, forms, downloads, session/privacy policy). CapyCodecs owns portable image/audio/video codec logic. CapyOS owns generic OS primitives: `capy-container-v1` per-origin isolation, VMM/PMM/`capy_mmap`, encrypted `CapyFS v3` disk-backed ELF delivery (`/system/bin/capybrowser.elf`, `/system/share/fonts/noto_sans.bin`), TCP/TLS/HTTP/cookies/CORS, compositor, clipboard/UTF-8 IME, and streaming audio PCM ring-buffers. Zero site-specific logic and zero Linux/macOS/Windows runtime dependencies are permitted through `CapyOS 1.0`.

## Current status

CapyBrowser `0.8.0` provides URL and HTML-to-text cores, the HTML/CSS page pipeline (CSS3 Flexbox/Grid/variables/`@media`/`@font-face`/`background`, `<video>`/`<source>`, `data:image/`), `CAPY_DL_PX` / `CAPY_DL_VIDEO` display-list output, the sandboxed `CapyJS` runtime with `capy-js-dom-bridge` ABI v1 (`capy_page_render_with_js` + ES6+ `CapyJS 2.0` substrate), and host-testable download/session/forms decision surfaces. Active Etapa 16B work expands `capy-browser-core` v2+ toward full autonomous 1.0 productivity (HTML5 tree builder, full CSS3, ES6+/TS-compat JS + Observers/Web APIs, `contentEditable`/Range/Selection/Canvas 2D/SVG, Origin/CORS/Cookie/Storage/MediaSource host hooks, and disk-backed `capy_mmap` arenas without monolithic 8 MiB caps).

## Remaining integration work toward CapyOS 1.0

- Complete HTML5 tree builder, CSS3 layout parity, and `CapyJS 2.0` ES6+/TS-compat + Web APIs (`fetch()`, Observers, `contentEditable`, `Range`/`Selection`, `CanvasRenderingContext2D`, SVG).
- Wire host-injected Origin/CORS/Cookie/Storage, Clipboard/UTF-8 IME, and `MediaSource`/Range streaming callbacks through `host_adapter.h` into the disk-backed `/system/bin/capybrowser.elf` runtime inside per-origin `capy-container-v1` containers.
- Lift monolithic 8 MiB package/arena caps across `release_gate.py`, `capypkg`, and `CapyFS v3` streaming delivery.
- Validate parity against Firefox (`/home/henrique/src/firefox-ref` reference oracle) on modern web standards, streaming media, OAuth/cookie login flows, and Office-style rich editing in QEMU/OVMF (`>= 2048 MiB` RAM) and VMware Workstation.

## Integration contracts

- [`release-readiness.md`](release-readiness.md) — current completion,
  publication posture and ordered roadmap toward autonomous CapyOS 1.0.

- `CapyOS/docs/reference/integration/browser-core-integration-contract.md`
- `CapyOS/docs/reference/integration/media-codec-integration-contract.md`
- `CapyOS/docs/reference/integration/modular-installation-architecture.md`
- `CapyOS/docs/reference/integration/compatibility-matrix.md`
- `CapyOS/docs/reference/integration/capypkg-publisher-manifest-format.md`
- `CapyOS/docs/operations/manual-module-deploy-runbook.md`
