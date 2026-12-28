/*
 * Portable C11 anti-aliased inline <svg> rasterizer for CapyBrowser desktop.
 * Walks CapyBrowser's DOM subtree directly (rect, circle, ellipse, line,
 * polyline, polygon, path M/L/H/V/C/Q/Z, text, g/svg transforms, viewBox).
 */
#ifndef CAPYBROWSER_SVG_H
#define CAPYBROWSER_SVG_H

#include <stddef.h>
#include <stdint.h>

#include "capy_platform.h"
#include "dom.h"

int capy_svg_draw_node(struct capy_platform *plat,
                       const struct capy_dom_doc *dom, size_t svg_node,
                       uint32_t *out, uint32_t ow, uint32_t oh,
                       int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                       int32_t cx0, int32_t cy0, int32_t cx1, int32_t cy1);

#endif /* CAPYBROWSER_SVG_H */
