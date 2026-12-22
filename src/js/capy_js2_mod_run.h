/* P15b-2b (Etapa 16B): Generic C11 freestanding ES <script type="module">
 * discovery, static import graph resolution, cycle-safe single evaluation,
 * and module-scoped execution over CapyJS 2.0 + capy_mod_graph. */
#ifndef CAPY_JS2_MOD_RUN_H
#define CAPY_JS2_MOD_RUN_H

#include <stddef.h>

#include "capy_js2.h"
#include "capy_js2_modules.h"

/* Fetch an external ES module (host adapter must enforce CSP script-src,
 * mixed content, SSRF, and CORS for module scripts).
 * Returns 0 on success with `*out_src`/`*out_len` valid until the next fetch
 * or end of `j2_run_page_modules`; returns non-zero on error/blocked. */
typedef int (*j2_mod_fetch_fn)(void *ctx, const char *url,
                               const char **out_src, size_t *out_len);

/* Optional inline-script CSP check callback. NULL permits inline modules. */
typedef int (*j2_mod_allow_inline_fn)(void *ctx);

/* Discover and run all <script type="module"> blocks in `vm->doc` (skipping
 * <template>/<noscript>), resolving static `import` dependencies recursively
 * via `graph` (caller-owned .bss/heap arena, NEVER on a 64 KiB stack).
 * Returns count of evaluated entry modules (>= 0), or -1 on fatal error. */
int j2_run_page_modules(struct j2_vm *vm, const char *base_url,
                        j2_mod_fetch_fn fetch_fn,
                        j2_mod_allow_inline_fn allow_inline_fn,
                        void *cb_ctx, struct capy_mod_graph *graph);

#endif /* CAPY_JS2_MOD_RUN_H */
