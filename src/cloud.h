// =============================================================================
//  cloud.h -- the cloud kingdom: a gate course in the sky, flown on the
//  saddled chicken, seen from the side.
//
//  He reaches it by flying the chicken up over the lake (game_ride.inl). The
//  chicken flies itself up to gate 1; going through gate 1 starts the round.
//  From there one key flaps: each press lifts it, and it sinks between
//  presses. Every gate flown through is a point. Touch a gate's cloud or the
//  cloud floor and the round is over.
//
//  Its own little game with nothing of the block world in it, like fight.h:
//  the rules are here, the picture is cloud_view.inl.
// =============================================================================
#pragma once

#include <stdint.h>

namespace cloud {

constexpr int   VW = 480, VH = 320;     // the canvas it is laid out on
constexpr int   TOP_Y = 34, FLOOR_Y = 290;
constexpr int   BIRD_X = 120;           // the chicken's place across the screen
constexpr int   BIRD_HW = 12, BIRD_HH = 9;   // half its box
constexpr int   GATE_W = 44;
constexpr int   GATE_FIRST = 420, GATE_STEP = 176;

enum Phase : uint8_t { PH_READY, PH_FLY, PH_OVER };
enum Event : uint32_t { CE_FLAP = 1, CE_GATE = 2, CE_CRASH = 4, CE_START = 8 };

struct Input { bool flap = false; };

struct State {
  uint8_t  phase = PH_READY;
  uint16_t phaseT = 0;      // ticks in this phase
  float    y = 150.0f, vy = 0.0f;
  float    dist = 0.0f;     // how far the course has scrolled, in pixels
  uint16_t score = 0;       // gates flown through, gate 1 included
  uint16_t next = 0;        // the gate ahead
  uint8_t  wing = 0;        // ticks left of the wing's down stroke
  bool     flapHeld = false;
  uint32_t seed = 1;
  uint32_t t = 0;
};

void begin(State& s, uint32_t seed);
uint32_t tick(State& s, const Input& in);

// Gate i of this course: its left edge along the course, the middle of its
// gap, and the gap's height.
int gateX(int i);
int gateGapH(int i);
int gateGapY(const State& s, int i);

}  // namespace cloud
