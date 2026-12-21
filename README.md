# CapyBrowser

Version: 0.8.0

CapyBrowser owns generic, portable web-standards browser components that are validated independently of the CapyOS kernel tree and run natively on CapyOS without any Linux, macOS, or Windows runtime dependency.

## Architectural Boundary (Generic Web Standards Only)

- **Strict separation:** `CapyBrowser` implements generic web standards (URLs, HTML5 parsing, CSS3 cascade/layout, Display List, `CapyJS` ES6+/TS-compat runtime & Web APIs, forms, downloads, session/privacy policy). `CapyOS` owns generic OS primitives (`capy-container-v1` per-origin isolation, `capy_mmap`, encrypted `CapyFS v3` disk-backed ELF delivery, TCP/TLS/HTTP/cookies/CORS, compositor/clipboard/UTF-8 IME, and streaming audio PCM ring-buffers). `CapyCodecs` owns image/audio/video decoding.
- **Zero site-specific logic:** No site-specific scripts, URL unwrappers, HTML synthesizers, proprietary mobile-app User-Agents, or CAPTCHA/anti-bot bypasses belong in `CapyBrowser`.
- **External reference oracle:** Mozilla Firefox (`/home/henrique/src/firefox-ref`) is used strictly as an external read-only architectural reference and test/fixture baseline.

## Reference host app (CapyBrowse Text)

`host/` holds a decoupled reference CLI front-end that consumes the pure text/URL core (`capy_html_to_text`, `capy_url_parse`) and supplies host side effects (HTTPS fetch, file read) while preserving the non-JS text fallback mode.

Offline build (render a local file or stdin; no external dependencies):

```sh
make capybrowse
build/capybrowse --file page.html
cat page.html | build/capybrowse -
```

HTTPS build (opt-in; requires libcurl; HTTPS-first, non-HTTPS refused):

```sh
make capybrowse-net
build/capybrowse https://example.com
build/capybrowse https://example.com -i        # links + 'b' back, 'q' quit
build/capybrowse https://example.com --page 20 # paginate long pages
build/capybrowse https://example.com --private # ephemeral: minimal UA, no Referer
build/capybrowse https://example.com/file.pdf  # non-HTML is saved as a download
```

## Validation

```sh
make validate       # offline core/unit/metadata gate
make test-net       # libcurl-linked binary, deterministic local smoke
make release-check  # full offline release gate + reproducible packages
```

`make release-check` compiles with strict C warnings, runs the complete core suite, checks hardened flags and version metadata, builds the libcurl-enabled host, and verifies package identities twice byte-for-byte. Package verification supports streaming-scale artifacts (the legacy 8 MiB monolithic cap in `tools/release_gate.py` is lifted to `256 MiB` and large runtime assets are delivered on encrypted `CapyFS v3`).

After publishing a tag, GitHub Release and modules index, run the explicit remote gate with the exact index being promoted:

```sh
make release-check-remote \
  MODULES_INDEX_URL=https://example.invalid/modules-index.txt
```

The remote gate fails if the tag, release, any of the four expected assets, the published bytes, or either package entry in the index does not match the local canonical artifacts.

## CapyOS handoff & Packaging

`make package` builds the dry-run `.bin` + `.manifest` consumed by the CapyOS adapter (`STAGE=text` for `org.capyos.browser.text` fallback mode; `STAGE=core` for `org.capyos.browser.core` graphical + `CapyJS` engine with `org.capyos.codecs.image-basic`). See `docs/compatibility.md` and `docs/roadmap.md` for the complete CapyOS 1.0 autonomous browser roadmap.
