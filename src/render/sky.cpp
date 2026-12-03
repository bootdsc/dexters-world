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
static void skyDisc(const raycast::Camera& cam, float bearing, float elev,
                    int r, uint16_t col) {
  // Bearing into camera space, using the same transform the billboards use —
  // a direction is just a point one unit away, and reusing the proven formula
  // means the sun cannot drift out of step with everything else in the frame.
  const float det = cam.planeX * cam.dy - cam.dx * cam.planeY;
  if (fabsf(det) < 1e-6f) return;
  const float invDet = 1.0f / det;
  const float dirX = cosf(bearing), dirY = sinf(bearing);
  const float tx = invDet * (cam.dy * dirX - cam.dx * dirY);
  const float ty = invDet * (-cam.planeY * dirX + cam.planeX * dirY);
  if (ty < 0.20f) return;                           // behind the camera
  const int cx = (int)((float)W * 0.5f * (1.0f + tx / ty));

  // Elevation is mapped into the band of sky the fixed tilt actually leaves on
  // screen, which is only the rows above the horizon: a third of the panel's
  // 320 rows at elevation 1, so the sun climbs well clear of the hills.
  const int cy = (int)cam.horizon - 4 * S - (int)(elev * (float)(H / 3));

  // A star (r 0) is 2 x 2 logical pixels, not one: a single logical row is in
  // only one of the board's two fields, and twinkled at the field rate.
  const int r2 = r * r;
  const int ry0 = r ? cy - r : cy, ry1 = r ? cy + r : cy + 1;
  const int rx0 = r ? cx - r : (cx & ~1), rx1 = r ? cx + r : (cx & ~1) + 1;
  for (int y = fieldStart(ry0); y <= ry1; y += RSTEP) {
    if (y < 0 || y >= H) continue;
    for (int x = rx0; x <= rx1; ++x) {
      if (x < 0 || x >= W) continue;
      const int dx = x - cx, dy = y - cy;
      if (r && dx * dx + dy * dy > r2) continue;
      // Only where the world left sky. Against EVERYTHING, at the farthest
      // bucket, because a sky object is further away than anything that could
      // stand in front of it.
      //
      // limit[] is deliberately ground-only — a mob standing under a bridge is
      // plainly visible and must not be clipped by the deck over its head — so
      // clipping the sun against limit[] alone let it shine straight through
      // every bridge, roof and tree crown on the map. The slab band is the
      // other half of the column, and a sky object has to answer to both.
      const int c = colOf(x);
      if (y >= (int)s_limit[c][raycast::ZBUCKETS - 1]) continue;
      const int shi = (int)s_slabHi[c][raycast::ZBUCKETS - 1];
      const int slo = (int)s_slabLo[c][raycast::ZBUCKETS - 1];
      if (shi < slo && y >= shi && y < slo) continue;
      // And only where the pixel is still the sky the world pass left: the
      // last bucket starts at 25.7 cells, so terrain between there and a
      // 28-cell stop was not in it, and the sun showed in front of far hills.
      if (rowAt(y)[c] != s_bg[y][c & 1]) continue;
      rowAt(y)[c] = col;
    }
  }
}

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

  if (dl > 0.05f) {
    skyDisc(cam, BEARING, elev, 7 * S, pack(255, 244, 200));
  } else {
    // The moon first: stars draw only on bare sky, so they skip its pixels
    // and it sits in front of them. Bearings come from a hash so the field is
    // fixed to the world and turns with the player.
    skyDisc(cam, BEARING, 0.45f, 6 * S, pack(226, 232, 244));
    for (int i = 0; i < 40; ++i) {
      uint32_t h = (uint32_t)(i * 2654435761u);
      h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
      const float b = (float)(h & 1023u) * (6.2832f / 1024.0f);
      const float e = 0.08f + (float)((h >> 10) & 255u) * (0.62f / 255.0f);
      const int bright = 150 + (int)((h >> 18) & 63u);
      skyDisc(cam, b, e, 0, pack(bright, bright, bright + 20 > 255 ? 255 : bright + 20));
    }
  }
}

}  // namespace render
