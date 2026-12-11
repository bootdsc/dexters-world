// =============================================================================
//  game_ride.inl -- the saddled chicken and the boat. Part of game.cpp.
//
//  One key (the down key, Z) does all of it when he is not in free flight:
//    on land, not riding     he is on the chicken, which comes running
//    in or beside water      he is in the boat
//    riding                  he gets off; the mount stays where it was left
//
//  The chicken runs fast, jumps high, and flies: its wings beat twice a
//  second, and a press of jump in the air on the down beat lifts it. A press
//  off the beat only slows the fall. Over the lake, high enough, it reaches
//  the cloud kingdom (Ride::cloud, which the app turns into the gate game).
//
//  The ride is not part of State, so State and old saves keep their size: a
//  loaded run starts on foot with the chicken beside him.
// =============================================================================

static Ride g_ride;
Ride& ride() { return g_ride; }

constexpr float RIDE_RUN      = 1.9f;    // the chicken's pace, times a walk
constexpr float RIDE_JUMP     = 1.45f;   // ...and its jump, times his
constexpr float RIDE_EYE      = 0.7f;    // how much higher he sits
constexpr float RIDE_GLIDE    = 0.40f;   // gravity on the way down, wings out
constexpr float BOAT_RUN      = 1.7f;
constexpr float FLAP_LIFT     = 2.4f;    // cells a good flap carries it up
constexpr float FLAP_WEAK     = 0.30f;   // ...and one off the beat
constexpr float CLOUD_GATE_Z  = 22.0f;   // feet this high over the lake: the kingdom

static bool rideWaterAt(int x, int y, int z) {
  const uint8_t sfc = world::surfaceUnder(x, y, z);
  if (sfc == world::NO_SURFACE || sfc == 0) return false;
  return world::isWater(world::blockAt(x, y, (int)sfc - 1));
}

static void rideReset() { g_ride = Ride{}; }

static void rideLeaveChicken(State& s) {
  Ride& r = g_ride;
  // Beside him, on whatever is under it.
  float x = world::wrapPX(s.cam.px - s.cam.dy * 1.2f), y = world::wrapPY(s.cam.py + s.cam.dx * 1.2f);
  uint8_t z = world::surfaceUnder((int)floorf(x), (int)floorf(y), (int)s.feetZ + 1);
  if (z == world::NO_SURFACE) { x = s.cam.px; y = s.cam.py; z = s.feetZ; }
  r.chX = x; r.chY = y; r.chZ = (float)z; r.chOut = true;
}

static void rideOff(State& s) {
  Ride& r = g_ride;
  if (r.on == RIDE_CHICKEN) {
    rideLeaveChicken(s);
  } else if (r.on == RIDE_BOAT) {
    r.boatX = r.lastWX; r.boatY = r.lastWY; r.boatZ = r.lastWZ; r.boatOut = true;
    // Onto the nearest bank within two cells, if he is still on the water.
    if (rideWaterAt((int)s.cam.px, (int)s.cam.py, (int)s.feetZ + 1)) {
      bool done = false;
      for (int d = 1; d <= 2 && !done; ++d)
        for (int k = 0; k < 8 && !done; ++k) {
          static const int8_t kD[8][2] = { {1,0},{-1,0},{0,1},{0,-1},{1,1},{-1,1},{1,-1},{-1,-1} };
          const int x = world::wrapX((int)s.cam.px + kD[k][0] * d);
          const int y = world::wrapY((int)s.cam.py + kD[k][1] * d);
          const uint8_t z = world::surfaceUnder(x, y, (int)s.feetZ + 2);
          if (z == world::NO_SURFACE || rideWaterAt(x, y, (int)s.feetZ + 2)) continue;
          s.cam.px = (float)x + 0.5f; s.cam.py = (float)y + 0.5f;
          s.feetZ = z; s.footZ = (float)z;
          done = true;
        }
    }
  }
  if (r.on) r.snd |= RS_NEIGH;
  r.on = RIDE_NONE;
}

// Once a tick, before the body moves.
static void rideStep(State& s, const Input& in) {
  Ride& r = g_ride;
  if (!r.placed) {
    r.placed = true;
    float x = world::wrapPX(s.cam.px + 2.5f), y = world::wrapPY(s.cam.py + 1.5f);
    uint8_t z = world::surfaceUnder((int)floorf(x), (int)floorf(y), (int)s.feetZ + 1);
    if (z == world::NO_SURFACE) { x = s.cam.px; y = s.cam.py; z = s.feetZ; }
    r.chX = x; r.chY = y; r.chZ = (float)z; r.chOut = true;
  }
  r.flap = (uint16_t)((r.flap + 1) % FLAP_PERIOD);
  if (r.good) --r.good;
  if (r.hint) --r.hint;
  if (s.dead || s.inShop) { if (r.on) { r.on = RIDE_NONE; r.chOut = false; } r.keyHeld = in.down; return; }

  const int cx = (int)s.cam.px, cy = (int)s.cam.py;
  if (r.on == RIDE_BOAT && !s.airborne) {
    if (rideWaterAt(cx, cy, (int)s.feetZ + 1)) {
      r.lastWX = s.cam.px; r.lastWY = s.cam.py; r.lastWZ = (float)s.feetZ;
    } else {
      rideOff(s);            // he has walked it up the bank
    }
  }

  if (in.down && !r.keyHeld && !s.flying) {
    if (r.on) {
      rideOff(s);
    } else {
      // Water under him, or one or two cells ahead: the boat.
      int bx = -1, by = -1;
      for (int d = 0; d <= 2 && bx < 0; ++d) {
        const int x = world::wrapX((int)floorf(s.cam.px + s.cam.dx * (float)d));
        const int y = world::wrapY((int)floorf(s.cam.py + s.cam.dy * (float)d));
        if (rideWaterAt(x, y, (int)s.feetZ + 1)) { bx = x; by = y; }
      }
      if (bx >= 0) {
        const uint8_t z = world::surfaceUnder(bx, by, (int)s.feetZ + 1);
        s.cam.px = (float)bx + 0.5f; s.cam.py = (float)by + 0.5f;
        s.feetZ = z; s.footZ = (float)z;
        s.airborne = false; s.jumpVel = 0.0f;
        r.lastWX = s.cam.px; r.lastWY = s.cam.py; r.lastWZ = (float)z;
        r.on = RIDE_BOAT; r.boatOut = false;
        r.snd |= RS_SPLASH;
      } else {
        r.on = RIDE_CHICKEN; r.chOut = false;
        r.snd |= RS_NEIGH;
      }
      r.hint = 240;
    }
  }
  r.keyHeld = in.down;

  // The cloud kingdom hangs over the lake (anywhere, on a world with no lake).
  if (r.on == RIDE_CHICKEN && s.airborne && !s.flying) {
    const bool over = world::windowed()
        ? world::kingdomAt(cx, cy) == world::KD_LAKE
        : true;
    const float gate = world::windowed() ? CLOUD_GATE_Z : (float)world::MAX_H + 2.0f;
    if (over && s.footZ >= gate) r.cloud = true;
  }
}

// A press of jump in the air, on the chicken.
static void rideFlap(State& s) {
  Ride& r = g_ride;
  const bool good = r.flap < FLAP_GOOD;
  const float G = gravity() / (float)TICK_HZ / (float)TICK_HZ;
  const float v = sqrtf(2.0f * G * (good ? FLAP_LIFT : FLAP_WEAK));
  if (good) {
    if (s.jumpVel < v) s.jumpVel = v;
    r.good = 14;
    r.snd |= RS_FLAP;
  } else if (s.jumpVel < v) {
    s.jumpVel = v;
  }
  s.airDX = s.airDY = 0.0f;   // it steers by the keys from here
}

static inline bool onChicken() { return g_ride.on == RIDE_CHICKEN; }
static inline bool inBoat()    { return g_ride.on == RIDE_BOAT; }
