// =============================================================================
//  render/governor.h — the frame-time governor's policy
//
//  Holds the frame period near 50 ms (20 fps average) and under 66.7 ms
//  (15 fps) on the board by moving the walker's far stop, which is most of
//  the frame's cost. The owner's call (2026-12-02): a longer view is worth
//  some frame rate, down to that floor.
//
//  It decides once per window of WIN_N play frames, on the window's mean:
//    - mean above 51.5 ms: the stop drops 1 cell, and 1 more for every 5 ms
//      further over, not below FLOOR; the fog closes to one cell past the new
//      stop;
//    - mean under 48.5 ms: it rises half a cell (1 cell under 43.5 ms), not
//      above CEIL;
//    - in between it holds;
//  and every window starts fresh, so the next decision sees only frames drawn
//  at the stop the last one chose.
//    - 3 periods in a row above 60 ms (a heavy scene turned into view) drop
//      2 cells at once without waiting for the window. Settled near 50 ms with
//      3 ms of noise no frame reaches 60, so this fires on scene changes only.
//  The visible fog distance follows the stop by at most a quarter cell a
//  frame, so nothing pops. The fog shuts one cell short of the fog distance
//  (shade.cpp), so a drop that leaves the fog within a cell of the new stop
//  has the haze shut before the walker stops.
//
//  Version 2 (_retired/2026-12-02-governor-v2) rose only after 16 frames in a
//  row under 45 ms. The board's periods carry about 3 ms of noise each way,
//  so near 42 ms one slow frame in sixteen reset the count: it settled near
//  22 fps and climbed slowly. The mean of 12 periods spreads about a third as
//  far (sd near 0.5 ms), so a band of 3 ms around 50 ms holds it still.
//
//  Pure arithmetic on the periods it is given, so a host test drives it with a
//  fake clock and a simulated board (test_render test_governor_policy and
//  test_governor_on_a_simulated_board). shade.cpp applies it once a frame on
//  builds with DW_GOVERNOR (the board by default).
// =============================================================================
#pragma once

#include <stdint.h>

#include "../raycast.h"

namespace render {

struct Governor {
  static constexpr float    FLOOR     = 10.0f;
  static constexpr float    CEIL      = raycast::MAX_DIST_CEIL;
  static constexpr float    START     = raycast::MAX_DIST;
  static constexpr int      WIN_N     = 12;      // frames a decision, about 0.6 s
  static constexpr uint32_t HIGH_US   = 51500;   // window mean above this: drop
  static constexpr uint32_t LOW_US    = 48500;   // window mean under this: rise
  static constexpr uint32_t FAR_US    = 5000;    // each this much over HIGH_US: a cell more;
                                                 // this much under LOW_US: a double rise
  static constexpr uint32_t HARD_US   = 60000;   // HARD_N in a row above this: drop hard
  static constexpr int      HARD_N    = 3;
  static constexpr float    DROP      = 1.0f;
  static constexpr uint32_t MAX_DROPS = 3;       // a window drops at most 3 DROPs: one
                                                 // stalled frame (a save) is not a scene
  static constexpr float    HARD_DROP = 2.0f;
  static constexpr float    RISE      = 0.5f;
  static constexpr float    FOG_STEP  = 0.25f;

  float    dist = START;          // the walker's stop
  float    fog  = START;          // the visible fog distance
  uint32_t sum = 0;               // periods in the window so far, summed
  int      n = 0;                 // samples in the window
  int      hardRun = 0;

  // One frame. periodUs 0 is "no period yet" (the first frame) and is skipped.
  void step(uint32_t periodUs) {
    if (periodUs) {
      hardRun = periodUs > HARD_US ? hardRun + 1 : 0;
      if (hardRun >= HARD_N) {
        lower(HARD_DROP);
      } else {
        sum += periodUs;
        if (++n == WIN_N) {
          const uint32_t mean = sum / WIN_N;
          n = 0; sum = 0;
          if (mean > HIGH_US) {
            const uint32_t over = 1 + (mean - HIGH_US) / FAR_US;
            lower(DROP * (float)(over > MAX_DROPS ? MAX_DROPS : over));
          } else if (mean < LOW_US) {
            raise(mean < LOW_US - FAR_US ? 2.0f * RISE : RISE);
          }
        }
      }
    }
    if (fog < dist) fog = fog + FOG_STEP > dist ? dist : fog + FOG_STEP;
    else if (fog > dist) fog = fog - FOG_STEP < dist ? dist : fog - FOG_STEP;
  }

  void lower(float by) {
    dist = dist - by < FLOOR ? FLOOR : dist - by;
    clearWindow();
    if (fog > dist + 1.0f) fog = dist + 1.0f;
  }
  void raise(float by) {
    dist = dist + by > CEIL ? CEIL : dist + by;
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

  void clearWindow() { n = 0; sum = 0; hardRun = 0; }
};

}  // namespace render
