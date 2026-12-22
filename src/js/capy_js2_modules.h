/* P15 (Etapa 16B): Generic C11 freestanding ES module graph (URL resolution,
 * deduplicated single evaluation, circular dependency handling, link errors),
 * Custom Elements registry, and minimal Shadow DOM slot projection. */
#ifndef CAPY_JS2_MODULES_H
#define CAPY_JS2_MODULES_H

#include <stddef.h>
#include <stdint.h>

#define CAPY_MOD_MAX_MODULES  64u
#define CAPY_MOD_MAX_IMPORTS  16u
#define CAPY_MOD_MAX_EXPORTS  16u
#define CAPY_MOD_URL_MAX      256u
#define CAPY_MOD_NAME_MAX     64u
#define CAPY_MOD_VAL_MAX      128u

#define CAPY_CE_MAX_DEFS      32u
#define CAPY_SHADOW_MAX_SLOTS 16u

enum capy_mod_state {
  CAPY_MOD_NEW = 0,
  CAPY_MOD_LINKING = 1,
  CAPY_MOD_EVALUATING = 2,
  CAPY_MOD_EVALUATED = 3,
  CAPY_MOD_ERROR = 4
};

struct capy_mod_export {
  uint8_t used;
  char name[CAPY_MOD_NAME_MAX];
  char value[CAPY_MOD_VAL_MAX];
};

struct capy_mod_entry {
  uint8_t used;
  uint8_t state;
  uint16_t eval_count;
  char url[CAPY_MOD_URL_MAX];
  char imports[CAPY_MOD_MAX_IMPORTS][CAPY_MOD_URL_MAX];
  size_t import_count;
  struct capy_mod_export exports[CAPY_MOD_MAX_EXPORTS];
  size_t export_count;
  int error_code;
};

typedef int (*capy_mod_eval_fn)(const char *url, void *ctx);

struct capy_mod_graph {
  struct capy_mod_entry entries[CAPY_MOD_MAX_MODULES];
  size_t count;
};

struct capy_ce_entry {
  uint8_t used;
  char tag[CAPY_MOD_NAME_MAX];
  uint32_t connected_calls;
  uint32_t disconnected_calls;
};

struct capy_ce_registry {
  struct capy_ce_entry defs[CAPY_CE_MAX_DEFS];
  size_t count;
};

void capy_mod_graph_init(struct capy_mod_graph *g);
/* Resolve relative specifier ("./b.js", "../lib.js") against `base_url`. */
int capy_mod_resolve_url(const char *base_url, const char *spec,
                         char *out_url, size_t out_cap);
int capy_mod_register(struct capy_mod_graph *g, const char *url);
int capy_mod_add_import(struct capy_mod_graph *g, const char *url,
                        const char *dep_spec);
int capy_mod_set_export(struct capy_mod_graph *g, const char *url,
                        const char *name, const char *value);
const char *capy_mod_get_export(const struct capy_mod_graph *g,
                                const char *url, const char *name);
/* Link & evaluate `url` and transitive deps exactly once (cycle-safe).
 * Returns 0 on success, -1 on missing module / link error / eval failure. */
int capy_mod_evaluate(struct capy_mod_graph *g, const char *url,
                      capy_mod_eval_fn eval_cb, void *ctx);
uint16_t capy_mod_eval_count(const struct capy_mod_graph *g, const char *url);

/* Custom Elements registry (requires hyphen per HTML spec). */
void capy_ce_init(struct capy_ce_registry *r);
int capy_ce_define(struct capy_ce_registry *r, const char *tag);
int capy_ce_is_defined(const struct capy_ce_registry *r, const char *tag);
int capy_ce_notify_connected(struct capy_ce_registry *r, const char *tag);
int capy_ce_notify_disconnected(struct capy_ce_registry *r, const char *tag);
uint32_t capy_ce_connected_count(const struct capy_ce_registry *r, const char *tag);

#endif /* CAPY_JS2_MODULES_H */
