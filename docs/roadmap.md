# CapyBrowser — Roadmap (curto, médio e longo prazo rumo ao CapyOS 1.0)

**Status:** planejamento de produto/engenharia alinhado à Etapa 16B (Navegador Web Autônomo 1.0). Subordinado aos documentos de contrato (`compatibility.md` e matriz cross-repo do CapyOS).
**Versão atual:** `0.8.3` (core textual publicado desde `v0.6.0`; pipeline gráfico com `<video>`/`<source>`, `data:image/`, CSS `background` e `CapyJS` DOM/mídia sandboxed com `capy-js-dom-bridge v1`; trilha ativa `v2+` / `1.0` com HTML5, CSS3 Flexbox/Grid, `CapyJS 2.0` ES6+, protótipos built-in, DevTools e build desktop portátil).
**Pin CapyOS:** `0.16.2+20261228` (ver [`compatibility.md`](compatibility.md)).
**Política de gate:** `make validate` e `make release-check` são offline e
rodam localmente/na CI. A verificação de tag, GitHub Release, assets e índice é
separada e explícita via `make release-check-remote MODULES_INDEX_URL=...`.

## Ordem de autoridade deste documento

1. [`compatibility.md`](compatibility.md) — escopo, ABI, modelo de erro, limites.
2. [`capyos-migration.md`](capyos-migration.md) — histórico de extração e fronteira de propriedade.
3. [`README.md`](README.md) e [`../README.md`](../README.md) — visão geral.
4. **Este roadmap** — sequência de entrega; subordinado aos itens acima.
5. Docs autoritativos do CapyOS (leitura):
   - [`../../CapyOS/docs/reference/integration/compatibility-matrix.md`](../../CapyOS/docs/reference/integration/compatibility-matrix.md)
   - [`../../CapyOS/docs/reference/integration/browser-core-integration-contract.md`](../../CapyOS/docs/reference/integration/browser-core-integration-contract.md)
   - [`../../CapyOS/docs/reference/integration/media-codec-integration-contract.md`](../../CapyOS/docs/reference/integration/media-codec-integration-contract.md)

---

## 1. Princípios invariantes (restrições que moldam todo o roadmap)

Estes pontos não são negociáveis em nenhuma fase e limitam o que é possível:

1. **Desacoplamento total do CapyOS e zero dependência externa até 1.0.** Nada em `src/` inclui headers do
   kernel/runtime do CapyOS, nem chama DNS/TCP/HTTP/TLS, filesystem, cache,
   cookies, sandbox, compositor, input ou fontes diretamente. Tudo isso é
   consumido por **callbacks de host adapter injetados** (`host_adapter.h`). Zero acoplamento em runtime com Linux, macOS ou Windows (`CapyLX`/Wayland/Mesa/Win32); `/home/henrique/src/firefox-ref` serve apenas como referência técnica externa e oráculo de testes.
2. **Separação estrita OS vs. Padrões Web Genéricos:** `CapyBrowser` não possui rede/TLS, política de certificado, cache, cookies, sandbox de processo, janela/input/clipboard/IME/fontes, codecs de mídia (`CapyCodecs`), nem **qualquer lógica específica de site** (zero UAs móveis proprietários, zero unwrappers/sintetizadores por domínio, zero bypass de CAPTCHA).
3. **Sem tetos monolíticos de tamanho:** o runtime em produção roda a partir do `CapyFS v3` cifrado (`/system/bin/capybrowser.elf`, `/system/share/fonts/noto_sans.bin`) com arenas `capy_mmap` sob demanda e `release_gate.py` `MAX_PACKAGE_BYTES = 256 MiB`, mantendo arquivos `.c` individuais estritamente `<= 900` linhas.
4. **ABI `capy-browser-core` e `capy-js-dom-bridge` evoluem de forma aditiva** dentro de uma major:
   novos campos, callbacks, nós de display-list e APIs Web — preservando o modo texto (`CapyBrowse Text`) como fallback diagnóstico.
5. **Fail-closed + determinístico.** Mesmo `(bytes de entrada, base URL,
   limites declarados)` → mesma saída, mesma sequência de warnings, mesmo
   veredito aceitar/rejeitar. Entrada malformada gera erro/warning
   determinístico, nunca crash do host.
6. **HTTPS-first e segurança por origem:** sem auto-degradar para HTTP, sem auto-seguir redirect perigoso, com isolamento por origem em containers `capy-container-v1` (Etapa 14/16B).

---

## 2. Mapa dos objetivos do produto × realidade da arquitetura

Os objetivos pedidos (navegador para sites modernos, anônimo, seguro, com
texto e imagens, e — no curto prazo — entrar em sites, navegar e baixar
arquivos) são honestamente classificados assim:

| Objetivo | Onde mora | Horizonte realista | Observação |
|---|---|---|---|
| **Seguro** | CapyBrowser (parse/limites) + CapyOS (TLS/sandbox) | Curto em diante | É o pilar nativo do design (fail-closed, HTTPS-first, sem JS). |
| **Exibir texto** | CapyBrowser (HTML-to-text, text runs) | **Curto** (Etapa 6) | Primeiro entregável real e usável. |
| **Exibir imagens** | CapyCodecs (`capy-codec-image`) + display-list | **Ativo** (Etapa 7) | CapyBrowser emite URL/placeholder; decode permanece do CapyCodecs. |
| **Baixar arquivos** | CapyBrowser + adapter CapyOS (fs/rede) | **Parcial** | Decisão/nome seguro e host de referência existem; streaming no adapter segue pendente (ver §6.1). |
| **Anônimo** | CapyBrowser (estado efêmero/UA) + CapyOS (transporte/proxy) | **Parcial→Longo** | Identidade de request existe; transporte e isolamento persistente são do CapyOS (ver §6.2). |
| **Abrir sites modernos sem grandes problemas** | Exige engine **JS** + reflow dinâmico | **Longo** (Etapa 12+) | Em tensão direta com o design atual; parite total é aspiracional. |

**Conclusão honesta:** a linha 0.6.x entrega um navegador **estático e sem
script**, com texto, imagens estáticas e superfícies básicas de navegação.
"Sites modernos sem grandes problemas" segue como meta de **longo prazo** e
fica atrás da Etapa 12 (JS).

---

## 3. Visão geral das fases e marcos de versão

| Fase | Tema | Versão alvo | Etapa CapyOS | Resultado para o usuário |
|---|---|---|---|---|
| **C0** | Higiene + infra de testes | `0.0.6` | — | Base limpa, fixtures, sem drift de docs |
| **C1** | Core de URL | `0.1.0` | — | Parse/normalização determinística |
| **C2** | `CapyBrowse Text` (HTML→texto) | `0.2.0` | 6 (alvo) | Entrar em sites e ler conteúdo (texto + links) |
| **C3** | Adapter de codec de imagem | `0.2.x` | 6→7 | Pipeline de imagem real (PNG/JPEG/WebP via CapyCodecs) |
| **M1** | Parser HTML tolerante (DOM-like) | `0.3.0` | 7 (prep) | Estrutura para layout |
| **M2** | Subset de CSS + cascade | `0.3.x` | 7 (prep) | Estilo básico determinístico |
| **M3** | Layout estático + display-list | `0.5.0` | 7 (alvo) | Página gráfica estática com texto+imagem+links |
| **M4** | Forms + **download** + base de **modo anônimo** | `0.5.0` | 7 | Navegar, enviar forms simples, baixar arquivos |
| **—** | Estabilização da ABI v1 (`CapyBrowse Text` + estático) | `0.6.8` | 6–7 (entregue) | `capy-browser-core` v1 + gates externos |
| **L1** | CSS avançado, mídia `<video>` e `CapyJS` v1 | `0.8.0` | 12 / 12B (entregue) | `CAPY_DL_VIDEO`, `data:image/`, `CapyJS` sandboxed (`capy-js-dom-bridge v1`) |
| **L2** | HTML5 tree builder + CSS3 Flexbox/Grid/Vars/Fontes + `CAPY_DL_PX` | `0.9.x` | 16B (M4) | Fidelidade visual moderna comparável ao oráculo Firefox (`/home/henrique/src/firefox-ref`) |
| **L3** | `CapyJS 2.0` (ES6+/TS-compat), Observers, `fetch()`, `contentEditable`, Canvas 2D | `0.9.x–1.0.0` | 16B (M5) | SPAs dinâmicos, formulários modernos, OAuth/CORS e edição rica estilo Office online |
| **L4** | Integração `capybrowser.elf` em disco, streaming fMP4/WebM & paridade 1.0 | `1.0.0` | 16B–17 (M6–M7) | Navegador produtivo 100% autônomo em containers `capy-container-v1` (zero libs externas) |

> Regra de versão: ABI aditiva dentro da major. A introdução de JS (L2) é o
> candidato natural a **bump major** porque altera as garantias de
> determinismo; exige plano de migração Etapa-gated e atualização dos 5
> documentos de contrato (ver §9).

---

## 4. CURTO PRAZO — core estático host-testável e o navegador de texto

Objetivo do bloco: sair de "só um codec depreciado" para **um navegador de
texto real, seguro e determinístico**, sem depender de runtime CapyOS. Tudo
aqui é puro e testável no host.

### Fase C0 — Higiene e infraestrutura de testes (`0.0.6`)

**Objetivo:** base limpa antes de escrever o core.

**Entregáveis:**
- Corrigir drift de documentação **(já concluído — ver §11)**:
  - `SECURITY.md` ("CapyBrowser 0.0.3" → referência a `VERSION`).
  - Skill `capybrowser-project-map` (`0.0.4`/`alpha.244` → `0.0.6`/`alpha.261`).
  - Centralizar a versão no `Makefile` (`VERSION_STR`; `lint`/`version-check` derivam de `VERSION`).
- Estrutura de teste e harness determinístico **(já concluído — ver §11)**:
  - diretórios de fixtures `tests/fixtures/{url,html-to-text,display-list,malformed}/` + `README.md` de convenção golden;
  - harness header-only `tests/harness/capy_determinism.h` (PRNG semeada + relógio injetado) e `tests/harness/capy_test.h` (asserções + golden de bytes), com self-test em `make test-harness`/`make validate`.
- Stub de codec determinístico fica para a Fase C3 (depende da interface do adapter `capy-codec-image`).

**Contrato/ABI:** nenhuma mudança.
**Gates externos:** `make validate`.
**Critério de saída:** `make validate` verde; nenhuma referência de versão divergente; harness de golden test rodando ao menos um caso por superfície futura.

### Fase C1 — Core de URL (`0.1.0`)

**Status:** **código implementado e host-testável** (commit atual); pendente de
`make validate` externo, ratificação cross-repo (§9) e do corte de release
`0.1.0`. O contrato concreto está descrito em
[`compatibility.md`](compatibility.md) ("URL surface (Fase C1)").

**Objetivo:** parser e normalizador de URL determinísticos — base de toda
navegação e resolução de links.

**Entregáveis (implementados):**
- [feito] `src/url/url_parse.{c,h}` — parse de URL absoluta e relativa contra base (resolução RFC 3986 5.2).
- [feito] `src/url/url_normalize.c` — lowercase de scheme/host; path case preservado; não-ASCII via percent-encoding; decode de unreserved + hex maiúsculo; normalização canônica de `.`/`..`; serialização; default-port; warnings.
- [feito] `src/url/origin.c` — tupla de origem `(scheme, host, port efetiva)` + igualdade.
- [feito] `src/url/url_internal.h` — helpers ASCII determinísticos + decls internas (não faz parte da ABI pública).
- [feito] `tests/test_url.c` (runner orientado a fixtures + idempotência + origem) e 20 casos golden em `tests/fixtures/url/` (absolutas, relativas, percent-encoding, IDN/percent, dot-segments/clamp, default-port, e rejeição de controle/espaço/percent/host/port/base).
- [feito] `Makefile` — alvo `test-url` em `all`/`validate`; `lint`/`security` cobrem `src/url/`.

**Regras:**
- HTTPS-first: schemes não-HTTPS **parseiam**, mas o adapter de host rejeita o fetch.
- Rejeitar bytes de controle, espaço cru e `..` fora da normalização canônica.
- Limite de tamanho alinhado ao CapyOS `HTTP_MAX_URL = 2048`.
- Determinismo: mesma entrada + mesma base → mesma URL normalizada.

**Contrato/ABI:** primeira superfície real de `capy-browser-core` (parser de URL). Documentar em `compatibility.md` e na matriz CapyOS.
**Gates externos:** `make validate` + golden fixtures de URL.
**Critério de saída:** fixtures golden cobrindo absolutas, relativas, percent-encoding, IDN/percent, rejeição de controle/espaço/`..`, e idempotência de normalização.
**Mapeia para:** seguro, base para texto/imagens/download.

### Fase C2 — `CapyBrowse Text` (HTML→texto) (`0.2.0`) — alvo da Etapa 6

**Status:** **código implementado e host-testável** (commit atual); pendente de
`make validate` externo, ratificação cross-repo (§9) e do corte de release
`0.2.0`. Contrato concreto em [`compatibility.md`](compatibility.md)
("HTML-to-text surface").

**Objetivo:** primeiro navegador **utilizável**: entrar num site e ler
conteúdo em texto, com links numerados navegáveis. Sem JS, sem recurso externo.

**Entregáveis (implementados):**
- [feito] `src/text/html_entities.{c,h}` — decode de entidades nomeadas/decimais/hex + encode UTF-8.
- [feito] `src/text/html_tokenizer.{c,h}` — tokenizer tolerante (rawtext para script/style/title/textarea; captura de `href`); reutilizável pelo parser DOM (M1).
- [feito] `src/text/text_emit.c` + `src/text/html_text.h` — título, blocos normalizados, links numerados resolvidos via C1, warnings determinísticos e truncamento.
- [feito] `tests/test_text.c` (runner por fixtures: `.in/.base/.out/.title/.links/.warn`) e 19 casos golden em `tests/fixtures/html-to-text/` (título, blocos, entidades, refs numéricas C1/Windows-1252, refs NULL/surrogate/fora-de-faixa → U+FFFD, links resolvidos/relativos, script/style descartados, comentários, br/listas com marcadores (`-`/`N.`), whitespace, `<pre>` pre-formatado, e recuperação de malformado/unclosed).
- [feito] `Makefile` — alvo `test-text` em `all`/`validate`; `lint`/`security` cobrem `src/text/`.
- [feito] Refinamento aditivo de entidades: referências de caractere numéricas no intervalo C1 (`&#128;`–`&#159;` / `&#x80;`–`&#x9F;`) seguem o remapeamento WHATWG para a pontuação Windows-1252 pretendida (ex.: `&#151;` → em dash U+2014, `&#147;`/`&#148;` → aspas duplas curvas U+201C/U+201D, `&#128;` → sinal de euro U+20AC); os cinco valores sem atribuição Windows-1252 (`&#129;`, `&#141;`, `&#143;`, `&#144;`, `&#157;`) são descartados como controles C1 inválidos com `ENTITY_INVALID`, de modo que corpo/título nunca carreguem caracteres de controle C1. Antes, esses refs emitiam o byte de controle C1 cru (mojibake) sem warning.

**Saída (conforme contrato):** título; blocos de texto normalizados; links
numerados com URL resolvida; warnings de parse; status de truncamento.

**Regras:**
- Nunca executa JS; nunca auto-carrega recurso externo.
- Falha fechado em URL inválida, redirect perigoso ou conteúdo acima do limite.
- Decodifica UTF-8 e entidades comuns; saída é texto UTF-8 sem CRLF, sem ANSI, sem bytes de controle fora de whitespace.
- Recuperação tolerante mas determinística.

**Limites (alpha):** entrada HTML ≤ 256 KiB; tempo de parse ≤ 2 s (relógio injetado nos testes).
**Contrato/ABI:** superfície HTML-to-text v1 (adicionada à ABI).
**Gates externos:** golden fixtures de HTML-to-text; rejeição de malformado/truncado; futuramente `make smoke-x64-vmware-capybrowse-text` (quando a Etapa 6 abrir).
**Dependências:** C1 (resolução de URL dos links).
**Critério de saída:** golden fixtures de título/blocos/links/warnings/truncamento; casos malformados recuperam de forma determinística; nenhum byte de controle na saída.
**Mapeia para:** "entrar em sites e navegar" (texto), seguro, exibir texto.

### Fase C3 — Adapter de codec de imagem (`0.2.x`)

**Status:** **código implementado e host-testável** (commit atual); pendente de
`make validate` externo e de consumo pela display-list estática (M3/Etapa 7).
Contrato concreto em [`compatibility.md`](compatibility.md) ("Image adapter
surface").

**Objetivo:** pipeline de imagem **real** sem embutir codec — consumindo
`capy-codec-image` (CapyCodecs) — e aposentar o snapshot BMP.

**Entregáveis (implementados):**
- [feito] `src/adapter/host_adapter.h` — callbacks injetados `decode_image`/`release_image` (roteados para `capy-codec-image`) + budget de dimensões; só declara tipos de callback e a struct RGBA (sem headers do CapyOS/CapyCodecs).
- [feito] `src/codec/image_adapter.{c,h}` — orquestra o pedido de decode e, em qualquer falha (sem decoder, input vazio, erro de codec, dimensões inválidas, acima do budget), retorna placeholder determinístico (`enum capy_image_reason`); libera os pixels host-owned na rejeição e no release.
- [feito] `tests/test_image_adapter.c` — stub determinístico cobrindo sucesso/falha/no-decoder/input-vazio/too-large/bad-dims/budget-custom/null + release idempotente; ligado a `make test-image`.
- [feito] `Makefile` — alvo `test-image` em `all`/`validate`; `lint`/`security` cobrem `src/adapter` + `src/codec`.
- `src/codecs/` (BMP) permanece **snapshot depreciado e fora do caminho de decode**; remoção só quando o teste legado (`tests/test_browser_codecs.c`) for aposentado (operação destrutiva, deixada para um change dedicado).

**Regras:**
- CapyBrowser **não decodifica** imagem; só pede ao codec via callback.
- Falha de decode é não-fatal: placeholder + warning; a página ainda renderiza.
- Quando imagem é habilitada (`STAGE=core`, Etapa 7), o manifesto declara
  `depends=org.capyos.codecs.image-basic`. O pacote textual da Etapa 6
  (`STAGE=text`) emite `depends=` vazio para não bloquear o consumo do
  HTML-to-text em codecs de imagem.

**Contrato/ABI:** adiciona o callback de codec ao host adapter; sem novo decoder próprio.
**Gates externos:** `make validate`; checagem de declaração de dependência de codec; auditoria "sem includes diretos do CapyOS".
**Dependências:** CapyCodecs publicando `capy-codec-image` consumível (host-only hoje, `0.0.7` / ABI v2).
**Critério de saída:** snapshot BMP retirado do caminho de build; decode roteado 100% via adapter; teste de falha de decode → placeholder determinístico.
**Mapeia para:** exibir imagens (preparação; render só na Etapa 7).

**Resultado consolidado até 0.6.8:** navegador de texto, core URL, pipeline
gráfico estático, imagem via adapter e superfícies puras de download,
sessão/privacidade e forms. O wiring completo dessas últimas superfícies no
runtime continua no bloco M4/L1.

### Fase H1 — Front-end host de referência ("CapyBrowse Text" CLI) — implementado

**Status:** implementado e coberto por build offline mais `make test-net` para
o binário ligado à libcurl. Vive em `host/`, **fora de `src/`**, e é tooling de
referência — não faz parte da ABI `capy-browser-core`.

**Objetivo:** transformar o core puro (C1 URL + C2 HTML→texto) num navegador de
texto de linha de comando real e estável, num SO host normal (Linux/macOS).

**Entregáveis:**
- `host/capy_host.h` — superfície de fetch/leitura do host (fora da ABI).
- `host/fetch.c` — leitura de arquivo local/stdin (sempre disponível, zero deps)
  + backend HTTPS opt-in via libcurl (`-DCAPY_HOST_HAVE_CURL`), HTTPS-first e
  redirects restritos a https.
- `host/capybrowse.c` — CLI: valida/normaliza a URL via C1, faz fetch, renderiza
  via C2 (título, corpo, links numerados, warnings), navega por número de link,
  com histórico/voltar (`b`) e paginação opcional (`--page`).
- `Makefile` — alvos `make capybrowse` (offline) e `make capybrowse-net` (HTTPS);
  o build offline entra em `all` e `validate` (cobertura de compilação).
- `host/fetch.c` expõe `capy_host_prepare_url` (preparação pura de URL,
  HTTPS-first, fail-closed); o CLI ganha `--max-bytes` e `--page` (paginação).
- `tests/test_host.c` — teste host-side da preparação de URL (assume https;
  rejeita http/ftp/espaço/host vazio/cap pequeno); alvo `make test-host`
  ligado a `all`/`validate`.

**Regras:** todo efeito colateral mora no host (nunca em `src/`); HTTPS-first
aplicado no adapter (não-HTTPS recusado); nenhum JS; o modo texto é o produto.
**Contrato/ABI:** **sem mudança de ABI** — é consumidor de C1+C2. Logo, **não
exige ratificação cross-repo**. Quando a Etapa 6 do CapyOS abrir, o adapter do
CapyOS assume o desktop e este front-end vira ferramenta de referência/diagnóstico
(o modo texto permanece como fallback).
**Gates:** `make validate` inclui o build offline; `make test-net` compila e
executa o binário ligado à libcurl sem depender de rede; `make release-check`
agrega ambos. Fetch HTTPS real permanece smoke de integração do host/CapyOS.
**Mapeia para:** "disponibilizar já um app estável" (texto), seguro, sem JS.

---

## 5. MÉDIO PRAZO — navegador gráfico estático, download e base de anonimato

Objetivo do bloco: transformar o core de texto num **navegador gráfico
estático** (Etapa 7), adicionar **download de arquivos** e a **fundação do
modo anônimo**. Aqui entram as superfícies de contrato novas (§6).

### Fase M1 — Parser HTML tolerante → DOM-like (`0.3.0`)

**Status:** **código implementado e host-testável** (commit atual); pendente de
`make validate` externo e do corte de release `0.3.0`. Contrato concreto em
[`compatibility.md`](compatibility.md) ("DOM-like parse surface"). Não é o tree
builder HTML5 completo (sem inserção de tags implícitas nem adoption agency) —
é "DOM-like" tolerante, suficiente para layout estático.

**Objetivo:** representação DOM-like adequada a layout, a partir de HTML real.

**Entregáveis (implementados):**
- [feito] `src/html/dom.{c,h}` + `src/html/dom_internal.h` — árvore determinística em arena (node pool + attr pool + string arena), acessores e `warning_name`.
- [feito] `src/html/html_parse.c` — construtor tolerante (pilha de elementos abertos; elementos void; end-tag fecha o aberto correspondente; end órfã → warning; limite de profundidade; orçamentos de arena fail-closed) reaproveitando o tokenizer de C2.
- [feito] Extensão aditiva do tokenizer (`struct capy_html_attr` + `attrs[]`/`attr_count`) para o modelo geral de atributos; fast-path de `href` do C2 inalterado.
- [feito] `tests/test_html.c` (dump determinístico da árvore + asserções de acessores) e 7 casos golden em `tests/fixtures/dom/` (aninhamento, atributos, entidades em texto/atributo, elementos void, end órfã, misnesting, rawtext de script).
- [feito] `Makefile` — alvo `test-html` em `all`/`validate`; `lint`/`security` cobrem `src/html`.

**Regras:** nunca aborta em malformado; profundidade de layout limitada; mesma entrada → mesma árvore + mesmos warnings.
**Contrato/ABI:** superfície de parse estático (DOM-like) v1.
**Critério de saída:** golden de árvore + warnings; profundidade limitada testada; recuperação determinística.

### Fase M2 — Subset de CSS + cascade (`0.3.x`)

**Objetivo:** estilo estático suficiente para texto e blocos, com subset
**documentado** (sem JS, sem CSS dinâmico).

**Entregáveis:**
- [feito] `src/css/css_parse.{c,h}` — lexer+parser tolerante (subset de seletores simples + declarações `name:value` em arena, fail-closed, determinístico); tokenizer e parser num só arquivo.
- [feito] `src/css/cascade.{c,h}` — casa regras na DOM (M1) por especificidade + ordem de fonte, com herança; `tests/test_cascade.c` + golden em `tests/fixtures/cascade/` (`make test-cascade`, ligado a `all`/`validate`).
- [feito] subset de CSS documentado em `compatibility.md` ("CSS parse surface").
- [feito] `tests/test_css.c` + golden em `tests/fixtures/css/` (`make test-css`, ligado a `all`/`validate`).

**Subset inicial sugerido:** box model básico, tipografia, cor, display
block/inline, margens/padding/border simples, largura/altura. (Flexbox/grid
ficam para o longo prazo.)
**Critério de saída:** cascade determinístico; subset documentado; golden de specificity/herança.

### Fase M3 — Layout estático + display-list (`0.5.0`) — alvo da Etapa 7

**Objetivo:** emitir a **display-list independente de compositor** que o
CapyOS desenha — primeira página **gráfica**.

**Entregáveis:**
- [feito] (parte a) `src/layout/layout.{c,h}` — block flow vertical determinístico (consome M1 DOM + M2 `display:none`), wrap de texto em células, fail-closed (box/depth budgets).
- [feito] (parte b) `src/displaylist/display_list.{c,h}` — **schema versionado** (`CAPY_DL_VERSION`) + emissor; consome a árvore de caixas da parte a + estilo (M2) + DOM, resolve href via C1; nós text/rect/image/link + scroll extent.
- [feito] (parte b) `tests/test_displaylist.c` + golden em `tests/fixtures/display-list/` (`make test-displaylist`, ligado a `all`/`validate`).
- [feito] `tests/test_layout.c` + golden em `tests/fixtures/layout/` (`make test-layout`, ligado a `all`/`validate`).

**Tipos de nó iniciais (aditivos):** text runs; rectangles; image
placeholders (bytes via `capy-codec-image`); link bounds (com URL resolvida);
form controls básicos; scroll extent; accessibility labels quando disponível.

**Regras:** versionado, aditivo, determinístico (mesmo parse → mesma sequência de nós, mesmas coordenadas no layout declarado, mesmos a11y labels). Sem suposições específicas de compositor.
**Gates externos:** golden de display-list; futuramente `make smoke-x64-vmware-browser-https-static` e `make smoke-x64-vmware-browser-text-fallback` (preservar o modo texto como fallback).
**Dependências:** M1, M2, C3.
**Critério de saída:** golden estável de display-list para páginas com texto + imagem + links; ordenação determinística; modo texto preservado como fallback.
**Mapeia para:** exibir texto **e** imagens numa página gráfica.

### Fase M4 — Forms básicos + download + base do modo anônimo (`0.5.0`)

**Objetivo:** completar o "navegar e baixar arquivos" do curto prazo do
usuário (que na prática cai aqui, por depender de adapters) e plantar a base
de privacidade.

**Entregáveis:**
- **Submit de form** (sem JS): [feito] (parte c) `src/forms/forms.{c,h}` — `capy_form_submit` codifica `application/x-www-form-urlencoded` e monta o request (GET = query na action via C1; POST = body + content-type), HTTPS-first, fail-closed em overflow; `tests/test_forms.c` (`make test-forms`). [pendente] controles de form na DOM/layout/display-list e o disparo via callback de fetch do host.
- **Superfície de download** (ver §6.1): [feito] (parte a) `src/download/download.{c,h}` — `capy_download_prepare` valida URL (HTTPS-first via C1), parseia `Content-Disposition` (`filename`/`filename*`), deriva+sanitiza o nome (basename, sem traversal/controle, ≤255), checa tamanho declarado; verdict determinístico fail-closed; `tests/test_download.c` (`make test-download`). [feito] (parte d) interface do *download sink* (`download_open`/`append`/`close` + `download_user_data`) declarada (aditiva) em `src/adapter/host_adapter.h`; [pendente] implementação host + wiring de streaming no core (Etapa 7), quando o CapyOS grava o arquivo.
- **Base de modo anônimo** (ver §6.2): [feito] `src/session/session.{c,h}` — `capy_request_identity` computa a identidade de request (flag efêmera, sem terceiros automáticos, User-Agent mínimo/estático sem version leak, Referer strict-origin-when-cross-origin / zerado em modo privado / sem downgrade HTTPS→HTTP); `tests/test_session.c` (`make test-session`). [feito] (parte d) flags `ephemeral_session`/`block_third_party` declaradas (aditivas) em `src/adapter/host_adapter.h`; [pendente] o host honrar as flags + transporte anônimo (proxy/onion/DNS) do CapyOS.
**Contrato/ABI:** adiciona superfícies de **download** e **flags de privacidade** ao host adapter (aditivo). Requer atualização cross-repo (§9).
**Gates externos:** golden de sanitização de nome/Content-Disposition; fail-closed em non-HTTPS e path traversal; coordenação com adapter CapyOS de fs/rede.
**Dependências:** adapters de rede + filesystem do CapyOS (Etapa 7), cookie/cache hooks do CapyOS.
**Critério de saída:** download determinístico e fail-closed (HTTPS-only, nome sanitizado, limite aplicado); modo efêmero sem persistência; submit de form simples coberto por fixture.
**Mapeia para:** "baixar arquivos", "navegar", base de "anônimo".

### Marco — Estabilização da ABI `capy-browser-core` v1 (`1.0.0`)

**Objetivo:** declarar a ABI v1 **estável** quando a integração da Etapa 7
estiver validada externamente.
**Critério de saída:** todas as superfícies (URL, HTML-to-text, parse
estático, display-list, modelo de erro, limites, download, flags de
privacidade) documentadas e cobertas por golden; gates externos do CapyOS
(smokes da Etapa 7) aprovados; matriz e auditoria cross-repo atualizadas.

---

## 6. Superfícies de contrato NOVAS (especificadas como planejadas)

As superfícies de **download** e **modo anônimo** já estão **especificadas
como planejadas e aditivas** em [`compatibility.md`](compatibility.md)
("Download surface" e "Private session surface"), com limites e códigos de
erro próprios. Elas permanecem **pendentes de ratificação cross-repo** (§9) —
matriz + contrato CapyOS + auditoria — antes de virarem autoritativas, e só
ficam ativas com a Etapa 7. JavaScript (§6.3) segue proibido até a Etapa 12.

### 6.1 Download de arquivos

- **Divisão de responsabilidade:** CapyBrowser resolve/valida a URL, lê
  metadados (MIME, `Content-Disposition`), deriva e **sanitiza** o nome de
  arquivo de forma determinística, aplica limite de tamanho e **faz streaming
  dos bytes para um *download sink* injetado**. O **CapyOS** grava em disco,
  faz o prompt de "salvar como" (com CapyUI) e aplica sandbox/quota.
- **Fail-closed:** rejeitar non-HTTPS, redirect perigoso, path traversal no
  nome, nomes vazios/controle, tamanho acima do limite.
- **Determinismo:** mesmo `(URL, headers, limites)` → mesmo nome derivado,
  mesmo veredito.
- **ABI:** novo callback `download_open/append/close` + novos códigos de erro
  (aditivos). Nunca abre socket nem escreve arquivo diretamente.

### 6.2 Modo anônimo

CapyBrowser cobre **só a camada de aplicação**; anonimato de **transporte**
(proxy/onion/DNS privado) é do CapyOS.

- **Parte CapyBrowser:** sessão efêmera (sem cookie/cache persistente — via
  flags no adapter); User-Agent mínimo, estático e sem leak de versão;
  Referer minimizado/zerado; sem auto-carregar terceiros; sem JS (já garante
  forte resistência a fingerprint); cabeçalhos de request mínimos e
  determinísticos; sem telemetria.
- **Parte CapyOS:** transporte (proxy/Tor-like se desejado), política de DNS,
  isolamento de armazenamento, certificado.
- **ABI:** flag de "ephemeral/private session" + contrato de User-Agent
  controlado pelo adapter (aditivo).

### 6.3 JavaScript (longo prazo, Etapa 12)

- Hoje **proibido** por contrato. Quando a Etapa 12 abrir, exige engine
  sandboxed, modelo de DOM mutável, reflow dinâmico e, provavelmente, **bump
  major** (altera garantias de determinismo). Plano de migração Etapa-gated
  obrigatório nos 5 docs (§9).

---

## 7. RUMO AO NAVEGADOR AUTÔNOMO 1.0 (`Etapa 16B–17`)

As fases **L2–L4** fecham o navegador web produtivo para uso diário até o **CapyOS 1.0**, mantendo `src/` 100% portátil e `<= 900` LOC por arquivo `.c`:

### Fase L2 — Padrões Web HTML5, CSS3 & `CAPY_DL_PX` (M4)

- **HTML5 Tree Builder (`src/html/`):** inserção implícita (`html`/`head`/`body`/`tbody`), recuperação de formatação, suporte a `<svg>`, `<canvas>`, `<video>`, `<audio>`, `<iframe>`, `<textarea>`, `<select>` e `[contenteditable]`, decodificação UTF-8 e alocação via arena do host.
- **CSS3 Cascade & Layout (`src/css/`, `src/layout/`):** split modular (`css_selectors.c`, `css_values.c`, `layout_flex.c`, `layout_grid.c`, `layout_inline.c`), combinadores (` `, `>`, `+`, `~`), pseudo-classes, `@media`, `@font-face`, `var(--x, fallback)`, `calc()`/`min()`/`max()`/`clamp()`, unidades `rem`/`em`/`%`/`vw`/`vh`/`px`, inline formatting context, Flexbox, Grid, `table`, `position: relative/absolute/fixed/sticky`, `z-index`, `overflow`, `transform`, `box-shadow`, gradientes, `opacity` e `border-radius`.
- **Display List (`src/displaylist/`):** suporte aditivo em `CAPY_DL_PX` para clip/scroll containers, ordenação `z-index`, SVG, estilos de texto/peso/itálico/monospace, dicas de cursor e destaques de seleção/edição.

### Fase L3 — `CapyJS 2.0` (ES6+/TS-compat), Web APIs & Edição Produtiva (M5)

- **ES6+/TS-compat Core (`src/js/`):** split modular (`<= 900` LOC por `.c`), closures, `class`/`extends`/`super`, `Symbol`/iteradores/`for..of`, geradores, `Proxy`/`Reflect`, `WeakMap`/`WeakSet`, `ArrayBuffer`/`TypedArray`/`DataView`, `TextEncoder`/`TextDecoder`, `URL`/`URLSearchParams`, `Promise`/`async`/`await` e módulos UMD/CommonJS.
- **DOM, Observers & Edição Rica:** propagação `Event` capture/target/bubble, `MutationObserver`/`ResizeObserver`/`IntersectionObserver`, `getBoundingClientRect()`, `getComputedStyle()`, `innerHTML`/`outerHTML`/`insertAdjacentHTML`, `Range`/`Selection` + `contentEditable`, `navigator.clipboard`, `fetch()`/`AbortController`/CORS, `FormData`, `XMLHttpRequest`, `WebSocket` hook, `requestAnimationFrame` e `CanvasRenderingContext2D` completo.
- **Segurança:** isolamento por origem, guardas anti-prototype-pollution e budgets cooperativos compatíveis com `Tier 1` anti-freeze.

### Fase L4 — Streaming de Mídia, Auth/Cookies/CORS & Entrega em Disco `1.0` (M6–M7)

- Integração completa com `CapyCodecs` (`fMP4`/`WebM`, `H.264/VP8/VP9/AAC/Opus/Vorbis` em streaming por `Range`) e ring-buffer PCM contínuo do `CapyOS` (sem limite de `2 MiB` / `11 s`).
- Sessões persistentes RFC 6265 cifradas no `CapyFS v3`, CORS, BearSSL TLS e fluxos OAuth2/login sem bypass de CAPTCHA.
- Execução como `/system/bin/capybrowser.elf` em disco com `/system/share/fonts/noto_sans.bin`, `capy_mmap` sob demanda e containers `capy-container-v1` por aba/origem, validado em VM (`>= 2048 MiB` RAM) e VMware contra o oráculo Firefox (`/home/henrique/src/firefox-ref`).

---

## 8. Estratégia de testes e validação (todas as fases)

- **Golden fixtures por superfície:** URL, HTML-to-text, DOM, CSS, layout,
  display-list, download (nome/Content-Disposition), malformado/truncado.
- **Determinismo nos testes:** relógio injetado, seed de RNG fixa, stub de
  codec; nenhum teste depende de rede/clock/PRNG reais.
- **Fail-closed coverage:** cada caminho de rejeição tem fixture (URL inválida,
  redirect perigoso, acima do limite, decode falho, JS presente, path traversal).
- **Gates externos por área tocada** (recomendados, executados fora daqui):

| Área tocada | Gate externo |
|---|---|
| Qualquer mudança | `make validate` |
| Produzir artefatos de pacote | `make package` |
| URL parser/normalização/origem | golden de URL |
| HTML-to-text | golden de HTML-to-text |
| Parser estático/display-list | golden de display-list |
| Tolerância/recuperação | fixtures malformado/truncado |
| Render de imagem | checagem de `depends=` de codec |
| Mudança de layout de fonte | auditoria "sem includes do CapyOS" |
| Etapa 6 aberta | `make smoke-x64-vmware-capybrowse-text` (CapyOS) |
| Etapa 7 aberta | `make smoke-x64-vmware-browser-https-static` + `...-browser-text-fallback` (CapyOS) |

---

## 9. Coordenação cross-repo

- **CapyOS** — dono de rede/TLS, cache/cookies, sandbox, render/janela/input,
  ciclo de vida do app e dos gates de smoke. Consome o core via adapter
  (Etapas 6-7). Toda mudança de contrato exige atualizar a matriz e abrir
  auditoria nova.
- **CapyCodecs** — dono de `capy-codec-image`. CapyBrowser declara
  `depends=org.capyos.codecs.image-basic` quando imagem está habilitada.
- **CapyUI** — dona da desktop session, janela e launcher que expõem o
  navegador como app. CapyBrowser não depende de internals da CapyUI.
- **CapyAgent** — dono do formato de pacote e do **signer Ed25519 ainda
  pendente**. Enquanto não publicado, publicação assinada do CapyBrowser é
  **fail-closed** (só `--unsigned` em laboratório, nunca promovido).

**Mudança de contrato/ABI exige atualizar, no mesmo conjunto de mudanças:**
1. `compatibility.md` (este repo);
2. `../../CapyOS/docs/reference/integration/compatibility-matrix.md`;
3. `../../CapyOS/docs/reference/integration/browser-core-integration-contract.md`;
4. `../../CapyOS/docs/reference/integration/media-codec-integration-contract.md` (só se o acoplamento de codec mudar);
5. um novo `compatibility-audit-<data>.md` no lado do CapyOS.

Nunca empurrar bump breaking sem a auditoria e a linha de matriz no mesmo change.

---

## 10. Versionamento e disciplina de ABI

- **Semver `MAJOR.MINOR.PATCH`.** ABI aditiva dentro da major.
- **MINOR** para nova superfície aditiva (ex.: download, flags de privacidade).
- **MAJOR** reservado para mudança que quebra determinismo/semântica — o
  candidato concreto é **JS (L2 → `2.0.0`)**, com plano de migração Etapa-gated.
- **Proibido em qualquer momento (até a Etapa permitir):** executar JS antes
  da Etapa 12; auto-seguir redirect non-HTTPS; embutir codec local; remover
  erro/warning/nó de display-list já emitido; mudar normalização canônica de
  URL já validada; produzir saída não-determinística; crashar em malformado.

---

## 11. Itens de higiene imediatos (pré-requisito do C0)

Concluídos neste change:

- [feito] `SECURITY.md` — removida a referência fixa de versão ("0.0.3") para evitar drift futuro (agora aponta para `VERSION`).
- [feito] Skill `capybrowser-project-map` — alinhado a `0.6.0` / pin `0.8.0-alpha.265+20260611`.
- [feito] Versão centralizada no `Makefile` — `VERSION_STR := $(shell cat VERSION)`; `version-check` confere `README.md` contra `VERSION`; literal `0.0.5` removido de `lint`/`version-check`.
- [feito] `docs/README.md` referencia este roadmap.
- [feito] `Makefile` alinhado a `compatibility.md`: `make package STAGE=text|core` emite o nome canônico por etapa (`org.capyos.browser.text` na Etapa 6, `org.capyos.browser.core` na Etapa 7; default `core`), com guard fail-closed para `STAGE` inválido; `STAGE=text` não declara dependência de codec, `STAGE=core` declara `org.capyos.codecs.image-basic`.
- [feito] Diretórios de fixtures por superfície (`tests/fixtures/{url,html-to-text,display-list,malformed}/`) com `tests/fixtures/README.md` definindo a convenção golden (`*.in`/`*.base`/`*.out`/`*.warn`, determinística e fail-closed).
- [feito] Harness determinístico header-only: `tests/harness/capy_determinism.h` (PRNG splitmix64 semeada + relógio monotônico injetado) e `tests/harness/capy_test.h` (asserções + comparação golden de bytes), com self-test `tests/test_harness.c` ligado a `make test-harness` / `make validate`.

Pendente (resto do C0 e adiante):

- Fixtures golden reais e testes por superfície: chegam junto com a superfície que os consome (URL em C1, HTML-to-text em C2, display-list em M3).
- Stub de codec determinístico: chega na Fase C3, quando a interface do adapter `capy-codec-image` existir (não inventar antes).

---

## 12. Definição de pronto (DoD) por fase

Uma fase só está "pronta" quando, **cumulativamente**:

1. Código host-testável, sem include/call do CapyOS.
2. Golden fixtures cobrindo caminhos felizes **e** de rejeição (fail-closed).
3. Determinismo verificado (mesma entrada → mesma saída/warnings/veredito).
4. Limites declarados em `compatibility.md` e re-checados contra o pin do CapyOS.
5. Mudança de contrato refletida na matriz/auditoria cross-repo (quando aplicável).
6. `make validate` (e `make package`, quando gera artefato) aprovado externamente.
7. Modo texto preservado como fallback (a partir da fase gráfica).
8. Roadmap e docs atualizados no mesmo change.
