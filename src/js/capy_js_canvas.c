#include "capy_js_internal.h"

/* Compact 5x7 ASCII bitmap font (0x20..0x7E): 7 rows, bits 4..0 (MSB left). */
static const uint8_t g_font5x7[95][7] = {
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* ' ' */
    {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04}, /* '!' */
    {0x0A, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00}, /* '"' */
    {0x0A, 0x1F, 0x0A, 0x0A, 0x1F, 0x0A, 0x00}, /* '#' */
    {0x04, 0x0F, 0x14, 0x0E, 0x05, 0x1E, 0x04}, /* '$' */
    {0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03}, /* '%' */
    {0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D}, /* '&' */
    {0x04, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00}, /* ''' */
    {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02}, /* '(' */
    {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08}, /* ')' */
    {0x00, 0x0A, 0x04, 0x1F, 0x04, 0x0A, 0x00}, /* '*' */
    {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00}, /* '+' */
    {0x00, 0x00, 0x00, 0x00, 0x04, 0x04, 0x08}, /* ',' */
    {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}, /* '-' */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}, /* '.' */
    {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10}, /* '/' */
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, /* '0' */
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, /* '1' */
    {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F}, /* '2' */
    {0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E}, /* '3' */
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, /* '4' */
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}, /* '5' */
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, /* '6' */
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, /* '7' */
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, /* '8' */
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}, /* '9' */
    {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00}, /* ':' */
    {0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x08}, /* ';' */
    {0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02}, /* '<' */
    {0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00}, /* '=' */
    {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08}, /* '>' */
    {0x0E, 0x11, 0x01, 0x06, 0x04, 0x00, 0x04}, /* '?' */
    {0x0E, 0x11, 0x17, 0x15, 0x17, 0x10, 0x0E}, /* '@' */
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, /* 'A' */
    {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, /* 'B' */
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, /* 'C' */
    {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C}, /* 'D' */
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, /* 'E' */
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}, /* 'F' */
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, /* 'G' */
    {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, /* 'H' */
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, /* 'I' */
    {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}, /* 'J' */
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, /* 'K' */
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}, /* 'L' */
    {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, /* 'M' */
    {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}, /* 'N' */
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, /* 'O' */
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, /* 'P' */
    {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, /* 'Q' */
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}, /* 'R' */
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, /* 'S' */
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, /* 'T' */
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, /* 'U' */
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, /* 'V' */
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11}, /* 'W' */
    {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}, /* 'X' */
    {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}, /* 'Y' */
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}, /* 'Z' */
    {0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E}, /* '[' */
    {0x10, 0x08, 0x08, 0x04, 0x02, 0x02, 0x01}, /* '\' */
    {0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E}, /* ']' */
    {0x04, 0x0A, 0x11, 0x00, 0x00, 0x00, 0x00}, /* '^' */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F}, /* '_' */
    {0x08, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00}, /* '`' */
    {0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F}, /* 'a' */
    {0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x1E}, /* 'b' */
    {0x00, 0x00, 0x0E, 0x10, 0x10, 0x11, 0x0E}, /* 'c' */
    {0x01, 0x01, 0x0F, 0x11, 0x11, 0x11, 0x0F}, /* 'd' */
    {0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E}, /* 'e' */
    {0x06, 0x08, 0x1E, 0x08, 0x08, 0x08, 0x08}, /* 'f' */
    {0x00, 0x00, 0x0F, 0x11, 0x0F, 0x01, 0x0E}, /* 'g' */
    {0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x11}, /* 'h' */
    {0x04, 0x00, 0x0C, 0x04, 0x04, 0x04, 0x0E}, /* 'i' */
    {0x02, 0x00, 0x06, 0x02, 0x02, 0x12, 0x0C}, /* 'j' */
    {0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12}, /* 'k' */
    {0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, /* 'l' */
    {0x00, 0x00, 0x1A, 0x15, 0x15, 0x15, 0x11}, /* 'm' */
    {0x00, 0x00, 0x1E, 0x11, 0x11, 0x11, 0x11}, /* 'n' */
    {0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E}, /* 'o' */
    {0x00, 0x00, 0x1E, 0x11, 0x1E, 0x10, 0x10}, /* 'p' */
    {0x00, 0x00, 0x0F, 0x11, 0x0F, 0x01, 0x01}, /* 'q' */
    {0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10}, /* 'r' */
    {0x00, 0x00, 0x0F, 0x10, 0x0E, 0x01, 0x1E}, /* 's' */
    {0x08, 0x08, 0x1E, 0x08, 0x08, 0x09, 0x06}, /* 't' */
    {0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x0D}, /* 'u' */
    {0x00, 0x00, 0x11, 0x11, 0x11, 0x0A, 0x04}, /* 'v' */
    {0x00, 0x00, 0x11, 0x11, 0x15, 0x15, 0x0A}, /* 'w' */
    {0x00, 0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11}, /* 'x' */
    {0x00, 0x00, 0x11, 0x11, 0x0F, 0x01, 0x0E}, /* 'y' */
    {0x00, 0x00, 0x1F, 0x02, 0x04, 0x08, 0x1F}, /* 'z' */
    {0x02, 0x04, 0x04, 0x08, 0x04, 0x04, 0x02}, /* '{' */
    {0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, /* '|' */
    {0x08, 0x04, 0x04, 0x02, 0x04, 0x04, 0x08}, /* '}' */
    {0x00, 0x00, 0x08, 0x15, 0x02, 0x00, 0x00}  /* '~' */
};

static int cv_hex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static int cv_eq_ci(const char *s, size_t len, const char *lit) {
  size_t i, n = capy_js_cstr_len(lit);
  if (len != n) return 0;
  for (i = 0; i < n; i++) {
    if (capy_js_ascii_lower(s[i]) != capy_js_ascii_lower(lit[i])) return 0;
  }
  return 1;
}

static uint32_t cv_parse_color(const char *s, size_t len, uint32_t fallback) {
  struct nc {
    const char *name;
    uint32_t argb;
  };
  static const struct nc named[] = {
      {"black", 0xFF000000u},     {"white", 0xFFFFFFFFu},
      {"red", 0xFFFF0000u},       {"green", 0xFF008000u},
      {"lime", 0xFF00FF00u},      {"blue", 0xFF0000FFu},
      {"navy", 0xFF000080u},      {"yellow", 0xFFFFFF00u},
      {"cyan", 0xFF00FFFFu},      {"aqua", 0xFF00FFFFu},
      {"magenta", 0xFFFF00FFu},   {"fuchsia", 0xFFFF00FFu},
      {"orange", 0xFFFFA500u},    {"purple", 0xFF800080u},
      {"pink", 0xFFFFC0CBu},      {"brown", 0xFFA52A2Au},
      {"gray", 0xFF808080u},      {"grey", 0xFF808080u},
      {"silver", 0xFFC0C0C0u},    {"gold", 0xFFFFD700u},
      {"teal", 0xFF008080u},      {"olive", 0xFF808000u},
      {"maroon", 0xFF800000u},    {"skyblue", 0xFF87CEEBu},
      {"crimson", 0xFFDC143Cu},   {"coral", 0xFFFF7F50u},
      {"darkgreen", 0xFF006400u}, {"darkblue", 0xFF00008Bu},
      {"darkred", 0xFF8B0000u},   {"lightgray", 0xFFD3D3D3u},
      {"darkgray", 0xFFA9A9A9u},  {"transparent", 0x00000000u}};
  size_t i;
  while (len > 0 && (unsigned char)s[0] <= 0x20u) { s++; len--; }
  while (len > 0 && (unsigned char)s[len - 1u] <= 0x20u) len--;
  if (len == 0) return fallback;
  if (s[0] == '#') {
    if (len == 4u) {
      int r = cv_hex(s[1]), g = cv_hex(s[2]), b = cv_hex(s[3]);
      if (r >= 0 && g >= 0 && b >= 0) {
        return 0xFF000000u | ((uint32_t)(r * 17) << 16) |
               ((uint32_t)(g * 17) << 8) | (uint32_t)(b * 17);
      }
    } else if (len == 7u || len == 9u) {
      uint32_t rgb = 0, a = 0xFFu;
      for (i = 1u; i < 7u; i++) {
        int h = cv_hex(s[i]);
        if (h < 0) return fallback;
        rgb = (rgb << 4) | (uint32_t)h;
      }
      if (len == 9u) {
        int h0 = cv_hex(s[7]), h1 = cv_hex(s[8]);
        if (h0 < 0 || h1 < 0) return fallback;
        a = (uint32_t)((h0 << 4) | h1);
      }
      return (a << 24) | rgb;
    }
    return fallback;
  }
  if (len >= 4u && capy_js_ascii_lower(s[0]) == 'r' &&
      capy_js_ascii_lower(s[1]) == 'g' && capy_js_ascii_lower(s[2]) == 'b') {
    double comp[4] = {0.0, 0.0, 0.0, 1.0};
    int ci = 0;
    size_t p = 3u;
    if (p < len && capy_js_ascii_lower(s[p]) == 'a') p++;
    while (p < len && s[p] != '(') p++;
    if (p < len) p++;
    while (p < len && ci < 4) {
      size_t start;
      int ok = 0;
      while (p < len && ((unsigned char)s[p] <= 0x20u || s[p] == ',')) p++;
      if (p >= len || s[p] == ')') break;
      start = p;
      while (p < len && s[p] != ',' && s[p] != ')') p++;
      comp[ci++] = capy_js_parse_float_str(s + start, p - start, &ok);
    }
    if (ci >= 3) {
      uint32_t r = comp[0] < 0 ? 0u : (comp[0] > 255 ? 255u : (uint32_t)comp[0]);
      uint32_t g = comp[1] < 0 ? 0u : (comp[1] > 255 ? 255u : (uint32_t)comp[1]);
      uint32_t b = comp[2] < 0 ? 0u : (comp[2] > 255 ? 255u : (uint32_t)comp[2]);
      double af = ci >= 4 ? comp[3] : 1.0;
      uint32_t a = af <= 0.0 ? 0u : (af >= 1.0 ? 255u : (uint32_t)(af * 255.0 + 0.5));
      return (a << 24) | (r << 16) | (g << 8) | b;
    }
    return fallback;
  }
  for (i = 0; i < sizeof(named) / sizeof(named[0]); i++) {
    if (cv_eq_ci(s, len, named[i].name)) return named[i].argb;
  }
  return fallback;
}

static void cv_blend_px(struct capy_js_canvas *cv, int32_t x, int32_t y,
                        uint32_t src) {
  uint32_t sa = (src >> 24) & 0xFFu;
  uint32_t *dstp;
  if (x < 0 || y < 0 || (uint32_t)x >= cv->width || (uint32_t)y >= cv->height) {
    return;
  }
  if (sa == 0u) return;
  dstp = &cv->pixels[(size_t)y * cv->width + (size_t)x];
  if (sa == 255u) {
    *dstp = src;
    return;
  }
  {
    uint32_t dst = *dstp;
    uint32_t inv = 255u - sa;
    uint32_t r = (((src >> 16) & 0xFFu) * sa + ((dst >> 16) & 0xFFu) * inv) / 255u;
    uint32_t g = (((src >> 8) & 0xFFu) * sa + ((dst >> 8) & 0xFFu) * inv) / 255u;
    uint32_t b = ((src & 0xFFu) * sa + (dst & 0xFFu) * inv) / 255u;
    uint32_t a = sa + ((((dst >> 24) & 0xFFu) * inv) / 255u);
    if (a > 255u) a = 255u;
    *dstp = (a << 24) | (r << 16) | (g << 8) | b;
  }
}

static void cv_fill_rect_raw(struct capy_js_canvas *cv, int32_t x, int32_t y,
                             int32_t w, int32_t h, uint32_t color, int clear) {
  int32_t x0, y0, x1, y1, xx, yy;
  if (w < 0) { x += w; w = -w; }
  if (h < 0) { y += h; h = -h; }
  if (w <= 0 || h <= 0) return;
  x0 = x < 0 ? 0 : x;
  y0 = y < 0 ? 0 : y;
  x1 = x + w;
  y1 = y + h;
  if (x1 > (int32_t)cv->width) x1 = (int32_t)cv->width;
  if (y1 > (int32_t)cv->height) y1 = (int32_t)cv->height;
  for (yy = y0; yy < y1; yy++) {
    for (xx = x0; xx < x1; xx++) {
      if (clear) cv->pixels[(size_t)yy * cv->width + (size_t)xx] = 0u;
      else cv_blend_px(cv, xx, yy, color);
    }
  }
}

static void cv_draw_disc(struct capy_js_canvas *cv, int32_t cx, int32_t cy,
                         int32_t rad, uint32_t color) {
  int32_t dy, dx;
  if (rad <= 0) {
    cv_blend_px(cv, cx, cy, color);
    return;
  }
  for (dy = -rad; dy <= rad; dy++) {
    for (dx = -rad; dx <= rad; dx++) {
      if (dx * dx + dy * dy <= rad * rad) {
        cv_blend_px(cv, cx + dx, cy + dy, color);
      }
    }
  }
}

static void cv_draw_line(struct capy_js_canvas *cv, int32_t x0, int32_t y0,
                         int32_t x1, int32_t y1, int32_t rad, uint32_t color) {
  int32_t dx = x1 > x0 ? (x1 - x0) : (x0 - x1);
  int32_t dy = y1 > y0 ? (y1 - y0) : (y0 - y1);
  int32_t sx = x0 < x1 ? 1 : -1;
  int32_t sy = y0 < y1 ? 1 : -1;
  int32_t err = dx - dy;
  int32_t steps = dx + dy + 2;
  if (steps > 2048) steps = 2048;
  while (steps-- > 0) {
    cv_draw_disc(cv, x0, y0, rad, color);
    if (x0 == x1 && y0 == y1) break;
    {
      int32_t e2 = 2 * err;
      if (e2 > -dy) { err -= dy; x0 += sx; }
      if (e2 < dx) { err += dx; y0 += sy; }
    }
  }
}

static void cv_path_add(struct capy_js_canvas *cv, double x, double y,
                        int is_move) {
  double sx = cv->sx != 0.0 ? cv->sx : 1.0;
  double sy = cv->sy != 0.0 ? cv->sy : 1.0;
  double lx = x * sx, ly = y * sy;
  if (cv->rot != 0.0) {
    double c = capy_js_cos(cv->rot), s = capy_js_sin(cv->rot);
    double rx = lx * c - ly * s, ry = lx * s + ly * c;
    lx = rx; ly = ry;
  }
  if (cv->path_count >= CAPY_JS_CANVAS_MAX_PATH) return;
  cv->path[cv->path_count].x = lx + cv->tx;
  cv->path[cv->path_count].y = ly + cv->ty;
  cv->path[cv->path_count].is_move = is_move;
  cv->path_count++;
}

static void cv_stroke_path(struct capy_js_canvas *cv) {
  size_t i;
  int32_t rad = (int32_t)(cv->line_width * 0.5);
  if (cv->path_count < 2u) return;
  for (i = 1u; i < cv->path_count; i++) {
    if (cv->path[i].is_move) continue;
    cv_draw_line(cv, (int32_t)capy_js_round(cv->path[i - 1u].x),
                 (int32_t)capy_js_round(cv->path[i - 1u].y),
                 (int32_t)capy_js_round(cv->path[i].x),
                 (int32_t)capy_js_round(cv->path[i].y), rad, cv->stroke_color);
  }
}

static void cv_fill_path(struct capy_js_canvas *cv) {
  double miny, maxy;
  int32_t y0, y1, y;
  size_t i;
  if (cv->path_count < 3u) return;
  miny = maxy = cv->path[0].y;
  for (i = 1u; i < cv->path_count; i++) {
    if (cv->path[i].y < miny) miny = cv->path[i].y;
    if (cv->path[i].y > maxy) maxy = cv->path[i].y;
  }
  y0 = (int32_t)capy_js_floor(miny);
  y1 = (int32_t)capy_js_ceil(maxy);
  if (y0 < 0) y0 = 0;
  if (y1 >= (int32_t)cv->height) y1 = (int32_t)cv->height - 1;

  for (y = y0; y <= y1; y++) {
    double xs[CAPY_JS_CANVAS_MAX_PATH];
    size_t xcount = 0;
    double py = (double)y + 0.5;
    size_t sub_start = 0;
    for (i = 0; i < cv->path_count; i++) {
      size_t next;
      double ax, ay, bx, by;
      if (i > 0 && cv->path[i].is_move) sub_start = i;
      next = (i + 1u < cv->path_count && !cv->path[i + 1u].is_move)
                 ? (i + 1u)
                 : sub_start;
      ax = cv->path[i].x;
      ay = cv->path[i].y;
      bx = cv->path[next].x;
      by = cv->path[next].y;
      if ((ay <= py && by > py) || (by <= py && ay > py)) {
        double t = (py - ay) / (by - ay);
        if (xcount < CAPY_JS_CANVAS_MAX_PATH) {
          xs[xcount++] = ax + t * (bx - ax);
        }
      }
    }
    /* Insertion sort intersections */
    for (i = 1u; i < xcount; i++) {
      double key = xs[i];
      size_t j = i;
      while (j > 0 && xs[j - 1u] > key) {
        xs[j] = xs[j - 1u];
        j--;
      }
      xs[j] = key;
    }
    for (i = 0; i + 1u < xcount; i += 2u) {
      int32_t lx = (int32_t)capy_js_ceil(xs[i] - 0.5);
      int32_t rx = (int32_t)capy_js_floor(xs[i + 1u] - 0.5);
      int32_t x;
      if (lx < 0) lx = 0;
      if (rx >= (int32_t)cv->width) rx = (int32_t)cv->width - 1;
      for (x = lx; x <= rx; x++) cv_blend_px(cv, x, y, cv->fill_color);
    }
  }
}

static void cv_fill_text(struct capy_js_canvas *cv, const char *s, size_t len,
                         double x, double y) {
  int32_t scale = cv->font_scale > 0 ? cv->font_scale : 1;
  int32_t ox = (int32_t)capy_js_round(x + cv->tx);
  int32_t oy = (int32_t)capy_js_round(y + cv->ty) - 7 * scale;
  size_t i;
  for (i = 0; i < len; i++) {
    unsigned char ch = (unsigned char)s[i];
    const uint8_t *glyph;
    int32_t row, col;
    if (ch < 0x20u || ch > 0x7Eu) ch = '?';
    glyph = g_font5x7[ch - 0x20u];
    for (row = 0; row < 7; row++) {
      uint8_t bits = glyph[row];
      for (col = 0; col < 5; col++) {
        if (bits & (uint8_t)(0x10u >> col)) {
          cv_fill_rect_raw(cv, ox + col * scale, oy + row * scale, scale, scale,
                           cv->fill_color, 0);
        }
      }
    }
    ox += 6 * scale;
  }
}

static uint32_t cv_parse_dom_dim(const struct capy_dom_doc *doc,
                                 const struct capy_dom_node *n,
                                 const char *attr, uint32_t def_val,
                                 uint32_t max_val) {
  size_t off = 0, len = 0;
  int ok = 0;
  int64_t v;
  if (!capy_dom_find_attr(doc, n, attr, &off, &len) || len == 0) return def_val;
  v = capy_js_parse_int_str(doc->strings + off, len, 10, &ok);
  if (!ok || v <= 0) return def_val;
  if ((uint64_t)v > max_val) return max_val;
  return (uint32_t)v;
}

int capy_js_canvas_get_or_create(struct capy_js_vm *vm, size_t dom_node,
                                 size_t *canvas_idx_out) {
  size_t i;
  const struct capy_dom_node *n;
  if (!vm->rt) {
    if (vm->report) vm->report->sandbox_violations++;
    return capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
  }
  if ((vm->policy->capabilities & CAPY_JS_CAP_CANVAS) == 0u) {
    if (vm->report) vm->report->capability_denials++;
    return capy_js_fail(vm, CAPY_JS_ERR_CAPABILITY);
  }
  n = capy_dom_node_at(vm->doc, dom_node);
  if (!n || !capy_js_str_eq(n->name, "canvas")) {
    return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
  }
  for (i = 0; i < CAPY_JS_MAX_CANVASES; i++) {
    if (vm->rt->canvases[i].in_use && vm->rt->canvases[i].dom_node == dom_node) {
      *canvas_idx_out = i;
      return CAPY_JS_OK;
    }
  }
  for (i = 0; i < CAPY_JS_MAX_CANVASES; i++) {
    if (!vm->rt->canvases[i].in_use) {
      struct capy_js_canvas *cv = &vm->rt->canvases[i];
      size_t p, total;
      cv->in_use = 1;
      cv->dom_node = dom_node;
      cv->width = cv_parse_dom_dim(vm->doc, n, "width", 320u,
                                   CAPY_JS_CANVAS_MAX_W);
      cv->height = cv_parse_dom_dim(vm->doc, n, "height", 200u,
                                    CAPY_JS_CANVAS_MAX_H);
      cv->dirty = 1;
      cv->fill_color = 0xFF000000u;
      cv->stroke_color = 0xFF000000u;
      cv->line_width = 1.0;
      cv->tx = 0.0;
      cv->ty = 0.0;
      cv->font_scale = 1;
      capy_js_copy_cstr(cv->fill_style_str, sizeof(cv->fill_style_str),
                        "#000000", 7u);
      capy_js_copy_cstr(cv->stroke_style_str, sizeof(cv->stroke_style_str),
                        "#000000", 7u);
      capy_js_copy_cstr(cv->font_str, sizeof(cv->font_str), "10px monospace",
                        14u);
      cv->path_count = 0;
      cv->save_depth = 0;
      total = (size_t)cv->width * (size_t)cv->height;
      for (p = 0; p < total; p++) cv->pixels[p] = 0u;
      *canvas_idx_out = i;
      return CAPY_JS_OK;
    }
  }
  return capy_js_fail(vm, CAPY_JS_ERR_BUDGET_MEMORY);
}

int capy_js_canvas_get_prop(struct capy_js_vm *vm, size_t canvas_idx,
                            const char *prop, size_t prop_len,
                            struct capy_js_val *out) {
  struct capy_js_canvas *cv;
  if (!vm->rt || canvas_idx >= CAPY_JS_MAX_CANVASES ||
      !vm->rt->canvases[canvas_idx].in_use) {
    return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
  }
  cv = &vm->rt->canvases[canvas_idx];
  if (capy_js_mem_eq(prop, prop_len, "fillStyle", 9u)) {
    return capy_js_alloc_string(vm, cv->fill_style_str,
                                capy_js_cstr_len(cv->fill_style_str), out);
  }
  if (capy_js_mem_eq(prop, prop_len, "strokeStyle", 11u)) {
    return capy_js_alloc_string(vm, cv->stroke_style_str,
                                capy_js_cstr_len(cv->stroke_style_str), out);
  }
  if (capy_js_mem_eq(prop, prop_len, "lineWidth", 9u)) {
    capy_js_val_num(out, cv->line_width);
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(prop, prop_len, "font", 4u)) {
    return capy_js_alloc_string(vm, cv->font_str,
                                capy_js_cstr_len(cv->font_str), out);
  }
  if (capy_js_mem_eq(prop, prop_len, "canvas", 6u)) {
    out->kind = CAPY_JSV_ELEMENT;
    out->u.idx = cv->dom_node;
    return CAPY_JS_OK;
  }
  capy_js_val_undef(out);
  return CAPY_JS_OK;
}

int capy_js_canvas_set_prop(struct capy_js_vm *vm, size_t canvas_idx,
                            const char *prop, size_t prop_len,
                            const struct capy_js_val *val) {
  struct capy_js_canvas *cv;
  struct capy_js_val sv;
  const char *sb;
  size_t slen = 0;
  int rc;
  if (!vm->rt || canvas_idx >= CAPY_JS_MAX_CANVASES ||
      !vm->rt->canvases[canvas_idx].in_use) {
    return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
  }
  cv = &vm->rt->canvases[canvas_idx];
  if (capy_js_mem_eq(prop, prop_len, "fillStyle", 9u)) {
    rc = capy_js_to_string(vm, val, &sv);
    if (rc != CAPY_JS_OK) return rc;
    sb = capy_js_val_bytes(vm, &sv, &slen);
    capy_js_copy_cstr(cv->fill_style_str, sizeof(cv->fill_style_str), sb, slen);
    cv->fill_color = cv_parse_color(sb, slen, cv->fill_color);
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(prop, prop_len, "strokeStyle", 11u)) {
    rc = capy_js_to_string(vm, val, &sv);
    if (rc != CAPY_JS_OK) return rc;
    sb = capy_js_val_bytes(vm, &sv, &slen);
    capy_js_copy_cstr(cv->stroke_style_str, sizeof(cv->stroke_style_str), sb,
                      slen);
    cv->stroke_color = cv_parse_color(sb, slen, cv->stroke_color);
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(prop, prop_len, "lineWidth", 9u)) {
    double lw = capy_js_to_double(vm, val);
    if (!capy_js_isnan(lw) && lw > 0.0) {
      if (lw > 32.0) lw = 32.0;
      cv->line_width = lw;
    }
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(prop, prop_len, "font", 4u)) {
    size_t i = 0;
    rc = capy_js_to_string(vm, val, &sv);
    if (rc != CAPY_JS_OK) return rc;
    sb = capy_js_val_bytes(vm, &sv, &slen);
    capy_js_copy_cstr(cv->font_str, sizeof(cv->font_str), sb, slen);
    while (i < slen && !(sb[i] >= '0' && sb[i] <= '9')) i++;
    if (i < slen) {
      int ok = 0;
      int64_t px = capy_js_parse_int_str(sb + i, slen - i, 10, &ok);
      if (ok && px > 0) {
        int sc = (int)((px + 4) / 8);
        if (sc < 1) sc = 1;
        if (sc > 4) sc = 4;
        cv->font_scale = sc;
      }
    }
    return CAPY_JS_OK;
  }
  /* Ignore harmless style setters like textAlign/textBaseline. */
  return CAPY_JS_OK;
}

int capy_js_canvas_call_method(struct capy_js_vm *vm, size_t canvas_idx,
                               const char *method, size_t method_len,
                               const struct capy_js_val *args, size_t argc,
                               struct capy_js_val *out) {
  struct capy_js_canvas *cv;
  capy_js_val_undef(out);
  if (!vm->rt || canvas_idx >= CAPY_JS_MAX_CANVASES ||
      !vm->rt->canvases[canvas_idx].in_use) {
    return capy_js_fail(vm, CAPY_JS_ERR_RUNTIME);
  }
  if (capy_js_mem_eq(method, method_len, "getImageData", 12u)) {
    if (vm->report) vm->report->sandbox_violations++;
    return capy_js_fail(vm, CAPY_JS_ERR_SANDBOX);
  }
  cv = &vm->rt->canvases[canvas_idx];
  if (capy_js_mem_eq(method, method_len, "fillRect", 8u) && argc >= 4u) {
    int32_t x = (int32_t)capy_js_round(capy_js_to_double(vm, &args[0]) + cv->tx);
    int32_t y = (int32_t)capy_js_round(capy_js_to_double(vm, &args[1]) + cv->ty);
    int32_t w = (int32_t)capy_js_round(capy_js_to_double(vm, &args[2]));
    int32_t h = (int32_t)capy_js_round(capy_js_to_double(vm, &args[3]));
    cv_fill_rect_raw(cv, x, y, w, h, cv->fill_color, 0);
    cv->dirty = 1;
    vm->rt->canvas_dirty = 1;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(method, method_len, "clearRect", 9u) && argc >= 4u) {
    int32_t x = (int32_t)capy_js_round(capy_js_to_double(vm, &args[0]) + cv->tx);
    int32_t y = (int32_t)capy_js_round(capy_js_to_double(vm, &args[1]) + cv->ty);
    int32_t w = (int32_t)capy_js_round(capy_js_to_double(vm, &args[2]));
    int32_t h = (int32_t)capy_js_round(capy_js_to_double(vm, &args[3]));
    cv_fill_rect_raw(cv, x, y, w, h, 0u, 1);
    cv->dirty = 1;
    vm->rt->canvas_dirty = 1;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(method, method_len, "strokeRect", 10u) && argc >= 4u) {
    int32_t x = (int32_t)capy_js_round(capy_js_to_double(vm, &args[0]) + cv->tx);
    int32_t y = (int32_t)capy_js_round(capy_js_to_double(vm, &args[1]) + cv->ty);
    int32_t w = (int32_t)capy_js_round(capy_js_to_double(vm, &args[2]));
    int32_t h = (int32_t)capy_js_round(capy_js_to_double(vm, &args[3]));
    int32_t lw = (int32_t)capy_js_round(cv->line_width);
    if (lw < 1) lw = 1;
    cv_fill_rect_raw(cv, x, y, w, lw, cv->stroke_color, 0);
    cv_fill_rect_raw(cv, x, y + h - lw, w, lw, cv->stroke_color, 0);
    cv_fill_rect_raw(cv, x, y, lw, h, cv->stroke_color, 0);
    cv_fill_rect_raw(cv, x + w - lw, y, lw, h, cv->stroke_color, 0);
    cv->dirty = 1;
    vm->rt->canvas_dirty = 1;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(method, method_len, "beginPath", 9u)) {
    cv->path_count = 0;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(method, method_len, "closePath", 9u)) {
    if (cv->path_count > 1u) {
      size_t start = cv->path_count - 1u;
      while (start > 0 && !cv->path[start].is_move) start--;
      cv_path_add(cv, cv->path[start].x - cv->tx, cv->path[start].y - cv->ty, 0);
    }
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(method, method_len, "moveTo", 6u) && argc >= 2u) {
    cv_path_add(cv, capy_js_to_double(vm, &args[0]),
                capy_js_to_double(vm, &args[1]), 1);
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(method, method_len, "lineTo", 6u) && argc >= 2u) {
    cv_path_add(cv, capy_js_to_double(vm, &args[0]),
                capy_js_to_double(vm, &args[1]), cv->path_count == 0);
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(method, method_len, "rect", 4u) && argc >= 4u) {
    double x = capy_js_to_double(vm, &args[0]);
    double y = capy_js_to_double(vm, &args[1]);
    double w = capy_js_to_double(vm, &args[2]);
    double h = capy_js_to_double(vm, &args[3]);
    cv_path_add(cv, x, y, 1);
    cv_path_add(cv, x + w, y, 0);
    cv_path_add(cv, x + w, y + h, 0);
    cv_path_add(cv, x, y + h, 0);
    cv_path_add(cv, x, y, 0);
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(method, method_len, "arc", 3u) && argc >= 5u) {
    double cx = capy_js_to_double(vm, &args[0]);
    double cy = capy_js_to_double(vm, &args[1]);
    double r = capy_js_to_double(vm, &args[2]);
    double a0 = capy_js_to_double(vm, &args[3]);
    double a1 = capy_js_to_double(vm, &args[4]);
    int ccw = (argc >= 6u) ? capy_js_to_bool(&args[5]) : 0;
    double span = a1 - a0;
    int segs, s;
    if (r < 0.0) return CAPY_JS_OK;
    if (ccw && span > 0.0) span -= 6.28318530717958647692;
    if (!ccw && span < 0.0) span += 6.28318530717958647692;
    segs = (int)(capy_js_fabs(span) * 6.0);
    if (segs < 8) segs = 8;
    if (segs > 32) segs = 32;
    for (s = 0; s <= segs; s++) {
      double ang = a0 + span * ((double)s / (double)segs);
      double px = cx + r * capy_js_cos(ang);
      double py = cy + r * capy_js_sin(ang);
      cv_path_add(cv, px, py, s == 0 && cv->path_count == 0);
    }
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(method, method_len, "fill", 4u)) {
    cv_fill_path(cv);
    cv->dirty = 1;
    vm->rt->canvas_dirty = 1;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(method, method_len, "stroke", 6u)) {
    cv_stroke_path(cv);
    cv->dirty = 1;
    vm->rt->canvas_dirty = 1;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(method, method_len, "fillText", 8u) && argc >= 3u) {
    struct capy_js_val sv;
    const char *sb;
    size_t slen = 0;
    int rc = capy_js_to_string(vm, &args[0], &sv);
    if (rc != CAPY_JS_OK) return rc;
    sb = capy_js_val_bytes(vm, &sv, &slen);
    cv_fill_text(cv, sb, slen, capy_js_to_double(vm, &args[1]),
                 capy_js_to_double(vm, &args[2]));
    cv->dirty = 1;
    vm->rt->canvas_dirty = 1;
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(method, method_len, "save", 4u)) {
    if (cv->save_depth < CAPY_JS_CANVAS_MAX_SAVE) {
      struct capy_js_canvas_state *st = &cv->save_stack[cv->save_depth++];
      st->fill_color = cv->fill_color;
      st->stroke_color = cv->stroke_color;
      st->line_width = cv->line_width;
      st->tx = cv->tx;
      st->ty = cv->ty;
      st->font_scale = cv->font_scale;
    }
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(method, method_len, "restore", 7u)) {
    if (cv->save_depth > 0) {
      struct capy_js_canvas_state *st = &cv->save_stack[--cv->save_depth];
      cv->fill_color = st->fill_color;
      cv->stroke_color = st->stroke_color;
      cv->line_width = st->line_width;
      cv->tx = st->tx;
      cv->ty = st->ty;
      cv->font_scale = st->font_scale;
    }
    return CAPY_JS_OK;
  }
  if (capy_js_mem_eq(method, method_len, "translate", 9u) && argc >= 2u) {
    cv->tx += capy_js_to_double(vm, &args[0]);
    cv->ty += capy_js_to_double(vm, &args[1]);
    return CAPY_JS_OK;
  }
  return CAPY_JS_OK;
}

void capy_js_canvas2d_init(struct capy_js_canvas *cv, size_t dom_node,
                           uint32_t w, uint32_t h) {
  size_t i, total;
  if (!cv) return;
  if (w == 0u) w = 320u;
  if (h == 0u) h = 200u;
  if (w > CAPY_JS_CANVAS_MAX_W) w = CAPY_JS_CANVAS_MAX_W;
  if (h > CAPY_JS_CANVAS_MAX_H) h = CAPY_JS_CANVAS_MAX_H;
  cv->in_use = 1;
  cv->dom_node = dom_node;
  cv->width = w;
  cv->height = h;
  cv->dirty = 1;
  cv->fill_color = 0xFF000000u;
  cv->stroke_color = 0xFF000000u;
  cv->line_width = 1.0;
  cv->tx = 0.0; cv->ty = 0.0;
  cv->sx = 1.0; cv->sy = 1.0;
  cv->rot = 0.0;
  cv->font_scale = 1;
  capy_js_copy_cstr(cv->fill_style_str, sizeof(cv->fill_style_str), "#000000", 7u);
  capy_js_copy_cstr(cv->stroke_style_str, sizeof(cv->stroke_style_str), "#000000", 7u);
  capy_js_copy_cstr(cv->font_str, sizeof(cv->font_str), "10px monospace", 14u);
  cv->path_count = 0u;
  cv->save_depth = 0u;
  total = (size_t)w * (size_t)h;
  for (i = 0u; i < total; ++i) cv->pixels[i] = 0u;
}

void capy_js_canvas2d_set_prop(struct capy_js_canvas *cv, const char *prop,
                               size_t prop_len, const char *sval, size_t slen,
                               double nval) {
  if (!cv || !prop) return;
  if (cv_eq_ci(prop, prop_len, "fillStyle") && sval) {
    capy_js_copy_cstr(cv->fill_style_str, sizeof(cv->fill_style_str), sval, slen);
    cv->fill_color = cv_parse_color(sval, slen, cv->fill_color);
  } else if (cv_eq_ci(prop, prop_len, "strokeStyle") && sval) {
    capy_js_copy_cstr(cv->stroke_style_str, sizeof(cv->stroke_style_str), sval, slen);
    cv->stroke_color = cv_parse_color(sval, slen, cv->stroke_color);
  } else if (cv_eq_ci(prop, prop_len, "lineWidth")) {
    if (!capy_js_isnan(nval) && nval > 0.0)
      cv->line_width = nval > 32.0 ? 32.0 : nval;
  } else if (cv_eq_ci(prop, prop_len, "font") && sval) {
    size_t i = 0u;
    capy_js_copy_cstr(cv->font_str, sizeof(cv->font_str), sval, slen);
    while (i < slen && !(sval[i] >= '0' && sval[i] <= '9')) i++;
    if (i < slen) {
      int ok = 0;
      int64_t px = capy_js_parse_int_str(sval + i, slen - i, 10, &ok);
      if (ok && px > 0) {
        int sc = (int)((px + 4) / 8);
        if (sc < 1) sc = 1;
        if (sc > 4) sc = 4;
        cv->font_scale = sc;
      }
    }
  }
}

double capy_js_canvas2d_measure_text(const struct capy_js_canvas *cv,
                                     const char *s, size_t len) {
  int32_t scale = (cv && cv->font_scale > 0) ? cv->font_scale : 1;
  (void)s;
  return (double)((int32_t)len * 6 * scale);
}

void capy_js_canvas2d_op(struct capy_js_canvas *cv, const char *m, size_t mlen,
                         const double *a, size_t n, const char *text,
                         size_t tlen) {
  if (!cv || !m) return;
  if (cv_eq_ci(m, mlen, "fillRect") && n >= 4u) {
    double sx = cv->sx != 0.0 ? cv->sx : 1.0, sy = cv->sy != 0.0 ? cv->sy : 1.0;
    cv_fill_rect_raw(cv, (int32_t)capy_js_round(a[0] * sx + cv->tx),
                     (int32_t)capy_js_round(a[1] * sy + cv->ty),
                     (int32_t)capy_js_round(a[2] * sx),
                     (int32_t)capy_js_round(a[3] * sy), cv->fill_color, 0);
    cv->dirty = 1;
  } else if (cv_eq_ci(m, mlen, "clearRect") && n >= 4u) {
    cv_fill_rect_raw(cv, (int32_t)capy_js_round(a[0] + cv->tx),
                     (int32_t)capy_js_round(a[1] + cv->ty),
                     (int32_t)capy_js_round(a[2]),
                     (int32_t)capy_js_round(a[3]), 0u, 1);
    cv->dirty = 1;
  } else if (cv_eq_ci(m, mlen, "strokeRect") && n >= 4u) {
    int32_t x = (int32_t)capy_js_round(a[0] + cv->tx);
    int32_t y = (int32_t)capy_js_round(a[1] + cv->ty);
    int32_t w = (int32_t)capy_js_round(a[2]), h = (int32_t)capy_js_round(a[3]);
    int32_t lw = (int32_t)capy_js_round(cv->line_width);
    if (lw < 1) lw = 1;
    cv_fill_rect_raw(cv, x, y, w, lw, cv->stroke_color, 0);
    cv_fill_rect_raw(cv, x, y + h - lw, w, lw, cv->stroke_color, 0);
    cv_fill_rect_raw(cv, x, y, lw, h, cv->stroke_color, 0);
    cv_fill_rect_raw(cv, x + w - lw, y, lw, h, cv->stroke_color, 0);
    cv->dirty = 1;
  } else if (cv_eq_ci(m, mlen, "beginPath")) {
    cv->path_count = 0u;
  } else if (cv_eq_ci(m, mlen, "closePath")) {
    if (cv->path_count > 1u && cv->path_count < CAPY_JS_CANVAS_MAX_PATH) {
      size_t start = cv->path_count - 1u;
      while (start > 0u && !cv->path[start].is_move) start--;
      cv->path[cv->path_count].x = cv->path[start].x;
      cv->path[cv->path_count].y = cv->path[start].y;
      cv->path[cv->path_count].is_move = 0;
      cv->path_count++;
    }
  } else if (cv_eq_ci(m, mlen, "moveTo") && n >= 2u) {
    cv_path_add(cv, a[0], a[1], 1);
  } else if (cv_eq_ci(m, mlen, "lineTo") && n >= 2u) {
    cv_path_add(cv, a[0], a[1], cv->path_count == 0u);
  } else if (cv_eq_ci(m, mlen, "rect") && n >= 4u) {
    cv_path_add(cv, a[0], a[1], 1);
    cv_path_add(cv, a[0] + a[2], a[1], 0);
    cv_path_add(cv, a[0] + a[2], a[1] + a[3], 0);
    cv_path_add(cv, a[0], a[1] + a[3], 0);
    cv_path_add(cv, a[0], a[1], 0);
  } else if (cv_eq_ci(m, mlen, "arc") && n >= 5u) {
    double span = a[4] - a[3];
    int ccw = (n >= 6u && a[5] != 0.0);
    int segs, s;
    if (a[2] < 0.0) return;
    if (ccw && span > 0.0) span -= 6.28318530717958647692;
    if (!ccw && span < 0.0) span += 6.28318530717958647692;
    segs = (int)(capy_js_fabs(span) * 6.0);
    if (segs < 8) segs = 8;
    if (segs > 32) segs = 32;
    for (s = 0; s <= segs; ++s) {
      double ang = a[3] + span * ((double)s / (double)segs);
      cv_path_add(cv, a[0] + a[2] * capy_js_cos(ang),
                  a[1] + a[2] * capy_js_sin(ang),
                  s == 0 && cv->path_count == 0u);
    }
  } else if (cv_eq_ci(m, mlen, "fill")) {
    cv_fill_path(cv); cv->dirty = 1;
  } else if (cv_eq_ci(m, mlen, "stroke")) {
    cv_stroke_path(cv); cv->dirty = 1;
  } else if ((cv_eq_ci(m, mlen, "fillText") || cv_eq_ci(m, mlen, "strokeText")) &&
             text && n >= 2u) {
    uint32_t old = cv->fill_color;
    if (cv_eq_ci(m, mlen, "strokeText")) cv->fill_color = cv->stroke_color;
    cv_fill_text(cv, text, tlen, a[0], a[1]);
    cv->fill_color = old;
    cv->dirty = 1;
  } else if (cv_eq_ci(m, mlen, "save")) {
    if (cv->save_depth < CAPY_JS_CANVAS_MAX_SAVE) {
      struct capy_js_canvas_state *st = &cv->save_stack[cv->save_depth++];
      st->fill_color = cv->fill_color; st->stroke_color = cv->stroke_color;
      st->line_width = cv->line_width; st->tx = cv->tx; st->ty = cv->ty;
      st->font_scale = cv->font_scale;
    }
  } else if (cv_eq_ci(m, mlen, "restore")) {
    if (cv->save_depth > 0u) {
      struct capy_js_canvas_state *st = &cv->save_stack[--cv->save_depth];
      cv->fill_color = st->fill_color; cv->stroke_color = st->stroke_color;
      cv->line_width = st->line_width; cv->tx = st->tx; cv->ty = st->ty;
      cv->font_scale = st->font_scale;
    }
  } else if (cv_eq_ci(m, mlen, "translate") && n >= 2u) {
    cv->tx += a[0]; cv->ty += a[1];
  } else if (cv_eq_ci(m, mlen, "scale") && n >= 2u) {
    cv->sx = (cv->sx != 0.0 ? cv->sx : 1.0) * a[0];
    cv->sy = (cv->sy != 0.0 ? cv->sy : 1.0) * a[1];
  } else if (cv_eq_ci(m, mlen, "rotate") && n >= 1u) {
    cv->rot += a[0];
  }
}

void capy_js_canvas2d_draw_pixels(struct capy_js_canvas *cv,
                                  const uint32_t *src, uint32_t sw, uint32_t sh,
                                  int32_t dx, int32_t dy, int32_t dw,
                                  int32_t dh) {
  int32_t y, x;
  if (!cv || !src || sw == 0u || sh == 0u || dw <= 0 || dh <= 0) return;
  for (y = 0; y < dh; ++y) {
    int32_t oy = dy + (int32_t)capy_js_round(cv->ty) + y;
    uint32_t sy;
    if (oy < 0 || (uint32_t)oy >= cv->height) continue;
    sy = (uint32_t)(((uint64_t)y * sh) / (uint64_t)dh);
    for (x = 0; x < dw; ++x) {
      int32_t ox = dx + (int32_t)capy_js_round(cv->tx) + x;
      uint32_t sx;
      if (ox < 0 || (uint32_t)ox >= cv->width) continue;
      sx = (uint32_t)(((uint64_t)x * sw) / (uint64_t)dw);
      cv_blend_px(cv, ox, oy, src[(size_t)sy * sw + sx]);
    }
  }
  cv->dirty = 1;
}
