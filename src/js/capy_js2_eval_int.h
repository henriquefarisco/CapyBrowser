/* Internal helper shared by capy_js2_eval.c and capy_js2_eval_fn.c. */
#ifndef CAPY_JS2_EVAL_INT_H
#define CAPY_JS2_EVAL_INT_H

#include "capy_js2_eval_internal.h"

struct j2_fn *capy_j2_parse_fn_def(struct j2_vm *vm, struct j2_lx *lx,
                                   int is_async, int is_method,
                                   struct j2_obj *super_proto);
struct j2_fn *j2_parse_class_pub(struct j2_vm *vm, struct j2_lx *lx,
                                 int bind_env);

#endif /* CAPY_JS2_EVAL_INT_H */
