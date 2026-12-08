// =============================================================================
//  render/world_pass.cpp — the columns: walls, floors, the selection box
//
//  Part of the renderer; see render.h for the frame order and internal.h for
//  the state the parts share. Built as one translation unit on the board
//  (src/unity.cpp) and as separate ones on the host.
// =============================================================================
#include "internal.h"
#include "../content/special_art.h"
#include "../world.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#ifdef DEV_SERIAL
#include "esp_cpu.h"
#endif

namespace render {

// ---- pictures for the frames -------------------------------------------------

#ifndef DW_PICTURE_SLOTS
#define DW_PICTURE_SLOTS 0
#endif
#if DW_PICTURE_SLOTS > 0
static uint8_t s_pic[DW_PICTURE_SLOTS][PIC_N * PIC_N * 3];
#endif
static int s_picN = 0;

int pictureSlots() { return DW_PICTURE_SLOTS; }
bool setPicture(int i, const uint8_t* rgb) {
#if DW_PICTURE_SLOTS > 0
  if (i < 0 || i >= DW_PICTURE_SLOTS || !rgb) return false;
  for (int k = 0; k < PIC_N * PIC_N * 3; ++k) s_pic[i][k] = rgb[k];
  return true;
#else
  (void)i; (void)rgb;
  return false;
#endif
}
void setPictureCount(int n) {
  s_picN = n < 0 ? 0 : (n > DW_PICTURE_SLOTS ? DW_PICTURE_SLOTS : n);
}
int pictureCount() { return s_picN; }
const uint8_t* picture(int i) {
#if DW_PICTURE_SLOTS > 0
  if (i >= 0 && i < s_picN) return s_pic[i];
#endif
  (void)i;
  return nullptr;
}

// One column of a framed face. A wooden rim round the picture, then the
// picture itself, both lit like the block. Column fixed by u, row stepped down
// v the way a texture is: a block is 65536 in Q12, so the row inside the
// picture is the low sixteen bits scaled to PIC_N.
// p is the stored column's top; the span's rows in this field are found here.
// K and T are the span's light (face, ambient and torch, less the fog) and fog,
// 0..256 each: the picture's colour goes through the same sum as a block's,
// pal * (1 - night) + tint * night, times K, into the fog by T.
static void drawFrameSpan(const raycast::Span& s, uint16_t* p, int K, int T) {
  const int fi = s.mat - raycast::MAT_FRAME;
  // The secret shop's glyph (version 4): the shop spawner's own picture on a
  // dark slate, hung on a shop's wall over the room's stair.
  const bool glyph = world::frame(fi).seq == world::GLYPH_SEQ;
#if DW_PICTURE_SLOTS > 0
  const uint8_t* pic = (s_picN && !glyph) ? s_pic[world::frame(fi).seq % s_picN] : nullptr;
#else
  const uint8_t* pic = nullptr;
#endif
  const int nk = ((int)s_night256 * K) >> 8;
  const int A  = ((256 - (int)s_night256) * K) >> 8;
  const int Br = ((90  * nk) >> 8) + (((int)s_fogR * T) >> 8);
  const int Bg = ((110 * nk) >> 8) + (((int)s_fogG * T) >> 8);
  const int Bb = ((150 * nk) >> 8) + (((int)s_fogB * T) >> 8);
  constexpr int RIM = 3;                          // texels of 64: 2 wood, 1 gilt
  const int col = ((int)s.u * PIC_N) >> 8;
  const bool rimCol = col < RIM || col >= PIC_N - RIM;
  const bool giltCol = col == RIM - 1 || col == PIC_N - RIM;
  const int ys = fieldStart(s.y0);
  uint32_t v = s.vStartQ12 + (uint32_t)(ys - s.y0) * s.vStepQ12;
  const uint32_t vStep = (uint32_t)s.vStepQ12 << YSHIFT;
  p += (ys >> YSHIFT) * FB_W;
  for (int y = ys; y < s.y1; y += RSTEP, p += FB_W, v += vStep) {
    const int row = (int)(((v & 0xFFFFu) * (uint32_t)PIC_N) >> 16);
    int r, g, b;
    if (glyph) {
      // A two-texel slate rim, then the spawner's art at 16 of 64.
      const bool rim = col < 2 || col >= PIC_N - 2 || row < 2 || row >= PIC_N - 2;
      const int k = rim ? 0 : special_art::texel(game::SI_SHOP, row >> 2, col >> 2);
      if (k) {
        const uint8_t* c = special_art::kPal[game::SI_SHOP][k];
        r = c[0]; g = c[1]; b = c[2];
      } else if (rim) {
        r = 24; g = 22; b = 28;
      } else {
        r = 46; g = 44; b = 54;
      }
    } else if (!pic) {
      // No pictures held: the frame icon, blown up.
      const int k = special_art::texel(game::SI_FRAME, row >> 2, col >> 2);
      const uint8_t* c = special_art::kPal[game::SI_FRAME][k ? k : 1];
      r = c[0]; g = c[1]; b = c[2];
    } else if (rimCol || row < RIM || row >= PIC_N - RIM) {
      const bool gilt = (giltCol && row >= RIM - 1 && row <= PIC_N - RIM)
                     || ((row == RIM - 1 || row == PIC_N - RIM) && !rimCol)
                     || ((row == RIM - 1 || row == PIC_N - RIM) && giltCol);
      if (gilt) { r = 205; g = 155; b = 55; } else { r = 70; g = 40; b = 15; }
    } else {
      const uint8_t* c = pic + (row * PIC_N + col) * 3;
      r = c[0]; g = c[1]; b = c[2];
    }
    r = ((r * A) >> 8) + Br; g = ((g * A) >> 8) + Bg; b = ((b * A) >> 8) + Bb;
    *p = pack((uint8_t)(r > 255 ? 255 : r), (uint8_t)(g > 255 ? 255 : g),
              (uint8_t)(b > 255 ? 255 : b));
  }
}

// Sky where nothing was painted, walls with texture down a fixed column of the
// tile, floors and ceilings perspective-correct through s_invRow. Each column
// writes only its own pixels and its own occlusion entries, which is what lets
// two cores share the pass with no locking.

// Which of the four grain levels each texel of a face takes. One tile shared by
// every material: the material decides how far apart the four levels are, not
// what the pattern is, so this costs 64 bytes of flash for all of them.
// Stored column-major — eight runs of eight — because a span reads one column
// of it all the way down. Row-major meant a stride-8 index per pixel in the
// hottest loop in the program, for nothing.
static const uint8_t kGrain[64] = {
  1,0,2,1,0,2,1,3,   // u = 0
  2,1,0,3,1,1,0,2,   // u = 1
  0,3,1,2,1,0,2,1,   // u = 2
  1,2,1,0,3,1,2,0,   // u = 3
  3,0,2,1,2,1,3,1,   // u = 4
  1,2,3,1,0,2,1,2,   // u = 5
  0,1,1,2,1,3,0,1,   // u = 6
  2,1,0,1,2,0,1,2,   // u = 7
};

// The outline colour. One value for every material and every hour: the box is
// the same box wherever it lands, and Minecraft draws it black.
//
// Not picked per material by luminance: that changes the colour of the
// highlight halfway through mining across a snow line, and gives two blocks side
// by side two different boxes. Reading the outline as "this is the block" is
// worth more than reading it against every possible background.
constexpr uint16_t C_SEL_EDGE = pack(8, 8, 10);

// Topmost painted row per column, sampled at ZBUCKETS distances. drawWorld
// fills it; drawMobs clips billboards against it. 1.9 KB to let a mob be
// correctly hidden by the hill in front of it.
uint16_t s_limit[FB_W][raycast::ZBUCKETS];
// The slab band per column and bucket: rows a nearer overhang already owns.
// The selected block, per column: what reached the screen, what the block's own
// projection was, and what it is made of. Filled by drawColumns; consumed by
// drawSelBox once both cores have finished, which is the only moment a column
// may look at its neighbours.
static int16_t s_selVis0[FB_W], s_selVis1[FB_W];
static int16_t s_selGeo0[FB_W], s_selGeo1[FB_W];

uint16_t s_slabHi[FB_W][raycast::ZBUCKETS];
uint16_t s_slabLo[FB_W][raycast::ZBUCKETS];

// ---- world ------------------------------------------------------------------

// One stripe of columns. Split out from drawWorld so the two cores can each
// take half — the walker is most of the frame, so halving it is most of the win.
// One textured floor span.
//
// Deliberately its own function and deliberately NOT inlined. The span loop
// already keeps a dozen values live — the span, the shade rows, the dither
// parity, the framebuffer pointer — and the floor path adds a dozen more: two
// texture coordinates, two steps, four span constants, the tile, two palette
// rows. Xtensa has sixteen visible registers, so inlined it spills the inner
// loop to the stack and every floor pixel pays for it. A call gets a fresh
// register window.
static void __attribute__((noinline))
drawFloorSpan(uint16_t* p, const raycast::Span& s, const SpanShade& sh,
              int horizon, const raycast::Camera& cam, float rdx, float rdy) {
        // A floor, textured. Every pixel needs where on the surface it is
        // looking, which is a function of the distance to that row — and that
        // distance is dz * PROJ / (row - horizon), a divide the table above has
        // already done.
        //
        // Perspective-correct, not interpolated: the reciprocal is exact for
        // every row, so a floor cell right under the player maps as truthfully
        // as one at the far clip. Stepping u and v linearly down the span would
        // have been cheaper still and visibly wrong up close, where a single
        // cell can fill half the panel.
        // A ceiling is a floor above your head. The same plane, the same
        // arithmetic, and the only difference is that dz and (row - horizon)
        // are both negative — so their ratio, which is the only thing that
        // matters, comes out identical.
        const bool ceiling = (s.face == raycast::F_BOT);

        const float dz = cam.z - (float)s.zTop;
        const float kx = rdx * dz * raycast::PROJ * (float)textures::TEX_N;
        const float ky = rdy * dz * raycast::PROJ * (float)textures::TEX_N;
        const float bx = cam.px * (float)textures::TEX_N;
        const float by = cam.py * (float)textures::TEX_N;
        const uint8_t* tex = s_topFor[s.mat];

        // The signed reciprocal of the row's distance from the horizon. The
        // table only holds positives, so a ceiling reads it by magnitude and
        // negates; the clamp at 1 keeps the row ON the horizon, where 1/0 is
        // not a number, out of the arithmetic.
        auto invAt = [](int row) -> float {
          const int a = row < 0 ? -row : row;
          const int i = a < 1 ? 1 : (a < INV_ROWS ? a : INV_ROWS - 1);
          return row < 0 ? -s_invRow[i] : s_invRow[i];
        };

        // Rows on the wrong side of the horizon are not part of this face.
        // Clipped once here rather than tested on every pixel.
        int y = s.y0, yEnd = s.y1, r = s.y0 - horizon;
        if (ceiling) {
          if (yEnd > horizon) yEnd = horizon;
          if (y >= yEnd) return;
        } else {
          // The horizon row itself is painted with row 1's sample (invAt
          // clamps 0 to 1); skipping it left the other field's stale row there.
          if (r < 0) { y -= r; r = 0; }
        }
        // Only this field's rows: start on one, then two logical rows a
        // stored row. p comes in as the stored column's top.
        if (!inField(y)) { ++y; ++r; }
        if (y >= yEnd) return;
        p += (y >> YSHIFT) * FB_W;

        // Two paths, and the split is the whole reason a textured floor is
        // affordable.
        //
        // The walker emits one span per cell, so a frame is a few thousand
        // floor spans and most of them are two or three pixels tall — a distant
        // cell seen edge-on. The per-pixel work is not the problem; the SETUP
        // is, paid once per span whatever its height, and its two integer
        // divides above all.
        //
        // So: a short span takes one sample and fills, which is what it would
        // have looked like anyway at two pixels tall. A tall one — the handful
        // that cover most of the panel — steps affine in 16.16 between exact
        // fixes eight rows apart, and eight is a shift rather than a divide.
        //
        // Magnitudes are safe because dz cancels: kx * inv works out as
        // rdx * distance * TEX_N, and distance is bounded by MAX_DIST.
        constexpr int SEG = 8;

        #define FLOOR_SAMPLE_AT(row) \
            ({ const float iv = invAt(row); \
               const int su = (int)(bx + kx * iv) & 15; \
               const int sv = (int)(by + ky * iv) & 15; \
               tex[(su << 4) | sv]; })

        if (yEnd - y <= (4 << YSHIFT)) {
          // One texel for the whole span, taken from its middle: one colour
          // shaded, not the span's whole palette. Most floor spans are these.
          const uint16_t c = shadeK(sh, FLOOR_SAMPLE_AT(r + ((yEnd - y) >> 1)));
          for (; y < yEnd; y += RSTEP, p += FB_W) *p = c;
        } else {
          // A tall span: its palette once, then one load a pixel.
          uint16_t pal[TEXELS];
          for (int k = 0; k < TEXELS; ++k) pal[k] = shadeK(sh, k);
          float inv = invAt(r);
          int32_t u = (int32_t)((bx + kx * inv) * 65536.0f);
          int32_t v = (int32_t)((by + ky * inv) * 65536.0f);
          while (yEnd - y >= (SEG << YSHIFT)) {
            const int r2 = r + (SEG << YSHIFT);
            inv = invAt(r2);
            const int32_t u2 = (int32_t)((bx + kx * inv) * 65536.0f);
            const int32_t v2 = (int32_t)((by + ky * inv) * 65536.0f);
            const int32_t du = (u2 - u) >> 3;      // SEG is 8, so this is /SEG
            const int32_t dv = (v2 - v) >> 3;
            for (int i = 0; i < SEG; ++i, y += RSTEP, p += FB_W, u += du, v += dv)
              *p = pal[tex[(((u >> 16) & 15) << 4) | ((v >> 16) & 15)]];
            u = u2; v = v2; r = r2;
          }
          // Tail: fewer than SEG rows left, so one sample rather than another
          // fix-up pair.
          if (y < yEnd) {
            const uint16_t c = pal[FLOOR_SAMPLE_AT(r + ((yEnd - y) >> 1))];
            for (; y < yEnd; y += RSTEP, p += FB_W) *p = c;
          }
        }
        #undef FLOOR_SAMPLE_AT
}

// Where a span sits on the light-and-fog ramp (internal.h), in sixteenths of a
// rung: its distance, pulled toward the lit end by a small glow the player
// carries. The two cells at your feet are readable at any hour, which is the
// difference between a dark game and a blind one. The glow keeps its radius
// AND its strength in cells and rungs: sixteenths of a cell against a
// threshold of forty is two and a half cells either way. This is the span's
// fog position; torch light comes off it for the light (spanLight).
// The Glow juice widens it to seven cells (setPlayerGlow).
static int s_glowQ = 40;
void setPlayerGlow(bool on) { s_glowQ = on ? 112 : 40; }

static inline int spanQ(const raycast::Span& s) {
  int q = (int)(((int32_t)s.distQ8 * s_rungMul) >> 16) + Q_LIT;
  const int glow = (int)(s.distQ8 >> 4) - s_glowQ;
  if (glow < 0) q += glow;                          // -s_glowQ..0, strongest underfoot
  return q < 0 ? 0 : q;
}

// The light position: torch light on the cell pulls it further toward the lit
// end, exactly as if it were closer. Only the light: the fog stays at the
// span's own distance (WORKLIST F8, 2026-12-02). With the fog on this position
// too, a cell lit to LIGHT_MAX sat 6 rungs short of the 8 the fog takes to
// close and was never more than a sixteenth fogged, so it popped in at the
// far stop.
static inline int spanLight(int q, const raycast::Span& s) {
  q -= (int)s.lit << 4;
  return q < 0 ? 0 : q;
}

// Light (K) at light position qL and fog (T) at fog position qF for a face,
// with ambient amb: below Q_LIT the face is lifted from the hour's ambient
// toward fully lit, and from Q_LIT on the fog closes. K <= 256 - T, which is
// what keeps a channel's multiply-adds inside 16 bits. A span with no torch
// light has qL == qF, which is the single ramp position it always had.
static inline void lightAt(int qL, int qF, int amb, int face, uint32_t& K, int& T) {
  const int A = qL < Q_LIT ? amb + (((256 - amb) * (Q_LIT - qL)) / Q_LIT) : amb;
  T = fogTq(qF);
  K = (uint32_t)((((int)kFace256[face] * A) >> 8) * (256 - T)) >> 8;
}

// One span's palette weights: its light and fog, and the far detail, which
// moves weight from the texels to the face's mean colour as the texels shrink
// below a few pixels. Per span, a few multiplies; nothing here is per pixel.
static inline void spanShade(SpanShade& sh, const raycast::Span& s) {
  const int mat = s.mat;
  uint32_t K; int T;
  const int q = spanQ(s);
  lightAt(spanLight(q, s), q, s_matAmb[mat], s.face, K, T);
  int W = (((int)s.distQ8 - LOD_NEAR_Q8) * LOD_MUL) >> 16;
  W = W < 0 ? 0 : (W > 256 ? 256 : W);
  const uint32_t k2 = (K * (uint32_t)W) >> 8;
  const int top = s.face >= raycast::F_TOP;         // floors read the top tile
  sh.rb = s_baseRB[mat];
  sh.g  = s_baseG[mat];
  sh.k1 = K - k2;
  sh.crb = s_avgRB[mat][top] * k2 + s_fogRB * (uint32_t)T;
  sh.cg  = (uint32_t)s_avgG[mat][top] * k2 + (uint32_t)s_fogG8 * (uint32_t)T;
  sh.K = K; sh.T = T;
  if (s.sel) {
    // The selection lift, folded into the weights: c * 0.7 + 76.5, which is
    // lift() for every colour of the span at once. A different set of weights,
    // not a different code path: the block under the crosshair keeps its
    // texture and its shading.
    sh.k1 = (sh.k1 * 179u) >> 8;
    const uint32_t r = ((sh.crb >> 16) * 179u >> 8) + 19584u;
    const uint32_t b = ((sh.crb & 0xFFFFu) * 179u >> 8) + 19584u;
    sh.crb = (r << 16) | b;
    sh.cg = ((sh.cg * 179u) >> 8) + 19584u;
  }
}

// The lit top rule and the contact shadow of a span, from its colour 0. They
// fade with the fog as the face does, so distant terrain never turns back into
// a ruled grid.
static inline void spanRules(const SpanShade& sh, uint16_t& bevel, uint16_t& edge) {
  const uint32_t rb = ((sh.rb[0] * sh.k1 + sh.crb) >> 8) & 0x00FF00FFu;
  const uint32_t g  = ((uint32_t)sh.g[0] * sh.k1 + sh.cg) >> 8;
  const uint32_t mE = (87u * (uint32_t)(256 - sh.T)) >> 8;    // 0.34 toward black
  const uint32_t mB = (56u * (uint32_t)(256 - sh.T)) >> 8;    // 0.22 toward white
  edge  = toPanel(rb * (256u - mE), g * (256u - mE));
  bevel = toPanel(rb * (256u - mB) + 255u * mB * 0x00010001u, g * (256u - mB) + 255u * mB);
}

// What the world pass did, for the frame-cost counters (render::drawCounts):
// grid cells walked, spans painted and stored pixels written by spans.
// And how many palette colours the spans shaded: the per-span cost that
// replaced the per-pixel dither.
static uint32_t s_cntCells = 0, s_cntSpans = 0, s_cntPix = 0, s_cntShades = 0;

static void drawColumns(const raycast::Camera& cam, int selX, int selY, int selZ,
                        int xStart, int stride) {
  uint32_t cntCells = 0, cntSpans = 0, cntPix = 0, cntShades = 0;
  uint16_t* base = raw();

  raycast::Span spans[raycast::MAX_SPANS];
  raycast::ColumnResult res;
  const int horizon = (int)cam.horizon;
#ifdef DEV_SERIAL
  uint32_t fSpans = 0, fTall = 0, fPix = 0, fSeg = 0;
  uint32_t castCy = 0;
  const uint32_t colCy0 = esp_cpu_get_cycle_count();
#endif
  for (int c = xStart; c < FB_W; c += stride) {
    // One ray per stored column, at its logical x.
    const int x = c << XSHIFT;
    uint16_t* const colBase = base + c;
#ifdef DEV_SERIAL
    const uint32_t c0 = esp_cpu_get_cycle_count();
#endif
    const int n = raycast::castColumn(cam, x, selX, selY, selZ, spans, res);
#ifdef DEV_SERIAL
    castCy += esp_cpu_get_cycle_count() - c0;
#endif
    cntCells += res.cells;
    cntSpans += (uint32_t)n;

    // This column's ray, rebuilt the same way the walker builds it. A textured
    // floor needs to know which way it is looking, and recomputing it here is
    // two multiplies a column rather than eight more bytes on every span.
    const float camOff = 2.0f * (float)x / (float)W - 1.0f;
    const float rdx = cam.dx + cam.planeX * camOff;
    const float rdy = cam.dy + cam.planeY * camOff;

    // Sky goes exactly where nothing was painted. That is a list now, not a
    // single run from the top: the gap you see under a bridge is sky with
    // terrain both above and below it. Filling the whole panel first and
    // overdrawing would be ~90% waste — the walker covers most of the screen.
    // The gradient's two dithered colours a row: this column takes its parity's.
    const uint16_t* bg = &s_bg[0][c & 1];
    for (int i = 0; i < res.nOpen; ++i) {
      const int ys = fieldStart(res.open[i].y0);
      uint16_t* q = colBase + (ys >> YSHIFT) * FB_W;
      for (int y = ys; y < res.open[i].y1; y += RSTEP, q += FB_W) *q = bg[y * 2];
    }
    // Own-column writes only, so the two cores never touch the same byte.
    s_selVis0[c] = res.selY0;
    s_selVis1[c] = res.selY1;
    s_selGeo0[c] = res.selGeoY0;
    s_selGeo1[c] = res.selGeoY1;

    for (int k = 0; k < raycast::ZBUCKETS; ++k) {
      s_limit[c][k]  = res.limit[k];
      s_slabHi[c][k] = res.slabHi[k];
      s_slabLo[c][k] = res.slabLo[k];
    }

    for (int i = 0; i < n; ++i) {
      const raycast::Span& s = spans[i];
      // Pixels this span covers in the stored buffer, for the counters.
      cntPix += (uint32_t)((s.y1 - s.y0 + RSTEP - 1) >> YSHIFT);
      if (raycast::isFrameMat(s.mat)) {
        uint32_t K; int T;
        const int q = spanQ(s);
        lightAt(spanLight(q, s), q, s_amb256, s.face, K, T);
        drawFrameSpan(s, colBase, (int)K, T);
        continue;
      }
      // The span's own light, fog and far detail, as palette weights. Torch
      // light pulls a block's light toward the lit end of the ramp, which is
      // exactly the same operation as bringing it closer; its fog stays at its
      // own distance. Continuous: no bands, so no
      // dither, and the highlight is a different set of weights rather than a
      // different code path.
      SpanShade sh;
      spanShade(sh, s);
      const int ys = fieldStart(s.y0);
      uint16_t* p = colBase + (ys >> YSHIFT) * FB_W;

      // Texture goes on vertical faces only, and only where there is room for
      // it to read as surface. On the two-pixel slivers a distant block turns
      // into it is noise, and those slivers are most of the spans in a frame.
      // Span heights in STORED rows (RSTEP logical rows each), so the board
      // takes the textured, floor and bevel paths for exactly the spans it
      // did before the canvas doubled: the same work per frame.
      if (s.cap && s.y1 - s.y0 > 2 * RSTEP) {
        // A vertical face, so it has a real position on the block in both
        // directions: u across, fixed for the whole span because a vertical
        // face seen from one screen column is hit at one horizontal position,
        // and v down, stepped in 8.8 by the walker.
        //
        // One tile across the face, so brick courses line up and a grass lip
        // sits on the top edge. The span's palette is shaded once, here: one
        // distance for the whole span, so eight colours cover every pixel.
        const uint8_t* col = s_tex[s.mat][((int)s.u * textures::TEX_N) >> 8];
        uint32_t v = s.vStartQ12 + (uint32_t)(ys - s.y0) * s.vStepQ12;
        const uint32_t vStep = (uint32_t)s.vStepQ12 << YSHIFT;
        uint16_t pal[TEXELS];
        for (int k = 0; k < TEXELS; ++k) pal[k] = shadeK(sh, k);
        cntShades += TEXELS;
        for (int y = ys; y < s.y1; y += RSTEP, p += FB_W, v += vStep)
          *p = pal[col[(v >> 12) & (textures::TEX_N - 1)]];
      } else if ((s.face == raycast::F_TOP || s.face == raycast::F_BOT)
                 && s.y1 - s.y0 > 1 * RSTEP) {
#ifdef DEV_SERIAL
        // The rows drawFloorSpan will actually walk: it skips everything at or
        // above the horizon, where 1/(row - horizon) is not a number.
        {
          const int fy0 = s.y0 > horizon ? s.y0 : horizon;
          const int fh  = s.y1 - fy0;
          if (fh > 0) {
            ++fSpans; fPix += (uint32_t)fh;
            if (fh > 4) { ++fTall; fSeg += (uint32_t)(fh >> 3); }
          }
        }
#endif
        drawFloorSpan(colBase, s, sh, horizon, cam, rdx, rdy);
        cntShades += (s.y1 - s.y0 > (4 << YSHIFT)) ? TEXELS : 1;   // about
      } else {
        // A sliver: one colour, the block's wobble.
        const uint16_t cA = shadeK(sh, s.tint);
        ++cntShades;
        for (int y = ys; y < s.y1; y += RSTEP, p += FB_W) *p = cA;
      }

      // Bevel. A lit rule along the top of a block and a contact shadow along
      // its bottom, so a stack of six reads as six cubes rather than as one
      // tall face with lines ruled across it.
      if (s.cap && s.y1 - s.y0 > 3 * RSTEP) {
        uint16_t bevel, edge;
        spanRules(sh, bevel, edge);
        cntShades += 2;
        if (inField(s.y0))     rowAt(s.y0)[c]     = bevel;
        if (inField(s.y1 - 1)) rowAt(s.y1 - 1)[c] = edge;

        // A span covers a whole run of like blocks now, so the boundaries
        // between them fall INSIDE it and need ruling too.
        //
        // Found by arithmetic out here, NOT by watching the texture coordinate
        // wrap inside the pixel loop. The wrap is a boundary and testing for it
        // is the obvious way, but a compare and an unpredictable branch on every
        // wall pixel costs far more than the merging saves. Two stores per
        // boundary here, and nothing at all per pixel.
        if (s.cap > 1) {
          // A tile is 65536 in Q12, and vStartQ12 is already inside one by
          // construction -- the uint16 wrapped it -- so the old mask is gone
          // rather than rewritten.
          const float step = 65536.0f / (float)s.vStepQ12;
          float yb = (float)s.y0
                   + (float)(65536u - s.vStartQ12) / (float)s.vStepQ12;
          for (; yb < (float)s.y1; yb += step) {
            const int yy = (int)yb;
            if (yy <= s.y0 || yy >= s.y1) continue;
            if (inField(yy))     rowAt(yy)[c]     = bevel;
            if (inField(yy - 1)) rowAt(yy - 1)[c] = edge;
          }
        }
      }
    }
  }
  __atomic_fetch_add(&s_cntCells, cntCells, __ATOMIC_RELAXED);
  __atomic_fetch_add(&s_cntSpans, cntSpans, __ATOMIC_RELAXED);
  __atomic_fetch_add(&s_cntPix,   cntPix,   __ATOMIC_RELAXED);
  __atomic_fetch_add(&s_cntShades, cntShades, __ATOMIC_RELAXED);
#ifdef DEV_SERIAL
  __atomic_fetch_add(&g_cyCast, castCy, __ATOMIC_RELAXED);
  __atomic_fetch_add(&g_cyCols, esp_cpu_get_cycle_count() - colCy0,
                     __ATOMIC_RELAXED);
  __atomic_fetch_add(&g_floorSpans, fSpans, __ATOMIC_RELAXED);
  __atomic_fetch_add(&g_floorTall,  fTall,  __ATOMIC_RELAXED);
  __atomic_fetch_add(&g_floorPix,   fPix,   __ATOMIC_RELAXED);
  __atomic_fetch_add(&g_floorSeg,   fSeg,   __ATOMIC_RELAXED);
#endif
}

// ---- the second core --------------------------------------------------------
//
// Columns are independent: each one walks the world read-only and writes only
// its own pixels and its own entry in the occlusion table. Two cores can take
// half each with no locking at all — the only shared state is the framebuffer,
// and they never touch the same address.
//
// The handshake is a pair of task notifications, which cost a few microseconds
// against the ~4 ms of walker time this moves off the critical path.
static TaskHandle_t s_worker = nullptr;
static TaskHandle_t s_main   = nullptr;
static const raycast::Camera* s_jobCam = nullptr;
static int s_jobSelZ = -1;
static int s_jobSelX = -1, s_jobSelY = -1;

static void workerTask(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    drawColumns(*s_jobCam, s_jobSelX, s_jobSelY, s_jobSelZ, 0, 2);
    xTaskNotifyGive(s_main);
  }
}

void startWorker() {
  s_main = xTaskGetCurrentTaskHandle();
  // Core 0 is otherwise idle: the radios are never brought up, and Arduino
  // runs loop() on core 1. Stack has to hold a Span array and a ColumnResult.
  if (xTaskCreatePinnedToCore(workerTask, "raycols", 6144, nullptr, 2,
                              &s_worker, 0) != pdPASS) {
    s_worker = nullptr;      // fall back to doing both halves inline
  }
}

#ifdef DEV_SERIAL
uint32_t g_usWorld = 0, g_usMobs = 0, g_usSky = 0, g_usSel = 0, g_usShade = 0;
uint32_t g_usPresent = 0, g_usWait = 0;
// Cycles, not microseconds: both cores run drawColumns and micros() around
// a per-column call would cost more than the call being measured. CCOUNT is
// a register read, and a delta within one core is valid even though the two
// cores' counters do not agree with each other.
uint32_t g_cyCast = 0, g_cyCols = 0;

// What the floor pass actually did, per frame: how many top-face spans reached
// drawFloorSpan, how many of those were tall enough to take its stepped path
// rather than the one-sample fill, how many pixels they covered in total, and
// how many eight-row segments those pixels were walked in.
//
// Counted at the call site rather than inside drawFloorSpan, which is
// deliberate: that function is noinline precisely because it is one register
// short of spilling its inner loop (see the comment above it), and four
// counters live across that loop would put it back over the edge. Everything
// here is a function of the span alone, so the caller can work it out for free.
//
// Accumulated per column-stripe and folded in once, because both cores run
// drawColumns and a plain += from two of them loses counts.
uint32_t g_floorSpans = 0, g_floorTall = 0, g_floorPix = 0, g_floorSeg = 0;
#endif

// The selection box, drawn once both cores have finished their columns.
//
// It has to be a post-pass. A vertical edge is a place where one column has the
// block and its neighbour does not, and inside drawColumns a column cannot see
// its neighbours — they belong to the other core and may not have been walked
// yet. Afterwards the extents are complete and one left-to-right sweep can see
// the whole silhouette.
//
// Two extents per column, not one. The visible extent is what survived the
// clipper; the geometric extent is where the block's own edges are. A boundary
// is ruled only where the two agree — anywhere they differ the boundary belongs
// to whatever is standing in front of the block, and ruling it would hang a
// line in mid-air.
//
// Everything here is proportional to the *outline*, never to the area inside
// it. Testing every row of every selected column and hashing every pixel for
// the crack stipple costs 5.7 ms on a frame where the target fills the panel;
// walking the two uncovered row ranges per side, and drawing cracks as a few
// short segments, is the same picture for a fortieth of it.

static void drawSelBox(int selX, int selY) {
  if (selX < 0) return;

  // In stored columns: a column's neighbours are the stored ones beside it.
  int bx0 = FB_W, bx1 = -1, by0 = H, by1 = -1;

  for (int x = 0; x < FB_W; ++x) {
    const int v0 = s_selVis0[x], v1 = s_selVis1[x];
    if (v0 >= v1) continue;                       // nothing of it in this column
    constexpr uint16_t col = C_SEL_EDGE;
    if (x < bx0) bx0 = x;
    if (x > bx1) bx1 = x;
    if (v0 < by0) by0 = v0;
    if (v1 > by1) by1 = v1;

    // Horizontal rules: only where the visible boundary is the block's own.
    if (v0 == s_selGeo0[x] && inField(v0))     rowAt(v0)[x] = col;
    if (v1 == s_selGeo1[x] && inField(v1 - 1)) rowAt(v1 - 1)[x] = col;

    // Vertical rules. A neighbour off the panel counts as empty, so the box
    // closes at the screen edge rather than running off it.
    const int lv0 = (x > 0)     ? s_selVis0[x - 1] : 1;
    const int lv1 = (x > 0)     ? s_selVis1[x - 1] : 0;
    const int rv0 = (x < FB_W - 1) ? s_selVis0[x + 1] : 1;
    const int rv1 = (x < FB_W - 1) ? s_selVis1[x + 1] : 0;

    // The rows a neighbour leaves uncovered are two ranges, not a scan: above
    // where it starts, and below where it ends.
    for (int side = 0; side < 2; ++side) {
      const int n0 = side ? rv0 : lv0;
      const int n1 = side ? rv1 : lv1;
      int a1 = n0 < v1 ? n0 : v1;                 // [v0, min(v1, n0))
      for (int y = fieldStart(v0); y < a1; y += RSTEP) rowAt(y)[x] = col;
      int b0 = n1 > v0 ? n1 : v0;                 // [max(v0, n1), v1)
      for (int y = fieldStart(b0); y < v1; y += RSTEP) rowAt(y)[x] = col;
    }
  }

  if (bx1 < bx0) return;                          // nothing selected on screen

  // Cracks, spreading from the centre of the face as the block gives way. Kept
  // inside the visible extent column by column so they cannot spill past the
  // silhouette onto whatever is in front of it.
  // Cracks. A stipple that spreads across the face as the block gives way,
  // reusing the same grain tile the walls do — a few lines radiating from the
  // centre, which is what this was first, reads as a sparkle drawn over the
  // block rather than as damage to it.
  //
  // Sampled every second pixel in both axes, so the cost is a quarter of the
  // face even when the player is standing close enough for it to fill the
  // panel, which is exactly when they are mining it.
  const int dmg = (int)world::damage(selX, selY);
  if (dmg < 40) return;
  // Every second stored column and every second stored row: a grain cell is a
  // stored pixel across and RSTEP logical rows down, so the board keeps the
  // grain it always had (2x2 panel pixels every 4x4) and the browser the fine
  // one. r counts stored rows; the field picks which logical row of r is drawn.
  for (int c = bx0; c <= bx1; c += 2) {
    const int v0 = s_selVis0[c], v1 = s_selVis1[c];
    const int r0 = v0 >> YSHIFT, r1 = v1 >> YSHIFT;
    if (r1 - r0 < 4) continue;
    const uint8_t* g = kGrain + (((c >> 1) & 7) << 3);
    for (int r = r0 + 1; r < r1 - 1; r += 2) {
      if (((int)g[(r >> 1) & 7] << 6) + 40 >= dmg) continue;
      const int y = (r << YSHIFT) + (YSHIFT ? field() : 0);
      if (y >= v0 && y < v1) rowAt(y)[c] = C_SEL_EDGE;
    }
  }
}

static uint32_t s_cntFrames = 0;

DrawCounts drawCounts() {
  return DrawCounts{ s_cntFrames, s_cntCells, s_cntSpans, s_cntPix, s_cntShades };
}
void resetDrawCounts() {
  s_cntFrames = s_cntCells = s_cntSpans = s_cntPix = s_cntShades = 0;
}

void drawWorld(const raycast::Camera& cam, int selX, int selY, int selZ) {
  ++s_cntFrames;
#ifdef DEV_SERIAL
  const uint32_t t0 = micros();
#endif
  if (s_worker) {
    s_jobCam = &cam; s_jobSelX = selX; s_jobSelY = selY; s_jobSelZ = selZ;
    // Interleaved, not left half / right half. A contiguous split leaves one
    // core staring at a cliff filling its whole stripe while the other looks
    // at empty sky, and the frame costs whatever the slower half costs.
    // Alternating columns gives both cores a near-identical sample of the view.
    xTaskNotifyGive(s_worker);          // core 0 takes the even columns
    drawColumns(cam, selX, selY, selZ, 1, 2); // core 1 takes the odd ones
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
  } else {
    drawColumns(cam, selX, selY, selZ, 0, 1);
  }
#ifdef DEV_SERIAL
  const uint32_t tSel = micros();
#endif
  drawSelBox(selX, selY);
#ifdef DEV_SERIAL
  g_usSel = micros() - tSel;
  g_usWorld = micros() - t0;
#endif
}

}  // namespace render
