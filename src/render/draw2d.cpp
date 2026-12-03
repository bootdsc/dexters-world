// =============================================================================
//  render/draw2d.cpp — rectangles, text and tiled block art
//
//  Part of the renderer; see render.h for the frame order and internal.h for
//  the state the parts share. Built as one translation unit on the board
//  (src/unity.cpp) and as separate ones on the host.
//
//  Everything here takes logical coordinates in units (setUnit), works out the
//  logical rectangle, and writes the stored pixels it covers: logical column x
//  is stored column x >> XSHIFT, and only the current field's rows are written.
// =============================================================================
#include "internal.h"
#include "../font5x14.h"

namespace render {

// ---- primitives -------------------------------------------------------------

void fill(uint16_t c) {
  const uint32_t v = (uint32_t)c | ((uint32_t)c << 16);
  uint32_t* p = (uint32_t*)raw();
  for (int i = 0; i < FB_W * FB_ROWS / 2; ++i) p[i] = v;
}

// 1: every caller passes logical 480x320 coordinates (render.h, "the
// framebuffer model"). setUnit stays for code that lays out in bigger units.
static int s_unit = 1;
void setUnit(int u) { s_unit = u < 1 ? 1 : u; }
int  unit() { return s_unit; }

// Calls with an odd logical x or width (rect, dim) or an odd text x. The board
// stores every other column, so an odd edge draws differently there than in
// the browser (UI_SPEC 1). Counted on every build, read by the render tests;
// declared where it is used rather than in render.h.
static int s_odd = 0;
int  oddCalls() { return s_odd; }
void resetOddCalls() { s_odd = 0; }

// A logical rectangle, clipped, as stored columns [c0, c1) and logical rows
// [y0, y1). False when nothing is left.
struct Box { int c0, c1, y0, y1; };
static bool boxOf(int x, int y, int w, int h, Box& b) {
  int x1 = x + w, y1 = y + h;
  if (x < 0) x = 0;
  if (y < 0) y = 0;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  if (x >= x1 || y >= y1) return false;
  b.c0 = x >> XSHIFT;
  b.c1 = ((x1 - 1) >> XSHIFT) + 1;
  b.y0 = y;
  b.y1 = y1;
  return true;
}

void dim(int x, int y, int w, int h, int keep) {
  if (((x | w) * s_unit) & 1) ++s_odd;
  Box b;
  if (!boxOf(x * s_unit, y * s_unit, w * s_unit, h * s_unit, b)) return;
  if (keep < 0) keep = 0;
  if (keep > 256) keep = 256;
  for (int yy = fieldStart(b.y0); yy < b.y1; yy += RSTEP) {
    uint16_t* p = rowAt(yy);
    for (int i = b.c0; i < b.c1; ++i) {
      // Panel byte order: swap, scale each channel, swap back.
      const uint32_t v = (uint32_t)((p[i] >> 8) | (p[i] << 8)) & 0xFFFFu;
      const uint32_t r = ((v >> 11) * (uint32_t)keep) >> 8;
      const uint32_t g = (((v >> 5) & 63u) * (uint32_t)keep) >> 8;
      const uint32_t bl = ((v & 31u) * (uint32_t)keep) >> 8;
      const uint32_t o = (r << 11) | (g << 5) | bl;
      p[i] = (uint16_t)((o >> 8) | ((o & 0xFFu) << 8));
    }
  }
}

void textShadow(int x, int y, const char* s, uint16_t c, int scale) {
  // The shadow is black, one stored column right on the board and the same two
  // logical pixels in the browser, and one row down: both builds show the same
  // picture. Drawn at unit 1 so it stays a shadow rather than a second copy.
  const int u = s_unit;
  s_unit = 1;
  text(x * u + 2, y * u + 1, s, pack(0, 0, 0), scale * u);
  s_unit = u;
  text(x, y, s, c, scale);
}

void textOutline(int x, int y, const char* s, uint16_t c, int scale) {
  // A black ring, one stored column left and right and one row up and down,
  // plus the drop shadow corner: text over the night sky or a cloud stays
  // readable, where a one-side shadow let stars sit inside the letters.
  const int u = s_unit;
  s_unit = 1;
  static const int8_t kOff[5][2] = {{-2, 0}, {2, 0}, {0, -1}, {0, 1}, {2, 1}};
  for (const auto& o : kOff)
    text(x * u + o[0], y * u + o[1], s, pack(0, 0, 0), scale * u);
  s_unit = u;
  text(x, y, s, c, scale);
}

void rect(int x, int y, int w, int h, uint16_t c) {
  if (((x | w) * s_unit) & 1) ++s_odd;
  Box b;
  if (!boxOf(x * s_unit, y * s_unit, w * s_unit, h * s_unit, b)) return;
  for (int yy = fieldStart(b.y0); yy < b.y1; yy += RSTEP) {
    uint16_t* p = rowAt(yy);
    for (int i = b.c0; i < b.c1; ++i) p[i] = c;
  }
}

void frameRect(int x, int y, int w, int h, int t, uint16_t c) {
  rect(x, y, w, t, c);
  rect(x, y + h - t, w, t, c);
  rect(x, y, t, h, c);
  rect(x + w - t, y, t, h, c);
}

// One glyph of font5x14.h: five columns of 2 * scale logical pixels, fourteen
// rows of scale. Written straight into the stored rows rather than as a rect()
// per pixel: the HUD draws a few hundred glyphs a frame on the board.
static void glyph(int x, int y, const uint16_t* cols, uint16_t c, int scale) {
  const int cw = 2 * scale;
  for (int gx = 0; gx < FONT14_W; ++gx) {
    const uint16_t bits = cols[gx];
    if (!bits) continue;
    int lx0 = x + gx * cw, lx1 = lx0 + cw;
    if (lx0 < 0) lx0 = 0;
    if (lx1 > W) lx1 = W;
    if (lx0 >= lx1) continue;
    const int c0 = lx0 >> XSHIFT, c1 = ((lx1 - 1) >> XSHIFT) + 1;
    for (int gy = 0; gy < FONT14_H; ++gy) {
      if (!((bits >> gy) & 1u)) continue;
      int y0 = y + gy * scale, y1 = y0 + scale;
      if (y0 < 0) y0 = 0;
      if (y1 > H) y1 = H;
      for (int yy = fieldStart(y0); yy < y1; yy += RSTEP) {
        uint16_t* p = rowAt(yy);
        for (int i = c0; i < c1; ++i) p[i] = c;
      }
    }
  }
}

// A glyph's advance in font columns, its gap included. Codes outside the font
// advance like a space, so a stray byte leaves a gap rather than a pile-up.
static int advance(unsigned char ch) {
  if (ch < (unsigned char)FONT14_FIRST || ch > (unsigned char)FONT14_LAST)
    return kFont5x14Adv[' ' - FONT14_FIRST];
  return kFont5x14Adv[ch - (unsigned char)FONT14_FIRST];
}

void text(int x, int y, const char* s, uint16_t c, int scale) {
  // Scale 1 is the 10 x 14 logical cell: a font column is 2 logical pixels, one
  // stored column on the board, so every glyph edge lands on an even x.
  const int sc = scale * s_unit;
  x *= s_unit;
  y *= s_unit;
  if (x & 1) ++s_odd;
  if (y >= H || y + FONT14_H * sc <= 0) return;
  for (; *s; ++s) {
    const unsigned char ch = (unsigned char)*s;
    if (ch >= (unsigned char)FONT14_FIRST && ch <= (unsigned char)FONT14_LAST &&
        x < W)
      glyph(x, y, kFont5x14[ch - (unsigned char)FONT14_FIRST], c, sc);
    x += advance(ch) * 2 * sc;
  }
}

// In the caller's units, like every other measure here. The last glyph's gap
// is not part of the width, so centred text is centred on its ink.
int textWidth(const char* s, int scale) {
  int cols = 0;
  for (const char* p = s; *p; ++p) cols += advance((unsigned char)*p);
  if (cols) cols -= 1;
  return cols * 2 * scale;
}

void textCentred(int cx, int y, const char* s, uint16_t c, int scale) {
  // On an even x, so the board and the browser show the same picture.
  text((cx - textWidth(s, scale) / 2) & ~1, y, s, c, scale);
}

// ---- block art outside the 3D pass ------------------------------------------

// Both of the public entry points below, in logical pixels. `zoom` of 0 means
// stretch one tile over the whole rectangle; anything else repeats the tile at
// that many logical pixels per texel.
//
// Written as a direct pixel loop rather than one rect() per texel, which is the
// way the tool icons are drawn and does not scale past an icon: a full-screen
// tiling that way is tens of thousands of clipped one-pixel calls. This is one
// store per stored pixel, which is what fill() already costs every frame.
//
// Two lookups are hoisted out of the inner loop -- the palette, which lives in
// flash, and the per-column texel index, which would otherwise be a divide per
// pixel. What is left is a load and a store.
static void texFill(int x, int y, int w, int h, uint8_t mat, bool top,
                    int zoom, int mul) {
  if (mat >= world::B_COUNT || w <= 0 || h <= 0) return;
  buildTextures();

  Box b;
  if (!boxOf(x, y, w, h, b)) return;

  uint16_t lut[textures::TEXELS];
  for (int i = 0; i < textures::TEXELS; ++i) {
    int r = (textures::kTexPal[mat][i][0] * mul) >> 8;
    int g = (textures::kTexPal[mat][i][1] * mul) >> 8;
    int bl = (textures::kTexPal[mat][i][2] * mul) >> 8;
    lut[i] = pack((uint8_t)(r > 255 ? 255 : r), (uint8_t)(g > 255 ? 255 : g),
                  (uint8_t)(bl > 255 ? 255 : bl));
  }

  // s_tex is [material][u][v] -- column-major, so a texel is tex[u * TEX_N + v].
  const uint8_t* tex = top ? s_topFor[mat] : &s_tex[mat][0][0];

  // The texel column of each stored column, sampled at its logical x (clamped
  // into the rectangle, for a stored column only partly inside it).
  uint8_t ucol[FB_W];
  for (int c = b.c0; c < b.c1; ++c) {
    int lx = (c << XSHIFT) - x;
    if (lx < 0) lx = 0;
    ucol[c] = (uint8_t)(zoom > 0 ? ((lx / zoom) & (textures::TEX_N - 1))
                                 : ((lx * textures::TEX_N) / w));
  }

  for (int py = fieldStart(b.y0); py < b.y1; py += RSTEP) {
    const int ly = py - y;
    const int v = zoom > 0 ? ((ly / zoom) & (textures::TEX_N - 1))
                           : ((ly * textures::TEX_N) / h);
    uint16_t* p = rowAt(py);
    for (int c = b.c0; c < b.c1; ++c)
      p[c] = lut[tex[ucol[c] * textures::TEX_N + v]];
  }
}

void stretchTex(int x, int y, int w, int h, uint8_t mat, bool top, int mul) {
  texFill(x * s_unit, y * s_unit, w * s_unit, h * s_unit, mat, top, 0, mul);
}

void tileTex(int x, int y, int w, int h, uint8_t mat, bool top, int zoom,
             int mul) {
  texFill(x * s_unit, y * s_unit, w * s_unit, h * s_unit, mat, top,
          (zoom < 1 ? 1 : zoom) * s_unit, mul);
}

}  // namespace render
