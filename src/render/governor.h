// =============================================================================
//  render/governor.h — the frame-time governor's policy
//
//  Holds the frame period near 50 ms (20 fps average) and under 66.7 ms
//  (15 fps) on the board by moving the walker's far stop, which is most of
//  the frame's cost. The owner's call (2026-12-02): a longer view is worth
//  some frame rate, down to that floor.
//
//    - the mean of the last 8 periods above 50 ms: the stop drops 1 cell,
//      not below FLOOR, and the window starts again (8 new frames before the
//      next drop);
//    - 3 periods in a row above 62.5 ms (a heavy scene turned into view): it
//      drops 2 cells at once and the fog closes to one cell past the new stop
//      (fog closing in shows no cut edge);
//    - 16 periods in a row under 45 ms: it rises half a cell, not above CEIL;
//    - otherwise the visible fog distance moves toward the stop by at most a
//      quarter cell a frame, so nothing pops. The fog shuts one cell short of
//      the fog distance (shade.cpp), so after a 1-cell drop the first frame's
//      quarter-cell move already has the haze shut before the walker stops.
//
//  Pure arithmetic on the periods it is given, so a host test drives it with a
//  fake clock (test_render test_governor_policy). governor.cpp applies it once
//  a frame on builds with DW_GOVERNOR (the board by default).
// =============================================================================
#pragma once

#include <stdint.h>

#include "../raycast.h"

namespace render {

struct Governor {
  static constexpr float    FLOOR    = 10.0f;
  static constexpr float    CEIL     = raycast::MAX_DIST_CEIL;
  static constexpr float    START    = raycast::MAX_DIST;
  static constexpr uint32_t SLOW_US  = 50000;   // mean over SLOW_N above this: drop
  static constexpr uint32_t FAST_US  = 45000;   // FAST_N in a row under this: rise
  static constexpr uint32_t HARD_US  = 62500;   // HARD_N in a row above this: drop hard
  static constexpr int      SLOW_N   = 8;
  static constexpr int      FAST_N   = 16;
  static constexpr int      HARD_N   = 3;
  static constexpr float    DROP     = 1.0f;
  static constexpr float    HARD_DROP = 2.0f;
  static constexpr float    RISE     = 0.5f;
  static constexpr float    FOG_STEP = 0.25f;

  float    dist = START;          // the walker's stop
  float    fog  = START;          // the visible fog distance
  uint32_t win[SLOW_N] = {};
  uint32_t sum = 0;
  int      n = 0, at = 0;         // samples in the window, next slot
  int      fastRun = 0;
  int      hardRun = 0;

  // One frame. periodUs 0 is "no period yet" (the first frame) and is skipped.
  void step(uint32_t periodUs) {
    if (periodUs) {
      if (n == SLOW_N) sum -= win[at];
      else ++n;
      win[at] = periodUs;
      sum += periodUs;
      at = (at + 1) % SLOW_N;
      fastRun = periodUs < FAST_US ? fastRun + 1 : 0;
      hardRun = periodUs > HARD_US ? hardRun + 1 : 0;
      if (hardRun >= HARD_N) {
        dist = dist - HARD_DROP < FLOOR ? FLOOR : dist - HARD_DROP;
        clearWindow();
        if (fog > dist + 1.0f) fog = dist + 1.0f;
      } else if (n == SLOW_N && sum > SLOW_US * SLOW_N) {
        dist = dist - DROP < FLOOR ? FLOOR : dist - DROP;
        n = 0; at = 0; sum = 0; fastRun = 0;
      } else if (fastRun >= FAST_N) {
        dist = dist + RISE > CEIL ? CEIL : dist + RISE;
        fastRun = 0;
      }
    }
    if (fog < dist) fog = fog + FOG_STEP > dist ? dist : fog + FOG_STEP;
    else if (fog > dist) fog = fog - FOG_STEP < dist ? dist : fog - FOG_STEP;
  }

  // One frame of the app. world: the frame just measured drew the live world
  // (play). A period is learned only when it and the frame before it both did,
  // so loading gaps, menus, cards and the frame that spans a screen change
  // never reach the window: the stop holds and the fog still settles.
  bool primed = false;
  void frame(uint32_t periodUs, bool world) {
    const bool use = world && primed;
    primed = world;
    if (!use) {
      clearWindow();
      step(0);
      return;
    }
    step(periodUs);
  }

  // Taking the stop back from a held value (the console's dist N, then auto):
  // clamped into FLOOR..CEIL at once, the window cleared, and fog that would
  // sit more than a cell past the new stop closed in at once (fog closing in
  // shows no cut edge; an unfogged cut does).
  void release(float held) {
    dist = held < FLOOR ? FLOOR : held > CEIL ? CEIL : held;
    clearWindow();
    if (fog > dist + 1.0f) fog = dist;
  }

  void clearWindow() { n = 0; at = 0; sum = 0; fastRun = 0; hardRun = 0; }
};

}  // namespace render
