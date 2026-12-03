// =============================================================================
//  render/shade.cpp — textures, shade tables, fog and the sky gradient
//
//  Part of the renderer; see render.h for the frame order and internal.h for
//  the state the parts share. Built as one translation unit on the board
//  (src/unity.cpp) and as separate ones on the host.
// =============================================================================
#include "internal.h"

namespace render {

// Where the sky/ground gradient turns over. Not raycast::HORIZON: the geometric
// horizon is where distant terrain converges, while this is where the haze
// finishes handing over to the ground colour, and putting it at the middle of
// the panel is what keeps the band of fog wide enough to read. It shears with
// the camera by the same number of pixels the geometric horizon does, so the
// sky stays put in the world when you look up.
constexpr int BG_HORIZON = H / 2;

// [material][face][rung][grain]. Three faces, because the thing giving a cube
// its edges is that its top, its north face and its east face are three
// different brightnesses. The last axis is four levels of surface detail: a
// vertical face is hit at one horizontal position per screen column — see
// raycast::Span::u — so a face needs no interpolation across a span, only an
// index down it, and grain costs one byte loaded per pixel.
//
// Amplitude is per material, so snow stays smooth and coal reads as stone shot
// through with black. Flat faces (tops, undersides) use levels 0 and 2 as a
// per-block wobble.

// The texel tiles, copied out of flash into internal RAM at startup.
//
// They are `static const` in the generated header, which puts them in .rodata
// — and on this chip .rodata is external flash reached through the instruction
// cache. The wall loop reads them at a position that jumps with the material
// and the ray's angle, close to the worst access pattern a cache can be given,
// and leaving them there costs 4.9 ms a frame. Four kilobytes of SRAM buys all
// of it back.
uint8_t s_tex[world::B_COUNT][textures::TEX_N][textures::TEX_N];

// Top faces, for the materials whose top is not their side, and a per-material
// pointer that resolves which of the two a floor span should sample.
//
// Grass is why. Its tile is dirt with a green lip — right for a wall, and wrong
// from above, because drawFloorSpan indexes the tile by world XY and so drew
// that lip as a green stripe every sixteen texels across open ground. The
// pointer table means the floor loop still does one load and no branch: which
// tile a material uses is decided once, at startup, not per span.
uint8_t s_texTop[textures::TOP_N][textures::TEX_N][textures::TEX_N];
const uint8_t* s_topFor[world::B_COUNT];
static bool    s_texReady = false;

// 1 / (row - horizon), for every row offset a floor can be drawn at.
//
// This is the whole reason a textured floor is affordable. A top face is a flat
// surface at a known height, so the distance to the point under a given screen
// row is dz * PROJ / (row - horizon) — a divide, per pixel, over the largest
// area of the panel. Build did it with a table and so does this: the divides
// are done once at startup and the loop is a load and two multiplies.
//
// One span per cell and one shade per span; this table only changes what colour
// each pixel reads.
// Covers every (row - horizon) the pitch allows: the horizon reaches -213
// looking fully down, and a row can be VIEW_H - 1, so the largest offset is
// 347. Rounded up. Undersized, this clamps, and a clamped reciprocal is a
// floor whose texture stops converging at the far end.
float s_invRow[INV_ROWS];

void buildTextures() {
  if (s_texReady) return;
  s_texReady = true;
  s_invRow[0] = 0.0f;
  for (int i = 1; i < INV_ROWS; ++i) s_invRow[i] = 1.0f / (float)i;
  for (int b = 0; b < world::B_COUNT; ++b)
    for (int u = 0; u < textures::TEX_N; ++u)
      for (int v = 0; v < textures::TEX_N; ++v)
        s_tex[b][u][v] = textures::kTexel[b][u][v];
  for (int t = 0; t < textures::TOP_N; ++t)
    for (int u = 0; u < textures::TEX_N; ++u)
      for (int v = 0; v < textures::TEX_N; ++v)
        s_texTop[t][u][v] = textures::kTopTexel[t][u][v];
  for (int b = 0; b < world::B_COUNT; ++b) {
    const uint8_t t = textures::kTopOf[b];
    s_topFor[b] = (t == textures::TOP_NONE) ? &s_tex[b][0][0]
                                            : &s_texTop[t][0][0];
  }
}
// After the world ender: the bedrock is a grid, two colors of its own that
// light themselves, so the empty floor reads at any hour.
static bool s_gone = false;
constexpr int GRID_LINE = 6, GRID_FILL = 3;
static const uint8_t kGridLine[3] = { 150, 220, 240 };
static const uint8_t kGridFill[3] = {  22,  28,  40 };
static bool s_shadeBuilt = false;

void setWorldGone(bool gone) {
  buildTextures();
  if (gone == s_gone) return;
  s_gone = gone;
  s_shadeBuilt = false;        // the bedrock's colors change with it
  // A line on each tile's two near edges: one grid square a block, so the floor
  // that is left still shows how far it goes.
  for (int u = 0; u < textures::TEX_N; ++u)
    for (int v = 0; v < textures::TEX_N; ++v)
      s_tex[world::B_BEDROCK][u][v] =
          gone ? (uint8_t)((u == 0 || v == 0) ? GRID_LINE : GRID_FILL)
               : textures::kTexel[world::B_BEDROCK][u][v];
}

uint32_t s_baseRB[world::B_COUNT][TEXELS];
uint16_t s_baseG[world::B_COUNT][TEXELS];
uint32_t s_avgRB[world::B_COUNT][2];
uint16_t s_avgG[world::B_COUNT][2];
uint16_t s_matAmb[world::B_COUNT];
uint16_t s_amb256 = 256, s_night256 = 0;
uint32_t s_fogRB = 0;
uint16_t s_fogG8 = 0;
int32_t  s_rungMul = 2048;

// The hour the material colours were last built for, quantised. See shadeFor.
static int  s_shadeQuantum = -1;

uint16_t s_bg[H][2];
float    s_amb  = 1.0f;      // ambient light, for mobs
uint8_t  s_fogR, s_fogG, s_fogB;

// One background colour to RGB565 with a 2x2 ordered dither: th is the cell's
// threshold, 0..3, so four neighbouring pixels average the exact colour and a
// slow gradient shows no steps. Per row and frame, never per pixel.
static int quant(float v, int top, float o) {
  const int l = (int)(v * (float)top / 255.0f + o);
  return l < 0 ? 0 : (l > top ? top : l);
}
static uint16_t packDither(float r, float g, float b, int th) {
  const float o = ((float)th + 0.5f) * 0.25f;
  const uint16_t v = (uint16_t)((quant(r, 31, o) << 11) | (quant(g, 63, o) << 5)
                                | quant(b, 31, o));
  return (uint16_t)((v >> 8) | (v << 8));
}

static void tinted(const uint8_t* pal, bool emits, float night,
                   uint32_t& rb, uint16_t& g) {
  const uint8_t r  = emits ? pal[0] : mix(pal[0], 90, night);
  const uint8_t gg = emits ? pal[1] : mix(pal[1], 110, night);
  const uint8_t b  = emits ? pal[2] : mix(pal[2], 150, night);
  rb = ((uint32_t)r << 16) | b;
  g  = gg;
}

void shadeFor(float dl, int horizon) {
#ifdef DEV_SERIAL
  const uint32_t tShade = micros();
  struct ShadeTimer { uint32_t t; ~ShadeTimer() { g_usShade = micros() - t; } } st{tShade};
#endif
  if (dl < 0.0f) dl = 0.0f;
  if (dl > 1.0f) dl = 1.0f;

  // Sunset is a separate colour rather than a point on the night-day line,
  // because the orange has to peak in the middle and vanish at both ends:
  // it is the game's warning that the day is nearly over.
  float set = 1.0f - fabsf(dl - 0.42f) / 0.42f;
  if (set < 0.0f) set = 0.0f;
  set *= set * 0.65f;

  // Night is a colour, not an absence of one. The old night sky and ground both
  // sat within a few levels of black, so the fog they average to was black too
  // and every ramp in the table ran from almost-black to almost-black.
  const uint8_t skyR = mix(mix(16, 128, dl), 226, set);
  const uint8_t skyG = mix(mix(22, 178, dl), 116, set);
  const uint8_t skyB = mix(mix(48, 238, dl),  62, set);

  const uint8_t grdR = mix(18, 62, dl);
  const uint8_t grdG = mix(24, 96, dl);
  const uint8_t grdB = mix(34, 48, dl);

  // Everything distant converges here. Halfway between sky and ground, so the
  // horizon reads as haze in both halves of the screen.
  s_fogR = mix(skyR, grdR, 0.42f);
  s_fogG = mix(skyG, grdG, 0.42f);
  s_fogB = mix(skyB, grdB, 0.42f);
  s_fogRB = ((uint32_t)s_fogR << 16) | s_fogB;
  s_fogG8 = s_fogG;

  // The fog closes one cell before the visible distance, so the walker's last
  // cell is already the background's colour. q per 8.8 cell, in 16.16:
  // Q_FOG / (fogEnd * 256) * 65536 = Q_FOG * 256 / fogEnd.
  float fogEnd = fogDist() - 1.0f;
  if (fogEnd < 1.0f) fogEnd = 1.0f;
  s_rungMul = (int32_t)((float)(Q_FOG * 256) / fogEnd + 0.5f);

  // Exact per row in float, dithered to 565 per stored-column parity: the
  // gradient runs over 160 rows and a channel moves a few dozen levels, so
  // plain 565 drew it as a stack of bands.
  const int bgH = BG_HORIZON + (horizon - raycast::HORIZON);
  const float zr = skyR * 0.62f, zg = skyG * 0.62f, zb = skyB * 0.62f;
  static const int kTh[2][2] = { { 0, 2 }, { 3, 1 } };   // Bayer 0 2 / 3 1
  for (int y = 0; y < H; ++y) {
    // Measured from the turnover rather than from the panel edges, so shearing
    // the horizon slides the whole gradient instead of stretching it.
    const int d = y - bgH;
    float r, g, b;
    if (d < 0) {
      float t = (float)(-d) / (float)BG_HORIZON;         // 0 horizon .. 1 zenith
      if (t > 1.0f) t = 1.0f;
      r = s_fogR + (zr - s_fogR) * t;
      g = s_fogG + (zg - s_fogG) * t;
      b = s_fogB + (zb - s_fogB) * t;
    } else {
      float t = (float)d / (float)(H - BG_HORIZON);
      if (t > 1.0f) t = 1.0f;
      r = s_fogR + ((float)grdR - s_fogR) * t;
      g = s_fogG + ((float)grdG - s_fogG) * t;
      b = s_fogB + ((float)grdB - s_fogB) * t;
    }
    s_bg[y][0] = packDither(r, g, b, kTh[y & 1][0]);
    s_bg[y][1] = packDither(r, g, b, kTh[y & 1][1]);
  }

  // Night is dark but never unplayable: below about a third ambient the colours
  // stop being distinguishable from each other and the game turns into guesswork
  // rather than tension. Against a near-black fog even 0.34 is a panel you
  // cannot read, so the floor sits above it.
  s_amb = 0.42f + 0.58f * dl;
  s_amb256 = (uint16_t)(s_amb * 256.0f + 0.5f);

  // Moonlight is blue, and a flat dim version of the daylight palette is not
  // what night looks like. Pulling every base colour a little way toward a cool
  // grey-blue before the ambient multiplier is what separates "dark" from
  // "unlit".
  const float night = (1.0f - dl) * 0.30f;

  // The material colours depend on the hour alone, which takes a hundred
  // seconds to cross its range: quantised into 512 steps they are rebuilt about
  // ten times a second, far finer than the eye can follow a sunset. Sixteen
  // materials of ten colours, so even that is cheap.
  const int quantum = (int)(dl * 512.0f);
  if (quantum == s_shadeQuantum && s_shadeBuilt) return;
  s_shadeQuantum = quantum;
  s_shadeBuilt = true;
  s_night256 = (uint16_t)(night * 256.0f + 0.5f);

  for (int b = 0; b < world::B_COUNT; ++b) {
    // A block that makes its own light does not dim at night, and keeps its
    // own colour: a torch that turns moon-blue after dusk is a worse torch than
    // one that does not dim at all.
    const bool grid = s_gone && b == world::B_BEDROCK;
    const bool emits = grid || b == world::B_GLOW || world::emission((uint8_t)b) != 0;
    s_matAmb[b] = emits ? 256 : s_amb256;
    // Every colour the material's texture is made of. Entry 0 is the
    // material's own colour, so anything that reads BlockInfo directly
    // (particles, the HUD swatch) still agrees with the texture.
    for (int k = 0; k < TEXELS; ++k) {
      const uint8_t* pal = !grid           ? textures::kTexPal[b][k]
                         : k == GRID_LINE ? kGridLine
                         : k == GRID_FILL ? kGridFill
                                          : textures::kTexPal[b][k];
      tinted(pal, emits, night, s_baseRB[b][k], s_baseG[b][k]);
    }
    // The face means the far detail fades to. The grid's is its fill with a
    // line on two edges of sixteen.
    uint8_t side[3], top[3];
    const uint8_t t = textures::kTopOf[b];
    for (int c = 0; c < 3; ++c) {
      side[c] = grid ? (uint8_t)((kGridLine[c] * 31 + kGridFill[c] * 225) >> 8)
                     : textures::kTexAvg[b][c];
      top[c] = (grid || t == textures::TOP_NONE) ? side[c] : textures::kTopAvg[t][c];
    }
    tinted(side, emits, night, s_avgRB[b][0], s_avgG[b][0]);
    tinted(top,  emits, night, s_avgRB[b][1], s_avgG[b][1]);
  }
}

// Mobs are not blocks, so they shade at runtime: a handful of these per frame.
// lit is the torch light on the cell the mob is standing in. Without it a lit
// clearing would show bright ground with a still-black zombie standing on it,
// which looks like the mob failed to draw rather than like night.
uint16_t shadeMob(uint8_t r, uint8_t g, uint8_t b, int distQ8, int lit) {
  float amb = s_amb;
  if (lit > 0) {
    const float k = (lit > world::LIGHT_MAX ? world::LIGHT_MAX : lit)
                    / (float)world::LIGHT_MAX;
    amb += (1.0f - amb) * k;
  }
  const float t = (float)fogTq(qOfDist(distQ8)) / 256.0f;
  return pack(mix((uint8_t)(r * amb), s_fogR, t),
              mix((uint8_t)(g * amb), s_fogG, t),
              mix((uint8_t)(b * amb), s_fogB, t));
}

}  // namespace render

// ---- the frame-time governor's hook ------------------------------------------
//
// The policy is render/governor.h. With DW_GOVERNOR (the board by default,
// raycast.h) beginFrame calls governorTick, which feeds it the last frame's
// period from frameStats() and sets the walker's stop and the fog distance.
// Without it the stop stays where setMaxDist put it (MAX_DIST_CEIL at start)
// and the fog distance is the stop itself. Here rather than in a file of its
// own because the board builds the renderer through src/unity.cpp.
#include "governor.h"

namespace render {

// The console's draw distance command turns the override on: the governor
// then holds the stop where the command put it, and only the fog moves.
static bool s_distOverride = false;
// scene::draw marks a live world frame (play); the governor learns only from
// those (Governor::frame).
static volatile bool s_worldFrame = false;
void markWorldFrame() { s_worldFrame = true; }

#if DW_GOVERNOR
static Governor s_gov;
#endif

// Off again ("dist auto"): the stop is handed back clean, inside the range the
// automatic stop keeps, at once rather than over hundreds of frames.
void setDistOverride(bool on) {
  const bool was = s_distOverride;
  s_distOverride = on;
  if (!was || on) return;
#if DW_GOVERNOR
  s_gov.release(maxDist());
  setMaxDist(s_gov.dist);
#else
  setMaxDist(raycast::MAX_DIST_CEIL);
#endif
}
bool distOverride() { return s_distOverride; }

#if DW_GOVERNOR
void governorTick() {
  const bool world = s_worldFrame;
  s_worldFrame = false;
  if (s_distOverride) {
    s_gov.dist = maxDist();
    s_gov.clearWindow();
    s_gov.primed = false;
    if (s_gov.fog > s_gov.dist + 1.0f) s_gov.fog = s_gov.dist;   // no unfogged cut
    s_gov.step(0);   // no sample: the fog still slides toward the held stop
    return;
  }
  s_gov.frame(frameStats().periodUs, world);
  setMaxDist(s_gov.dist);
}
float fogDist() { return s_gov.fog; }
#else
void governorTick() { s_worldFrame = false; }
float fogDist() { return maxDist(); }
#endif

}  // namespace render
