// Ink Air - 200x200 1-bit canvas. Hardware independent: the same code draws the
// device screen and the PC previews (tools/preview).
#pragma once
#include <stdint.h>
#include <string.h>

#if defined(ARDUINO)
#include <pgmspace.h>
#define PROGMEM_ATTR PROGMEM
#else
#define PROGMEM_ATTR
#endif

struct Glyph {
  uint32_t off;
  uint8_t w, h;
  int8_t xo, yo;  // yo: baseline -> top of bitmap (negative = above the baseline)
  uint8_t adv;
};

struct Font {
  const uint8_t* bits;
  const Glyph* glyphs;
  uint8_t first, last;
  uint8_t cap_h;
};

extern const Font FONT_NUM_XL, FONT_NUM_L, FONT_NUM_M, FONT_NUM_H, FONT_UI_B, FONT_UI_M, FONT_UI_S;

enum Align : uint8_t { LEFT, CENTER, RIGHT };

class Canvas {
 public:
  static const int W = 200, H = 200, STRIDE = W / 8;
  uint8_t buf[STRIDE * H];  // 1 = ink (black), MSB first

  void clear(bool ink = false) { memset(buf, ink ? 0xFF : 0x00, sizeof(buf)); }

  inline void px(int x, int y, bool ink = true) {
    if ((unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H) return;
    uint8_t m = 0x80 >> (x & 7);
    if (ink) buf[y * STRIDE + (x >> 3)] |= m; else buf[y * STRIDE + (x >> 3)] &= ~m;
  }
  inline bool get(int x, int y) const {
    if ((unsigned)x >= (unsigned)W || (unsigned)y >= (unsigned)H) return false;
    return buf[y * STRIDE + (x >> 3)] & (0x80 >> (x & 7));
  }

  void fillRect(int x, int y, int w, int h, bool ink = true) {
    for (int j = y; j < y + h; ++j) for (int i = x; i < x + w; ++i) px(i, j, ink);
  }
  void hline(int x, int y, int w, bool ink = true) { fillRect(x, y, w, 1, ink); }
  void vline(int x, int y, int h, bool ink = true) { fillRect(x, y, 1, h, ink); }
  void rect(int x, int y, int w, int h, bool ink = true) {
    hline(x, y, w, ink); hline(x, y + h - 1, w, ink); vline(x, y, h, ink); vline(x + w - 1, y, h, ink);
  }
  void invertRect(int x, int y, int w, int h) {
    for (int j = y; j < y + h; ++j) for (int i = x; i < x + w; ++i) px(i, j, !get(i, j));
  }
  // dotted lines for grids / thresholds
  void hdots(int x, int y, int w, int period = 4) { for (int i = 0; i < w; i += period) px(x + i, y); }
  void vdots(int x, int y, int h, int period = 4) { for (int j = 0; j < h; j += period) px(x, y + j); }

  // ordered-dither fill: level 0..4 -> 0/25/50/75/100 % ink
  void shadeRect(int x, int y, int w, int h, int level) {
    for (int j = y; j < y + h; ++j) for (int i = x; i < x + w; ++i) if (shadeAt(i, j, level)) px(i, j);
  }
  static inline bool shadeAt(int x, int y, int level) {
    static const uint8_t bayer[2][2] = {{0, 2}, {3, 1}};
    return bayer[y & 1][x & 1] < level;
  }

  void fillRoundRect(int x, int y, int w, int h, int r, bool ink = true) {
    for (int j = 0; j < h; ++j) {
      int inset = 0;
      int dy = j < r ? r - 1 - j : (j >= h - r ? j - (h - r) : -1);
      if (dy >= 0) {
        // integer circle: inset so that (r-inset-0.5)^2 + (dy+0.5)^2 <= r^2
        while (inset < r) {
          long a = 2 * (r - inset) - 1, b = 2 * dy + 1;
          if (a * a + b * b <= 4L * r * r) break;
          ++inset;
        }
      }
      hline(x + inset, y + j, w - 2 * inset, ink);
    }
  }
  void roundRect(int x, int y, int w, int h, int r, int t = 1) {
    fillRoundRect(x, y, w, h, r, true);
    fillRoundRect(x + t, y + t, w - 2 * t, h - 2 * t, r - t > 0 ? r - t : 0, false);
  }
  void fillCircle(int cx, int cy, int r, bool ink = true) {
    for (int j = -r; j <= r; ++j) for (int i = -r; i <= r; ++i) if (i * i + j * j <= r * r + r / 2) px(cx + i, cy + j, ink);
  }
  void line(int x0, int y0, int x1, int y1, int t = 1, bool ink = true) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
      if (t <= 1) px(x0, y0, ink); else fillRect(x0 - (t - 1) / 2, y0 - (t - 1) / 2, t, t, ink);
      if (x0 == x1 && y0 == y1) break;
      int e2 = 2 * err;
      if (e2 >= dy) { err += dy; x0 += sx; }
      if (e2 <= dx) { err += dx; y0 += sy; }
    }
  }
  void fillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, bool ink = true) {
    int minx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2), maxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
    int miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2), maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
    for (int y = miny; y <= maxy; ++y) for (int x = minx; x <= maxx; ++x) {
      long a = (long)(x1 - x0) * (y - y0) - (long)(y1 - y0) * (x - x0);
      long b = (long)(x2 - x1) * (y - y1) - (long)(y2 - y1) * (x - x1);
      long c = (long)(x0 - x2) * (y - y2) - (long)(y0 - y2) * (x - x2);
      if ((a >= 0 && b >= 0 && c >= 0) || (a <= 0 && b <= 0 && c <= 0)) px(x, y, ink);
    }
  }

  // ---- text ----------------------------------------------------------------
  static int textWidth(const Font& f, const char* s, int tracking = 0) {
    int w = 0;
    for (; *s; ++s) {
      uint8_t c = (uint8_t)*s;
      if (c < f.first || c > f.last) continue;
      w += f.glyphs[c - f.first].adv + tracking;
    }
    return w > 0 ? w - tracking : 0;
  }
  // (x, y) = pen position on the baseline; returns the x after the text
  int text(const Font& f, int x, int y, const char* s, Align al = LEFT, bool ink = true, int tracking = 0) {
    if (al == CENTER) x -= textWidth(f, s, tracking) / 2;
    else if (al == RIGHT) x -= textWidth(f, s, tracking);
    for (; *s; ++s) {
      uint8_t c = (uint8_t)*s;
      if (c < f.first || c > f.last) continue;
      const Glyph& g = f.glyphs[c - f.first];
      int stride = (g.w + 7) >> 3;
      for (int j = 0; j < g.h; ++j) {
        const uint8_t* row = f.bits + g.off + j * stride;
        for (int i = 0; i < g.w; ++i) {
#if defined(ARDUINO)
          uint8_t b = pgm_read_byte(row + (i >> 3));
#else
          uint8_t b = row[i >> 3];
#endif
          if (b & (0x80 >> (i & 7))) px(x + g.xo + i, y + g.yo + j, ink);
        }
      }
      x += g.adv + tracking;
    }
    return x;
  }
};
