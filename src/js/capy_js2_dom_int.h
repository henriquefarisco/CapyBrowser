/* Internal helpers shared by capy_js2_dom.c and capy_js2_dom_call.c. */
#ifndef CAPY_JS2_DOM_INT_H
#define CAPY_JS2_DOM_INT_H

#include "capy_js2.h"

void capy_j2d_copy(char *dst, size_t cap, const char *src, size_t len);
size_t capy_j2d_canvas_get(struct j2_vm *vm, size_t dom_node);
void capy_j2d_check_media_script(struct j2_vm *vm, size_t node);
void capy_j2d_set_inner_html(struct j2_vm *vm, size_t target_node,
                             const char *html, size_t len, int replace);
size_t capy_j2d_query_nodes(struct j2_vm *vm, size_t scope, const char *sel,
                            size_t slen, size_t *out, size_t max_out);
void capy_j2d_add_listener_ex(struct j2_vm *vm, const char *type, size_t tlen,
                              size_t node, struct j2_val fn, int capture);
void capy_j2d_add_listener(struct j2_vm *vm, const char *type, size_t tlen,
                           size_t node, struct j2_val fn);
size_t capy_j2d_origin(const char *url, char *out, size_t cap);
void capy_j2d_populate_location(struct j2_vm *vm);
struct j2_val capy_j2d_make_iframe_win(struct j2_vm *vm, size_t iframe_node);
void capy_j2d_post_message(struct j2_vm *vm, size_t target_iframe_node,
                           const struct j2_val *args, size_t argc);

#endif /* CAPY_JS2_DOM_INT_H */
