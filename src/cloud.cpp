// The cloud kingdom's rules. See cloud.h.
#include "cloud.h"

#include <math.h>

namespace cloud {

constexpr float GRAV = 0.16f;       // pixels a tick, a tick
constexpr float FLAP_V = -3.3f;
constexpr float FALL_MAX = 4.5f;
constexpr float SPEED0 = 1.6f, SPEED_UP = 0.03f, SPEED_MAX = 2.6f;

static uint32_t hash(uint32_t a, uint32_t b) {
  uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu;
  h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12;
  return h;
}

int gateX(int i) { return GATE_FIRST + i * GATE_STEP; }

int gateGapH(int i) {
  if (i <= 0) return 150;
  const int h = 118 - i * 2;
  return h < 86 ? 86 : h;
}

int gateGapY(const State& s, int i) {
  if (i <= 0) return 150;
  const int h = gateGapH(i);
  const int lo = TOP_Y + 18 + h / 2, hi = FLOOR_Y - 18 - h / 2;
  return lo + (int)(hash(s.seed, (uint32_t)i) % (uint32_t)(hi - lo + 1));
}

void begin(State& s, uint32_t seed) {
  s = State{};
  s.seed = seed ? seed : 1u;
}

uint32_t tick(State& s, const Input& in) {
  uint32_t ev = 0;
  ++s.t;
  if (s.phaseT < 60000) ++s.phaseT;
  if (s.wing) --s.wing;
  const bool edge = in.flap && !s.flapHeld;
  s.flapHeld = in.flap;

  if (s.phase == PH_OVER) {
    // It tumbles down to the cloud floor and lies there.
    s.vy += GRAV;
    s.y += s.vy;
    if (s.y > (float)(FLOOR_Y - BIRD_HH)) { s.y = (float)(FLOOR_Y - BIRD_HH); s.vy = 0.0f; }
    return ev;
  }

  float speed = SPEED0;
  if (s.phase == PH_FLY) {
    speed += (float)s.score * SPEED_UP;
    if (speed > SPEED_MAX) speed = SPEED_MAX;
  }
  s.dist += speed;

  if (s.phase == PH_READY) {
    // It flies itself, level, at gate 1's height.
    s.y += (150.0f - s.y) * 0.05f + 0.5f * sinf((float)s.t * 0.12f);
    s.vy = 0.0f;
    if (edge) s.wing = 10;
  } else {
    if (edge) { s.vy = FLAP_V; s.wing = 10; ev |= CE_FLAP; }
    s.vy += GRAV;
    if (s.vy > FALL_MAX) s.vy = FALL_MAX;
    s.y += s.vy;
    if (s.y < (float)(TOP_Y + BIRD_HH)) { s.y = (float)(TOP_Y + BIRD_HH); s.vy = 0.0f; }
  }

  bool crash = s.phase == PH_FLY && s.y > (float)(FLOOR_Y - BIRD_HH);
  // The gate ahead.
  const float gx = (float)gateX(s.next) - s.dist;        // its left edge on screen
  if (gx + (float)GATE_W < (float)(BIRD_X - BIRD_HW)) {
    ++s.next;
    ++s.score;
    ev |= CE_GATE;
    if (s.phase == PH_READY) { s.phase = PH_FLY; s.phaseT = 0; s.vy = -2.0f; ev |= CE_START; }
  } else if (s.phase == PH_FLY && gx < (float)(BIRD_X + BIRD_HW)) {
    const int gy = gateGapY(s, s.next), gh = gateGapH(s.next);
    if (s.y - (float)BIRD_HH < (float)(gy - gh / 2) || s.y + (float)BIRD_HH > (float)(gy + gh / 2))
      crash = true;
  }
  if (crash) {
    s.phase = PH_OVER;
    s.phaseT = 0;
    s.vy = -2.0f;
    ev |= CE_CRASH;
  }
  return ev;
}

}  // namespace cloud
