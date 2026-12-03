// =============================================================================
//  game_keepwalk.inl -- the console's "keepwalk": he walks straight on by
//  himself at walk speed. Included from game.cpp after game_window.inl.
//
//  A single block is stepped up (and jumped, so a step on a slope is taken
//  cleanly). A wall it cannot climb turns it 90 degrees to the right, up to
//  three times; as soon as the way along the heading it was started on is open
//  again it turns back to it. Any movement key of his stops it.
// =============================================================================

constexpr float KW_PROBE  = 0.8f;    // cells ahead the next step is judged at
constexpr float KW_RETURN = 1.0f;    // ...and how far the old heading must be open
constexpr int   KW_STALL  = TICK_HZ / 2;   // half a second of no headway is a wall

static float kwHeading(const State& s) {
  return s.kwBase + (float)s.kwTurns * 1.57079633f;
}

// Can his body go d cells along this heading? The centre line and both of his
// sides, so a corner the body would catch on is not called open.
static bool kwOpen(const State& s, float angle, float d) {
  const float c = cosf(angle), sn = sinf(angle);
  const float side = PLAYER_RADIUS + 0.02f;
  for (int k = -1; k <= 1; ++k) {
    const int x = (int)floorf(s.cam.px + c * d - sn * side * (float)k);
    const int y = (int)floorf(s.cam.py + sn * d + c * side * (float)k);
    if (world::isBedrock(x, y)) return false;
    if (!world::canEnter((int)s.feetZ, x, y)) return false;
  }
  return true;
}

void keepWalkStart(State& s) {
  s.keepWalk = true;
  s.kwTurns = 0;
  s.kwStall = 0;
  s.kwBase = s.angle;
  s.kwTicks = 0;
  s.kwCells = 0;
  s.kwDist = 0.0f;
  s.kwDX = s.kwDY = 0.0f;
  s.kwLaps = 0;
}

void keepWalkStop(State& s) {
  if (!s.keepWalk) return;
  s.keepWalk = false;
  s.angle = kwHeading(s);         // he keeps facing where it was going
}

void keepWalkLine(const State& s, char* out, int n) {
  if (!out || n <= 0) return;
  const uint32_t secs = s.kwTicks / (uint32_t)TICK_HZ;
  if (s.kwLaps)
    snprintf(out, (size_t)n, "Walk %lu:%02lu  %lu cells  lap %u",
             (unsigned long)(secs / 60u), (unsigned long)(secs % 60u),
             (unsigned long)s.kwCells, (unsigned)s.kwLaps);
  else
    snprintf(out, (size_t)n, "Walk %lu:%02lu  %lu cells",
             (unsigned long)(secs / 60u), (unsigned long)(secs % 60u),
             (unsigned long)s.kwCells);
}

// Before the move: his keys stop it, otherwise it holds forward and picks the
// heading.
static void keepWalkInput(State& s, Input& in) {
  if (!s.keepWalk) return;
  if (in.fwd || in.back || in.left || in.right || in.jump) {
    keepWalkStop(s);
    return;
  }
  if (s.flying || s.airborne) {
    in.fwd = true;
    return;
  }
  // Back to the heading it started on as soon as that way is open again.
  if (s.kwTurns && kwOpen(s, s.kwBase, KW_RETURN) && kwOpen(s, s.kwBase, KW_PROBE)) {
    s.kwTurns = 0;
    s.kwStall = 0;
  }
  // A wall: a quarter turn, as many as it takes to find a way, three at most.
  for (int k = 0; k < 3 && (!kwOpen(s, kwHeading(s), KW_PROBE) || s.kwStall >= KW_STALL); ++k) {
    s.kwTurns = (uint8_t)((s.kwTurns + 1) & 3);
    s.kwStall = 0;
  }
  s.angle = kwHeading(s);
  in.fwd = true;
  // A single block up: jump it rather than rely on the step alone.
  const float a = s.angle;
  const int ax = (int)floorf(s.cam.px + cosf(a) * KW_PROBE);
  const int ay = (int)floorf(s.cam.py + sinf(a) * KW_PROBE);
  const uint8_t up = world::surfaceUnder(ax, ay, (int)s.feetZ);
  if (up != world::NO_SURFACE && up > s.feetZ && up <= s.feetZ + world::STEP_UP) in.jump = true;
}

// After the move: the distance, the laps, and whether it got anywhere.
static void keepWalkAfter(State& s, float fromX, float fromY) {
  if (!s.keepWalk) return;
  ++s.kwTicks;
  const float dx = world::deltaX(fromX, s.cam.px), dy = world::deltaY(fromY, s.cam.py);
  const float d = sqrtf(dx * dx + dy * dy);
  s.kwDist += d;
  while (s.kwDist >= 1.0f) { s.kwDist -= 1.0f; ++s.kwCells; }
  s.kwDX += dx;
  s.kwDY += dy;
  // A lap is the start coming round again along either axis.
  const float S = (float)world::worldCells();
  const float ex = fabsf(s.kwDX), ey = fabsf(s.kwDY);
  s.kwLaps = (uint16_t)((ex > ey ? ex : ey) / S);
  // In the air too: a jump into a corner the probe called open goes nowhere,
  // and that is a wall like any other.
  if (!s.flying && d < 0.25f * walkSpeed() / (float)TICK_HZ) {
    if (s.kwStall < 255) ++s.kwStall;
  } else {
    s.kwStall = 0;
  }
}
