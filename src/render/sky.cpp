// =============================================================================
//  render/sky.cpp — sun, moon and stars
//
//  Part of the renderer; see render.h for the frame order and internal.h for
//  the state the parts share. Built as one translation unit on the board
//  (src/unity.cpp) and as separate ones on the host.
// =============================================================================
#include "internal.h"

namespace render {

// ---- sky --------------------------------------------------------------------

// Sky objects are world-locked, not screen-locked: they sit at a fixed compass
// bearing and slide across the panel as the player turns. A sun painted at a
// fixed screen position would turn with the camera and read as a smudge on the
// lens rather than as something out in the world.
//
// They are clipped against the final occlusion limit rather than drawn before
// the terrain, because the background is filled per column and there is no
// single "sky pass" to draw underneath.
// Where a direction lands on screen: false when it is behind the camera.
static bool skyAt(const raycast::Camera& cam, float dirX, float dirY, float slope,
                  int& cx, int& cy) {
  // Bearing into camera space, using the same transform the billboards use —
  // a direction is just a point one unit away, and reusing the proven formula
  // means the sun cannot drift out of step with everything else in the frame.
  const float det = cam.planeX * cam.dy - cam.dx * cam.planeY;
  if (fabsf(det) < 1e-6f) return false;
  const float invDet = 1.0f / det;
  const float tx = invDet * (cam.dy * dirX - cam.dx * dirY);
  const float ty = invDet * (-cam.planeY * dirX + cam.planeX * dirY);
  if (ty < 0.20f) return false;                     // behind the camera
  cx = (int)((float)W * 0.5f * (1.0f + tx / ty));
  // Slope is rise over run, the same measure the pitch shear uses: a row's
  // slope is (horizon - row) / PROJ, so an object keeps its place in the sky
  // as the player looks up and down. Four rows of lift clear the hills.
  cy = (int)cam.horizon - 4 * S - (int)(slope * raycast::PROJ);
  return true;
}

// Paints one pixel of a sky object, but only where the world left sky.
static inline void skyPut(int x, int y, uint16_t col) {
  if (x < 0 || x >= W || y < 0 || y >= H) return;
  // Against EVERYTHING, at the farthest bucket, because a sky object is
  // further away than anything that could stand in front of it.
  //
  // limit[] is deliberately ground-only — a mob standing under a bridge is
  // plainly visible and must not be clipped by the deck over its head — so
  // clipping the sun against limit[] alone let it shine straight through
  // every bridge, roof and tree crown on the map. The slab band is the
  // other half of the column, and a sky object has to answer to both.
  const int c = colOf(x);
  if (y >= (int)s_limit[c][raycast::ZBUCKETS - 1]) return;
  const int shi = (int)s_slabHi[c][raycast::ZBUCKETS - 1];
  const int slo = (int)s_slabLo[c][raycast::ZBUCKETS - 1];
  if (shi < slo && y >= shi && y < slo) return;
  // And only where the pixel is still the sky the world pass left: the
  // last bucket starts at 25.7 cells, so terrain between there and a
  // 28-cell stop was not in it, and the sun showed in front of far hills.
  if (rowAt(y)[c] != s_bg[y][c & 1]) return;
  rowAt(y)[c] = col;
}

// Sky objects are world-locked, not screen-locked: they sit at a fixed compass
// bearing and slide across the panel as the player turns. A sun painted at a
// fixed screen position would turn with the camera and read as a smudge on the
// lens rather than as something out in the world.
//
// They are clipped against the final occlusion limit rather than drawn before
// the terrain, because the background is filled per column and there is no
// single "sky pass" to draw underneath.
static void skyDisc(const raycast::Camera& cam, float dirX, float dirY, float slope,
                    int r, uint16_t col) {
  int cx, cy;
  if (!skyAt(cam, dirX, dirY, slope, cx, cy)) return;
  // A star (r 0) is 2 x 2 logical pixels, not one: a single logical row is in
  // only one of the board's two fields, and twinkled at the field rate.
  const int r2 = r * r;
  const int ry0 = r ? cy - r : cy, ry1 = r ? cy + r : cy + 1;
  const int rx0 = r ? cx - r : (cx & ~1), rx1 = r ? cx + r : (cx & ~1) + 1;
  for (int y = fieldStart(ry0); y <= ry1; y += RSTEP) {
    if (y < 0 || y >= H) continue;
    for (int x = rx0; x <= rx1; ++x) {
      const int dx = x - cx, dy = y - cy;
      if (r && dx * dx + dy * dy > r2) continue;
      skyPut(x, y, col);
    }
  }
}

// A flat block cloud: a slab of hashed rectangles, blocky like the world.
// Width is in screen pixels, which is right for something at infinity: its
// angle does not change as the player walks.
static void skyCloud(const raycast::Camera& cam, float dirX, float dirY, float slope,
                     uint32_t h, uint16_t lit, uint16_t shade) {
  int cx, cy;
  if (!skyAt(cam, dirX, dirY, slope, cx, cy)) return;
  const int B = 8 * S;                        // one cloud block
  const int n = 3 + (int)(h % 4u);            // blocks across the body
  const int x0 = cx - (n * B) / 2;
  if (x0 + n * B + 2 * B < 0 || x0 - 2 * B >= W) return;
  // Body: one row of n blocks, a top row over the middle part, and the
  // underside a step darker so it reads as a lump, not a sticker.
  const int top0 = 1 + (int)((h >> 4) % (uint32_t)(n - 1 > 1 ? n - 1 : 1));
  const int topN = 1 + (int)((h >> 8) % 2u);
  struct R { int x0, x1, y0, y1; uint16_t c; };
  const R rs[3] = {
    { x0 - B / 2,          x0 + n * B + B / 2, cy - B / 2, cy + B / 2, lit },
    { x0 + top0 * B - B,   x0 + (top0 + topN) * B, cy - B - B / 2, cy - B / 2, lit },
    { x0,                  x0 + n * B,         cy + B / 2, cy + B,     shade },
  };
  for (const R& r : rs)
    for (int y = fieldStart(r.y0); y < r.y1; y += RSTEP)
      for (int x = r.x0; x < r.x1; ++x) skyPut(x, y, r.c);
}

static inline uint32_t skyHash(uint32_t i) {
  uint32_t h = i * 2654435761u;
  h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
  return h;
}

// A hashed compass direction without trig: a point in the square, kept only
// when it is near the unit ring, then scaled onto it. Hundreds of stars a
// frame on the board cost one square root each this way.
static bool skyDir(uint32_t h, float& x, float& y) {
  x = (float)(int)(h & 1023u) - 511.5f;
  y = (float)(int)((h >> 10) & 1023u) - 511.5f;
  const float d2 = x * x + y * y;
  if (d2 < 120.0f * 120.0f || d2 > 511.0f * 511.0f) return false;
  const float k = 1.0f / sqrtf(d2);
  x *= k; y *= k;
  return true;
}

// The sky the rest pose shows reaches a slope of about 0.3; looking straight
// up as far as the shear allows shows up to 2.25.
constexpr float SKY_LOW = 0.30f, SKY_TOP = 2.25f;

void drawSky(const raycast::Camera& cam, float dl) {
#ifdef DEV_SERIAL
  const uint32_t t0 = micros();
  struct Timer { uint32_t t; ~Timer() { g_usSky = micros() - t; } } timer{t0};
#endif
  // One arc for both: the sun climbs through the day, the moon takes the same
  // path at night. Bearing is fixed so they are a usable compass.
  constexpr float BEARING = 0.9f;
  const float arc = dl > 0.0f ? dl : 0.0f;
  const float elev = 0.20f + 0.55f * arc;
  // Sun and moon climb a third of the panel above the resting horizon.
  const float bodyK = (float)(H / 3) / raycast::PROJ;
  const float bx = cosf(BEARING), by = sinf(BEARING);

  if (dl > 0.05f) {
    skyDisc(cam, bx, by, elev * bodyK, 7 * S, pack(255, 244, 200));
    // A few clouds, at hashed bearings, so the field is fixed to the world.
    // Grayer at dawn and dusk, when the sky behind them is dim too.
    const float k = dl > 1.0f ? 1.0f : dl;
    const int lv = 150 + (int)(105.0f * k), sv = 120 + (int)(95.0f * k);
    const uint16_t lit = pack(lv, lv, lv > 250 ? 255 : lv + 5);
    const uint16_t shade = pack(sv, sv, sv + 12);
    // Half low enough to show at rest, half overhead for looking up. The
    // bearings are spread evenly with a hashed wobble so none bunch up.
    constexpr int CLOUDS = 22;
    for (int i = 0; i < CLOUDS; ++i) {
      const uint32_t h = skyHash(0x51u + (uint32_t)i);
      const float b = ((float)i + (float)(h & 255u) * (0.7f / 255.0f)) *
                      (6.2832f / (float)CLOUDS);
      const float u = (float)((h >> 12) & 255u) * (1.0f / 255.0f);
      const float sl = (i & 1) ? 0.12f + u * (SKY_LOW - 0.16f)
                               : 0.45f + u * (SKY_TOP - 0.75f);
      skyCloud(cam, cosf(b), sinf(b), sl, h >> 16, lit, shade);
    }
  } else {
    // The moon first: stars draw only on bare sky, so they skip its pixels
    // and it sits in front of them. Bearings come from a hash so the field is
    // fixed to the world and turns with the player. One in eight is a bigger,
    // brighter one.
    skyDisc(cam, bx, by, 0.45f * bodyK, 6 * S, pack(226, 232, 244));
    // A third of the stars in the band the rest pose shows, the rest spread up
    // to the top of the look-up range, so the sky is full either way.
    for (int i = 0; i < 720; ++i) {
      const uint32_t h = skyHash((uint32_t)i);
      float dx, dy;
      if (!skyDir(h, dx, dy)) continue;
      const float u = (float)((h >> 20) & 255u) * (1.0f / 255.0f);
      const float sl = (i % 3 == 0) ? 0.01f + u * SKY_LOW : SKY_LOW + u * (SKY_TOP - SKY_LOW);
      const uint32_t g = skyHash(h ^ 0x9E37u);
      const bool big = (g & 7u) == 0;
      const int bright = big ? 255 : 170 + (int)((g >> 3) & 63u);
      const int blue = bright + 20 > 255 ? 255 : bright + 20;
      skyDisc(cam, dx, dy, sl, big ? S : 0, pack(bright - (big ? 10 : 0), bright, blue));
    }
  }
}

}  // namespace render
