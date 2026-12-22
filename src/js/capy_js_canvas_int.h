/* Internal drawing helpers shared by capy_js_canvas.c and capy_js_canvas2d.c. */
#ifndef CAPY_JS_CANVAS_INT_H
#define CAPY_JS_CANVAS_INT_H

#include "capy_js_internal.h"

int capy_cv_eq_ci(const char *s, size_t len, const char *lit);
uint32_t capy_cv_parse_color(const char *s, size_t len, uint32_t fallback);
void capy_cv_blend_px(struct capy_js_canvas *cv, int32_t x, int32_t y, uint32_t src);
void capy_cv_fill_rect_raw(struct capy_js_canvas *cv, int32_t x, int32_t y,
                           int32_t w, int32_t h, uint32_t color, int clear);
void capy_cv_path_add(struct capy_js_canvas *cv, double x, double y, int is_move);
void capy_cv_stroke_path(struct capy_js_canvas *cv);
void capy_cv_fill_path(struct capy_js_canvas *cv);
void capy_cv_fill_text(struct capy_js_canvas *cv, const char *s, size_t len,
                       double x, double y);

#endif /* CAPY_JS_CANVAS_INT_H */
