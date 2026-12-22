# CapyBrowser

Version: 0.8.2

> **Status:** `0.8.2-alpha` (abaixo da `1.0` — em desenvolvimento ativo na Etapa 16B).

---

## 🇧🇷 Português

**CapyBrowser** concentra os componentes portáteis e genéricos de padrões web (URL, HTML5, CSS3, layout em pixels, DOM, `CapyJS 2.0` ES6+, Web APIs, formulários, downloads e privacidade), executados nativamente no CapyOS sem dependências de runtime de Linux, macOS ou Windows e **sem lógica específica por site ou domínio**.

## 🇺🇸 English

**CapyBrowser** owns generic, portable web-standards browser components (URL parsing, HTML5 parsing, CSS3 cascade/layout, Display List, `CapyJS 2.0` ES6+ runtime, Web APIs, forms, downloads, and privacy policy). It runs natively on CapyOS with zero Linux, macOS, or Windows runtime dependency and **zero site-specific logic**.

## 🇪🇸 Español

**CapyBrowser** contiene los componentes portátiles basados en estándares web genéricos (URL, HTML5, CSS3, diseño en píxeles, DOM, `CapyJS 2.0`, Web APIs, formularios, descargas y privacidad), ejecutados de forma nativa en CapyOS sin dependencias de Linux, macOS ni Windows y **sin código específico por sitio**.

---

## Fronteira Arquitetural / Architectural Boundary

```mermaid
flowchart LR
  OS["CapyOS (sockets/TLS/CORS/cookies, compositor, ELF em disco)"] --> BRW["CapyBrowser (HTML5/CSS3/DOM/CapyJS 2.0)"]
  COD["CapyCodecs (PNG/JPEG/WebP/H.264/AAC/VP8)"] --> BRW
```

- **Zero site-specific code:** sem scripts, UAs ou desvios por domínio.
- **Referência externa apenas de leitura:** benchmarks comparativos usam Firefox apenas como oráculo de teste e conformidade de padrões.

## Build de Referência & Validação

```sh
make capybrowse          # offline (CapyBrowse Text)
make capybrowse-net      # HTTPS (libcurl no host)
make validate            # testes de núcleo, CSS, HTML5, DOM e CapyJS
make release-check       # gate completo e pacotes determinísticos
```

## Capturas & Documentação

- [`docs/compatibility.md`](docs/compatibility.md) · [`docs/roadmap.md`](docs/roadmap.md) · [`docs/release-readiness.md`](docs/release-readiness.md)
- Capturas reais: [`../CapyOS/docs/screenshots/CapyUI/aguas-2.0/browser-resize-loading.png`](../CapyOS/docs/screenshots/CapyUI/aguas-2.0/browser-resize-loading.png) · [`browser-acid-parity.png`](../CapyOS/docs/screenshots/CapyUI/aguas-2.0/browser-acid-parity.png)
