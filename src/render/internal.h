// =============================================================================
//  render/internal.h — what the parts of the renderer share
//
//  The renderer is one subsystem split over several files: shade.cpp builds
//  the tables, world_pass.cpp walks the columns and fills the occlusion tables,
//  and sky, sprites, particles and hand draw against those. frame.cpp owns the
//  framebuffer and gets it onto the panel.
//
//  Nothing outside src/render includes this but the render tests, which reach
//  the occlusion tables (test_open_ground_hides_nothing). On the board every part is
//  compiled as one translation unit (src/unity.cpp), so none of this sharing
//  costs a call the compiler cannot see through.
// =============================================================================
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "../render.h"
#include "../sprites.h"
#include "../textures.h"
#include "../world.h"

#ifdef DEV_SERIAL
#include <Arduino.h>   // micros(), for the per-stage timers
#endif

namespace render {

// ---- distance and light -----------------------------------------------------

// Light and fog are one ramp, measured in rungs of sixteen steps (q).
//
// Rungs 0..LIT are brighter than the hour's ambient light: torch light pulls a
// block down the ramp for its light, exactly as if it were closer, and the
// player's own glow does the same underfoot. The fog reads the block's own
// distance (and the glow), not the torch: a lit block fogs out at the far stop
// like any other (2026-12-02). From LIT the fog closes, squared, over FOG_RUNGS
// rungs, and those rungs span the visible fog distance less one cell
// (render::fogDist), so the haze is shut before the walker stops. A span is
// shaded at its own q: 16 steps a rung, 128 from clear to shut, and no dither.
// The shading itself is a per-span palette (world_pass.cpp spanShade): the
// material's eight colours, lit, fogged and pulled toward the face's mean
// colour with distance, computed for the span rather than looked up in a
// table, which is what freed the 21 KB the old [material][face][rung] tables
// held.
constexpr int LIT       = world::LIGHT_MAX;
constexpr int FOG_RUNGS = 8;
constexpr int Q_LIT     = LIT << 4;          // q where the fog starts
constexpr int Q_FOG     = FOG_RUNGS << 4;    // q the fog takes to close

// q per 8.8 cell of distance, in 16.16: 16 * FOG_RUNGS / (fog distance - 1)
// cells. Set by shadeFor once a frame.
extern int32_t s_rungMul;

// Fog weight, 0 (clear) to 256 (shut), at ramp position q. Squared, as it
// always was: near almost absent, far closing fast.
inline int fogTq(int q) {
  const int t = q - Q_LIT;
  if (t <= 0) return 0;
  if (t >= Q_FOG) return 256;
  return (t * t) >> 6;                       // Q_FOG^2 >> 6 == 256
}
// The ramp position of a bare distance (8.8 cells), with no light pulling it.
inline int qOfDist(int distQ8) {
  if (distQ8 < 0) distQ8 = 0;
  if (distQ8 > 65535) distQ8 = 65535;
  return (int)(((int64_t)distQ8 * s_rungMul) >> 16) + Q_LIT;
}
// A distance in cells as 8.8, for things that are not spans: mobs, drops,
// particles.
inline int distQ8Of(float d) {
  if (!(d > 0.0f)) return 0;
  if (d >= 255.0f) return 65535;
  return (int)(d * 256.0f);
}

// The selection lift: a share of the headroom above the colour, so a dark
// block lifts a long way, a pale one a little, and nothing clips to white.
inline uint8_t lift(uint8_t c) {
  return (uint8_t)((int)c + ((255 - (int)c) * 30) / 100);
}

inline uint8_t mix(uint8_t a, uint8_t b, float t) {
  const float v = (float)a + ((float)b - (float)a) * t;
  return (uint8_t)(v < 0.0f ? 0.0f : (v > 255.0f ? 255.0f : v));
}

// Far level of detail: from LOD_NEAR cells (a texel 5 logical px tall) to
// LOD_FAR (1 px) a face's texels give way, linearly, to the face's mean colour
// (textures.h kTexAvg, kTopAvg), so far faces are calm instead of shimmering.
// Folded into the span palette's weights: nothing per pixel.
constexpr int LOD_NEAR_Q8 = (int)(raycast::PROJ / (textures::TEX_N * 5.0f) * 256.0f);
constexpr int LOD_FAR_Q8  = (int)(raycast::PROJ / (textures::TEX_N * 1.0f) * 256.0f);
constexpr int LOD_MUL     = (256 << 16) / (LOD_FAR_Q8 - LOD_NEAR_Q8);

// ---- textures (shade.cpp) ---------------------------------------------------

constexpr int TEXELS = textures::TEXELS;

// 1 / (row - horizon) for every row offset a floor can be drawn at. The
// horizon reaches -213 looking fully down and a row can be VIEW_H - 1, so 384
// covers every offset with room to spare; undersized, a far floor stops
// converging.
constexpr int INV_ROWS = 384 * S;

// The texel tiles, copied out of flash into internal RAM at startup: read at
// positions that jump with the material and the ray's angle, they cost 4.9 ms
// a frame through the flash cache and nothing from SRAM.
extern uint8_t        s_tex[world::B_COUNT][textures::TEX_N][textures::TEX_N];
extern uint8_t        s_texTop[textures::TOP_N][textures::TEX_N][textures::TEX_N];
extern const uint8_t* s_topFor[world::B_COUNT];
extern float          s_invRow[INV_ROWS];
void buildTextures();

// ---- shade (shade.cpp) ------------------------------------------------------

// The hour's colours of every material: its eight texture colours and its two
// face means (side, top) with the night tint applied, as Q0 channels packed r
// in bits 16..23 and b in 0..7 (rb) beside g alone. Rebuilt when the hour
// moves; 1 KB in all.
extern uint32_t s_baseRB[world::B_COUNT][TEXELS];
extern uint16_t s_baseG[world::B_COUNT][TEXELS];
extern uint32_t s_avgRB[world::B_COUNT][2];
extern uint16_t s_avgG[world::B_COUNT][2];
// The hour's ambient light per material, 0..256: 256 for a block that makes
// its own light, which does not dim at night.
extern uint16_t s_matAmb[world::B_COUNT];
extern uint16_t s_amb256;                    // the same for anything else
extern uint16_t s_night256;                  // the moon-blue pull, 0..256
// The fog colour, packed the same way.
extern uint32_t s_fogRB;
extern uint16_t s_fogG8;

// Tops catch the sky, the two side orientations fall away from it, and an
// underside catches nothing (0.78, 0.58, 1.00, 0.34).
constexpr uint16_t kFace256[raycast::F_COUNT] = { 200, 148, 256, 87 };

// One span's palette, as weights: colour k is
//   rb[k] * k1 + crb  and  g[k] * k1 + cg,  each channel in Q8,
// which holds the light, the fog and the far detail in one multiply-add a
// channel. K and T are the light and the fog alone, for rules and pictures.
// No channel can overflow its 16 bits: k1 + the mean's weight + T <= 256.
struct SpanShade {
  const uint32_t* rb;
  const uint16_t* g;
  uint32_t k1, crb, cg;
  uint32_t K;
  int      T;
};

// A panel colour from Q8 channels (r in rb's top half, b in its bottom, g in
// g): the top bits of each, straight into RGB565, then the panel's byte order.
inline uint16_t toPanel(uint32_t rb, uint32_t g) {
  const uint32_t v = ((rb >> 16) & 0xF800u) | ((g >> 5) & 0x07E0u)
                   | ((rb & 0xFFFFu) >> 11);
  return (uint16_t)((v >> 8) | (v << 8));
}
inline uint16_t shadeK(const SpanShade& sh, int k) {
  return toPanel(sh.rb[k] * sh.k1 + sh.crb, (uint32_t)sh.g[k] * sh.k1 + sh.cg);
}

// The background gradient, two colours a row: the row's exact colour dithered
// to RGB565 by stored-column parity (and the row's own parity), so the sky has
// no bands. And the hour's light and fog.
extern uint16_t s_bg[H][2];
extern float    s_amb;
extern uint8_t  s_fogR, s_fogG, s_fogB;

// Shades a colour the way a block face is shaded, for things that are not
// blocks: mobs, drops, particles. distQ8 is the distance in 8.8 cells
// (distQ8Of), lit the torch light where it stands.
uint16_t shadeMob(uint8_t r, uint8_t g, uint8_t b, int distQ8, int lit);

// The visible fog distance this frame (governor.cpp): render::maxDist() when no
// governor runs, otherwise sliding toward it.
float fogDist();

// ---- occlusion (world_pass.cpp) ---------------------------------------------

// Topmost painted row per STORED column (index colOf(x)), sampled at ZBUCKETS
// distances, and the band of rows a nearer overhang owns, in logical rows.
// drawWorld fills them; everything drawn into the world afterwards clips
// against them. uint16_t: logical rows reach 320.
extern uint16_t s_limit[FB_W][raycast::ZBUCKETS];
extern uint16_t s_slabHi[FB_W][raycast::ZBUCKETS];
extern uint16_t s_slabLo[FB_W][raycast::ZBUCKETS];

// The column worker on core 0; render::startTasks brings it up.
void startWorker();

// ---- the framebuffer (frame.cpp) --------------------------------------------

// g_fb itself, FB_W x FB_ROWS; render.h has the model and rowPtr().
inline uint16_t* raw() { return g_fb; }

// What a 2x2 dither's row parity does from one stored row to the next: flips
// when every logical row is stored, stays when a field holds one parity. A
// constant, so the loops that use it pay nothing for it.
constexpr int PAR_FLIP = YSHIFT ? 0 : 1;

// The stored pixel of logical (x, y), for a row already known to be in the
// field.
inline uint16_t& px(int x, int y) { return rowAt(y)[x >> XSHIFT]; }

}  // namespace render
