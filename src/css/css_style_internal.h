/* Internal shared helpers between css_style.c and css_style_match.c. */
#ifndef CAPY_CSS_STYLE_INTERNAL_H
#define CAPY_CSS_STYLE_INTERNAL_H

#include "css_style.h"

char cs_lower(char c);
int cs_is_space(char c);
int cs_is_ident(char c);
int cs_eq_ci(const char *a, size_t alen, const char *lit);
int cs_eq_exact(const char *a, size_t alen, const char *b, size_t blen);
const char *cs_find_substr(const char *hay, size_t hlen, const char *needle);
void cs_trim(const char **p, size_t *n);
int cs_parse_int(const char *s, size_t len, size_t *pos, int32_t *out);
int cs_parse_fp100(const char *s, size_t len, size_t *pos, int32_t *out);

int cs_match_selector_state(const struct capy_dom_doc *dom, size_t node_idx,
                            const char *sel, size_t sel_len,
                            size_t hover_node, size_t focus_node);
/* Extract trailing ::before / ::after (returns 0=none, 1=before, 2=after). */
int cs_extract_pseudo_elem(const char *sel, size_t len, size_t *base_len);
uint32_t cs_calc_specificity(const char *sel, size_t len);

#endif /* CAPY_CSS_STYLE_INTERNAL_H */
