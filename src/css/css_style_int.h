/* Internal helpers shared by css_style.c and css_style_apply.c. */
#ifndef CAPY_CSS_STYLE_INT_H
#define CAPY_CSS_STYLE_INT_H

#include "css_style.h"
#include "css_style_internal.h"

int capy_cs_parse_len(const char *s, size_t len, uint32_t base_fs,
                      uint32_t vp_w, uint32_t vp_h, struct capy_len *out);
int32_t capy_cs_len_to_px(struct capy_len l);
void capy_cs_set_scoped_var(struct capy_style_tree *tree, const char *name,
                            size_t nlen, const char *val, size_t vlen);
size_t capy_cs_split_tokens(const char *s, size_t len,
                            const char *tok_p[16], size_t tok_l[16]);
void capy_cs_resolve_vars_ex(const struct capy_style_sheet *sh,
                               const struct capy_style_tree *tree,
                               struct capy_style_computed *st,
                               const char *in, size_t ilen, char *out,
                               size_t ocap, size_t *olen_out,
                               const char *visited[12], size_t vdepth);
void capy_cs_parse_box4(const char *val, size_t vlen, uint32_t fs,
                        uint32_t vw, uint32_t vh, int32_t out[4],
                        int out_auto[4]);
void capy_cs_parse_gradient(const char *s, size_t len,
                            struct capy_style_computed *st);
uint16_t capy_cs_intern_bg_url(struct capy_style_tree *tree, const char *u,
                               size_t ulen);
int capy_cs_extract_url(const char *val, size_t vlen, const char **out_p,
                        size_t *out_len);

/* css_style_at.c: @import, @keyframes, transform, filter, animation, content. */
int capy_cs_eval_media(const struct capy_style_sheet *sh, const char *q,
                       size_t qlen);
void capy_cs_handle_import(struct capy_style_sheet *sh, const char *query,
                           size_t qlen, const char *base_url,
                           capy_style_import_fn import_fn, void *import_ctx);
void capy_cs_parse_keyframes(struct capy_style_sheet *sh, const char *name,
                             size_t nlen, const char *body, size_t blen);
void capy_cs_parse_transform(const char *val, size_t vlen,
                             struct capy_style_computed *st);
void capy_cs_parse_filter(const char *val, size_t vlen,
                          struct capy_style_computed *st);
void capy_cs_parse_animation(const char *prop, size_t plen, const char *val,
                             size_t vlen, struct capy_style_computed *st);
int capy_cs_eval_content(const struct capy_dom_doc *dom,
                         const struct capy_dom_node *nd,
                         const char *val, size_t vlen,
                         char *out, size_t cap, size_t *out_len);
void capy_cs_apply_decl_basic(const struct capy_style_sheet *sh,
                              struct capy_style_tree *tree,
                              struct capy_style_computed *st,
                              const char *prop, size_t plen,
                              const char *raw_val, size_t rlen,
                              uint32_t vp_w, uint32_t vp_h);
size_t capy_cs_parse_decls_pub(struct capy_style_sheet *sh, const char *s,
                               size_t len, size_t p, size_t *out_start,
                               size_t *out_count);

#endif /* CAPY_CSS_STYLE_INT_H */
