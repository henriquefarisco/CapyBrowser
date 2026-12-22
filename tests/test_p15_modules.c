/* T15 (P15, Etapa 16B) — ES module graph (single evaluation, circular deps,
 * relative resolution, link error) and Custom Elements registry tests. */
#include <stdio.h>
#include <string.h>

#include "capy_js2_modules.h"

struct eval_log {
  char order[8][64];
  int n;
  const char *fail_url;
};

static int on_eval(const char *url, void *ctx) {
  struct eval_log *log = (struct eval_log *)ctx;
  if (log->fail_url && strcmp(url, log->fail_url) == 0) return -1;
  if (log->n < 8) {
    strncpy(log->order[log->n], url, 63u);
    log->order[log->n][63] = '\0';
    log->n++;
  }
  return 0;
}

int main(void) {
  int f = 0;
  struct capy_mod_graph g;
  struct capy_ce_registry ce;
  struct eval_log log;
  char resolved[CAPY_MOD_URL_MAX];

  capy_mod_graph_init(&g);
  memset(&log, 0, sizeof(log));

  /* 1. Relative URL resolution. */
  if (capy_mod_resolve_url("https://ex.test/app/main.js", "./util.js",
                           resolved, sizeof(resolved)) != 0 ||
      strcmp(resolved, "https://ex.test/app/util.js") != 0) f++;
  if (capy_mod_resolve_url("https://ex.test/app/sub/x.js", "../shared.js",
                           resolved, sizeof(resolved)) != 0 ||
      strcmp(resolved, "https://ex.test/app/shared.js") != 0) f++;

  /* 2. Module imported twice evaluates exactly once + circular A <-> B terminates! */
  (void)capy_mod_register(&g, "https://ex.test/app/main.js");
  (void)capy_mod_register(&g, "https://ex.test/app/a.js");
  (void)capy_mod_register(&g, "https://ex.test/app/b.js");
  (void)capy_mod_add_import(&g, "https://ex.test/app/main.js", "./a.js");
  (void)capy_mod_add_import(&g, "https://ex.test/app/main.js", "./a.js");
  (void)capy_mod_add_import(&g, "https://ex.test/app/a.js", "./b.js");
  (void)capy_mod_add_import(&g, "https://ex.test/app/b.js", "./a.js");
  (void)capy_mod_set_export(&g, "https://ex.test/app/a.js", "ver", "1.0");
  if (capy_mod_evaluate(&g, "https://ex.test/app/main.js", on_eval, &log) != 0) f++;
  if (capy_mod_evaluate(&g, "https://ex.test/app/a.js", on_eval, &log) != 0) f++;
  if (capy_mod_eval_count(&g, "https://ex.test/app/a.js") != 1u) f++;
  if (capy_mod_eval_count(&g, "https://ex.test/app/b.js") != 1u) f++;
  if (capy_mod_eval_count(&g, "https://ex.test/app/main.js") != 1u) f++;
  if (!capy_mod_get_export(&g, "https://ex.test/app/a.js", "ver") ||
      strcmp(capy_mod_get_export(&g, "https://ex.test/app/a.js", "ver"), "1.0") != 0) f++;

  /* 3. Missing import fails cleanly (link error). */
  (void)capy_mod_register(&g, "https://ex.test/app/broken.js");
  (void)capy_mod_add_import(&g, "https://ex.test/app/broken.js", "./nope.js");
  if (capy_mod_evaluate(&g, "https://ex.test/app/broken.js", on_eval, &log) == 0) f++;

  /* 4. Custom Elements registry (hyphen required, no duplicates, lifecycle counts). */
  capy_ce_init(&ce);
  if (capy_ce_define(&ce, "div") == 0) f++;
  if (capy_ce_define(&ce, "capy-card") != 0) f++;
  if (capy_ce_define(&ce, "capy-card") == 0) f++;
  if (!capy_ce_is_defined(&ce, "capy-card")) f++;
  if (capy_ce_notify_connected(&ce, "capy-card") != 0) f++;
  if (capy_ce_notify_disconnected(&ce, "capy-card") != 0) f++;
  if (capy_ce_connected_count(&ce, "capy-card") != 1u) f++;

  printf("[test_p15_modules] failures=%d\n", f);
  return f ? 1 : 0;
}
