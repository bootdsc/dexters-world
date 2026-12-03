// =============================================================================
//  render/particles.cpp — debris, blood and smoke
//
//  Part of the renderer; see render.h for the frame order and internal.h for
//  the state the parts share. Built as one translation unit on the board
//  (src/unity.cpp) and as separate ones on the host.
// =============================================================================
#include "internal.h"

namespace render {

// ---- particles --------------------------------------------------------------
//
// World-space points with a little physics, projected exactly the way mobs and
// the sun are, and clipped against the same per-column occlusion table. They
// are what makes a hit land and a block come apart rather than simply change.
//
// The pool has its own random number generator. It must not touch State::rng:
// that seed is what makes a run reproducible on the host, and letting cosmetics
// draw from it would mean the number of sparks on screen changed the simulation.

struct Particle {
  float    x, y, z;
  float    vx, vy, vz;
  uint16_t life, born;
  uint8_t  r, g, b;      // unshaded: the hour and the fog are applied when drawn
  uint8_t  size;
  uint8_t  gravity;      // 0 = drifts (smoke), 1 = falls (debris)
};

// Raised with the blood. A hit is eighteen particles now and a kill twenty-six,
// so at ninety-six a scrappy fight ran the pool dry and later bursts came out
// half-sized -- freeParticle() hands back nothing when it is full and the burst
// is silently smaller. Thirty-six bytes each, so this is 5.8 KB of .bss, which
// is twelve rows of frame tail; check the `tail=` and `heap=` telemetry after
// touching it, because the build report will not tell you.
constexpr int MAX_PARTICLES = 160;
static Particle s_part[MAX_PARTICLES];
static uint32_t s_prng = 0x9e3779b9u;

static inline float prand(float lo, float hi) {
  s_prng ^= s_prng << 13; s_prng ^= s_prng >> 17; s_prng ^= s_prng << 5;
  return lo + (hi - lo) * (float)(s_prng & 0xFFFFu) * (1.0f / 65535.0f);
}

static Particle* freeParticle() {
  for (int i = 0; i < MAX_PARTICLES; ++i)
    if (!s_part[i].life) return &s_part[i];
  return nullptr;      // full: the burst is simply smaller, never queued
}

void emit(const game::Spark& sp) {
  int count = 0;
  float spread = 0.0f, rise = 0.0f, ttl = 0.0f;
  uint8_t size = 1, grav = 1;
  uint8_t r = 220, g = 220, b = 220;

  switch (sp.kind) {
    case game::SP_BREAK: {
      // Shards the colour of the block that broke, so taking coal out of a
      // stone face looks different from taking the face.
      const world::BlockInfo& bi = world::info(sp.mat);
      r = bi.r; g = bi.g; b = bi.b;
      count = 12; spread = 2.6f; rise = 2.4f; ttl = 34.0f; size = 2;
      break;
    }
    case game::SP_HIT:
      // Blood, not a spark: a landed blow is the one piece of feedback the
      // player gets at range and it has to be unmistakable.
      r = 200; g = 30; b = 30;
      count = 18; spread = 2.6f; rise = 2.2f; ttl = 22.0f; size = 2;
      break;
    case game::SP_DEATH:
      // The same red, and more of it. A kill that puffed pale grey directly
      // after a spray of red read as two unrelated events rather than as the
      // last blow in a sequence. Falls now, too: blood does.
      r = 190; g = 26; b = 26;
      count = 26; spread = 2.2f; rise = 3.0f; ttl = 44.0f; size = 2;
      break;
    case game::SP_BLAST:
      r = 255; g = 168; b = 60;
      count = 22; spread = 4.2f; rise = 4.0f; ttl = 46.0f; size = 3;
      break;
    case game::SP_ARROW:
      r = 200; g = 190; b = 170;
      count = 5; spread = 1.6f; rise = 1.2f; ttl = 16.0f; size = 1;
      break;
    case game::SP_TRAIL:
      // A shop item on its way somewhere: hangs where it was left, so a
      // throw draws its own arc in the air for a moment.
      grav = 0;
      switch (sp.mat) {
        case game::TR_BEAM:
          r = 150; g = 235; b = 255;
          count = 4; spread = 0.3f; rise = 0.2f; ttl = 14.0f; size = 3;
          break;
        case game::TR_HOOK:
          r = 210; g = 200; b = 180;
          count = 2; spread = 0.2f; rise = 0.1f; ttl = 10.0f; size = 1;
          break;
        case game::TR_HOLE:
          r = 170; g = 110; b = 250;
          count = 5; spread = 0.8f; rise = 0.6f; ttl = 30.0f; size = 2;
          break;
        case game::TR_BUBBLE:   // the bubble wand: pale, slow, rising
          r = 200; g = 235; b = 255;
          count = 4; spread = 0.6f; rise = 0.9f; ttl = 26.0f; size = 2;
          break;
        case game::TR_BALL:     // the ball cannon and bouncy juice: bright
          r = 255; g = 120; b = 190;
          count = 5; spread = 1.0f; rise = 1.0f; ttl = 18.0f; size = 2;
          break;
        case game::TR_SPARKLE:  // juices, waystones, the map mark
          r = 255; g = 245; b = 170;
          count = 6; spread = 0.9f; rise = 1.1f; ttl = 24.0f; size = 1;
          break;
        default:   // TR_FIRE
          r = 255; g = 150; b = 50;
          count = 4; spread = 0.5f; rise = 0.8f; ttl = 22.0f; size = 2;
          break;
      }
      break;
    default: return;
  }
  if (sp.mag < 255) count = count * (int)sp.mag / 255;

  for (int i = 0; i < count; ++i) {
    Particle* p = freeParticle();
    if (!p) return;
    p->x = sp.x + prand(-0.12f, 0.12f);
    p->y = sp.y + prand(-0.12f, 0.12f);
    p->z = sp.z + prand(-0.10f, 0.10f);
    p->vx = prand(-spread, spread) / 60.0f;
    p->vy = prand(-spread, spread) / 60.0f;
    p->vz = prand(rise * 0.25f, rise) / 60.0f;
    p->life = p->born = (uint16_t)(ttl + prand(0.0f, ttl * 0.5f));
    p->size = size;
    p->gravity = grav;
    // Each one a little different, or a burst reads as one flat blob.
    const float k = prand(0.72f, 1.15f);
    const int cr = (int)(r * k), cg = (int)(g * k), cb = (int)(b * k);
    p->r = (uint8_t)(cr > 255 ? 255 : cr);
    p->g = (uint8_t)(cg > 255 ? 255 : cg);
    p->b = (uint8_t)(cb > 255 ? 255 : cb);
  }
}

void clearParticles() {
  for (int i = 0; i < MAX_PARTICLES; ++i) s_part[i].life = 0;
}

int liveParticles() {
  int n = 0;
  for (int i = 0; i < MAX_PARTICLES; ++i) n += s_part[i].life ? 1 : 0;
  return n;
}

void stepParticles() {
  for (int i = 0; i < MAX_PARTICLES; ++i) {
    Particle& p = s_part[i];
    if (!p.life) continue;
    --p.life;
    p.x = world::wrapPX(p.x + p.vx); p.y = world::wrapPY(p.y + p.vy); p.z += p.vz;
    if (p.gravity) {
      p.vz -= 0.0055f;
      // Settles on whatever it lands on rather than falling through the world.
      const float floorZ = (float)world::height((int)p.x, (int)p.y);
      if (p.z <= floorZ) { p.z = floorZ; p.vz = 0.0f; p.vx *= 0.6f; p.vy *= 0.6f; }
    } else {
      p.vz *= 0.97f;                       // smoke slows and hangs
      p.vx *= 0.97f; p.vy *= 0.97f;
    }
  }
}

void drawParticles(const raycast::Camera& cam) {
  const float det = cam.planeX * cam.dy - cam.dx * cam.planeY;
  if (fabsf(det) < 1e-6f) return;
  const float invDet = 1.0f / det;
  uint16_t* base = raw();

  for (int i = 0; i < MAX_PARTICLES; ++i) {
    const Particle& p = s_part[i];
    if (!p.life) continue;

    const float spx = world::deltaX(cam.px, p.x), spy = world::deltaY(cam.py, p.y);
    const float tx = invDet * (cam.dy * spx - cam.dx * spy);
    const float ty = invDet * (-cam.planeY * spx + cam.planeX * spy);
    if (ty < 0.20f) continue;
    const float invD = (float)raycast::PROJ / ty;

    const int cx = (int)((float)W * 0.5f * (1.0f + tx / ty));
    const int cy = (int)((float)cam.horizon + (cam.z - p.z) * invD);

    const int bucket = raycast::zbucketOf(ty);

    int sz = (int)((float)p.size * invD * 0.014f);
    if (sz < 1) sz = 1;
    if (sz > 4 * S) sz = 4 * S;

    // Shaded like everything else in the world. Emitting a packed colour meant
    // a shower of debris stayed at full daylight brightness after dark and read
    // as sparks of light rather than as pieces of the block it came off.
    int band = distQ8Of(ty);   // 8.8 cells, for shadeMob
    if (band < 0) band = 0;
    const uint16_t col = shadeMob(p.r, p.g, p.b, band,
                                  (int)world::light((int)p.x, (int)p.y));

    const int x0 = cx - sz / 2, x1 = x0 + sz;
    const int y0 = cy - sz / 2, y1 = y0 + sz;
    // A spark one row tall covers its whole row pair on the interlaced board,
    // so both fields draw it at the same panel rows and it neither flickers
    // nor goes missing when its row is not in the field being drawn.
    int ry0 = y0, ry1 = y1;
    if (YSHIFT && ry1 - ry0 < RSTEP) { ry0 &= ~YSHIFT; ry1 = ry0 + RSTEP; }
    // Every stored column the particle covers, so a one-pixel spark is not
    // lost between two stored columns; this field's rows only.
    const int c0 = colOf(x0 < 0 ? 0 : x0), c1 = colOf((x1 > W ? W : x1) - 1);
    for (int c = c0; c <= c1; ++c) {
      // The same clip mobs use: the ground cut, then the slab band. Not the
      // one skyDisc uses — that ignores slabs, and particles would show through
      // a bridge deck.
      const int lim = (int)s_limit[c][bucket];
      const int cut = ry1 > lim ? lim : ry1;
      const int hi = (int)s_slabHi[c][bucket];
      const int lo = (int)s_slabLo[c][bucket];
      for (int y = fieldStart(ry0 < 0 ? 0 : ry0); y < cut; y += RSTEP) {
        if (y >= H) break;
        if (hi < lo && y >= hi && y < lo) continue;
        base[(y >> YSHIFT) * FB_W + c] = col;
      }
    }
  }
}

}  // namespace render
