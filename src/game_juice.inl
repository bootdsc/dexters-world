// =============================================================================
//  game_juice.inl — the v4 toys (DESIGN-v4 section 6, WORKLIST 21)
//
//  Juice bottles, the grappling plunger, the bubble wand, the rubber ball
//  cannon, waystones, the map compass, hats, the pet rock and the creation
//  gun's line and wall modes. Included once by game.cpp after game_life.inl,
//  for the same reason as game_mod.inl: it uses the simulation's file-static
//  helpers (slide, overBody, cellTaken, spark, gravity, homePoint).
//
//  The rule over all of it: nothing here hurts anything. A bubble or a ball
//  moves a mob or the player; no hearts change hands. Unlike the first shelf
//  (game_mod.inl), these toys do move the player: that is what they are for.
//  The ideas come from docs/research-v4-mods-juice.md; no name from there is
//  shown to the player.
// =============================================================================

static_assert(JUICE_N == SI_JUICE_BOUNCY - SI_JUICE_SPEED + 1, "one timer per juice");

// ---- the numbers ----------------------------------------------------------------

constexpr float JUICE_WALK_MUL  = 1.7f;    // Speed juice
constexpr float JUICE_JUMP_MUL  = 1.45f;   // Jump juice: about twice as high
constexpr float BIG_EYE         = 0.6f;    // Big juice: eye 1.8, still under HEADROOM 2
constexpr float BIG_R           = 0.40f;
constexpr float TINY_EYE        = -0.6f;   // Tiny juice: eye 0.6
constexpr float TINY_R          = 0.14f;
constexpr float EYE_EASE        = 0.04f;   // eye change per tick, so it grows, not jumps
constexpr float R_EASE          = 0.01f;   // radius change per tick
constexpr float BOUNCE_HEIGHT   = 3.2f;    // cells a bouncy block throws the player
constexpr float LIFT_HEIGHT     = 2.6f;    // the bubble wand aimed at your feet
constexpr float PLUNGER_REACH   = 24.0f;
constexpr float PLUNGER_SPEED   = 0.35f;   // cells per tick
constexpr uint16_t PLUNGER_TICKS = 3 * TICK_HZ;
constexpr float BUBBLE_SPEED    = 0.09f;   // cells per tick, a slow float
constexpr uint16_t BUBBLE_LIFE  = 4 * TICK_HZ;
constexpr float BUBBLE_PUSH     = 1.5f;    // cells a bubble carries a mob
constexpr float BALL_SPEED      = 0.30f;
constexpr uint16_t BALL_LIFE    = 5 * TICK_HZ;
constexpr uint8_t BALL_BOUNCES  = 4;
constexpr float BALL_PUSH       = 2.0f;
constexpr float TOY_HIT_R       = 0.65f;   // a toy touches a body this close
constexpr float WAY_NEAR        = 2.5f;    // a waystone this close is the one tapped
constexpr float PET_FOLLOW      = 2.0f;    // the pet rock walks when further than this
constexpr float PET_FAR         = 12.0f;   // ...and hops back to you past this
constexpr float PET_SPEED       = 0.07f;
constexpr int   GUN_LINE        = 5;       // blocks a line shot lays
constexpr int   GUN_WALL_W      = 5, GUN_WALL_H = 3;

static_assert(PLAYER_RADIUS == 0.26f, "State::bodyR's default is PLAYER_RADIUS");

// ---- small helpers ----------------------------------------------------------------

static float juiceWalkMul(const State& s) {
  return s.juiceT[SI_JUICE_SPEED - SI_JUICE_SPEED] ? JUICE_WALK_MUL : 1.0f;
}
static float juiceJumpMul(const State& s) {
  return s.juiceT[SI_JUICE_JUMP - SI_JUICE_SPEED] ? JUICE_JUMP_MUL : 1.0f;
}

// Per-tick launch speed that carries a body h cells up under this world's gravity.
static float launchFor(float h) {
  const float G = gravity() / (float)TICK_HZ / (float)TICK_HZ;
  return sqrtf(2.0f * G * h);
}

// Off the ground with an upward speed and a sideways drift: the same arc a
// jump takes, so landing, head bonks and the soak test's rules all hold.
static void hop(State& s, float up, float driftX, float driftY) {
  if (s.flying) return;
  if (!s.airborne) s.footZ = (float)s.feetZ;
  s.airborne = true;
  s.jumpVel = up;
  s.airDX = driftX;
  s.airDY = driftY;
}

const char* hatName(uint8_t hat) {
  static const char* const kHat[HAT_N] = { "", "Party hat", "Top hat", "Crown",
                                           "Cap", "Flower" };
  return hat < HAT_N ? kHat[hat] : "";
}

int hatsUnlocked(const State& s) {
  int n = 1;
  for (uint32_t m = s.milestones; m; m &= m - 1u) ++n;
  return n < HAT_N - 1 ? n : HAT_N - 1;
}

const char* gunModeName(uint8_t mode) {
  switch (mode) {
    case GM_LINE: return "Line";
    case GM_WALL: return "Wall";
    default:      return "Single";
  }
}

bool isBouncy(const State& s, int x, int y, int z) {
  x = world::wrapX(x); y = world::wrapY(y);
  for (int i = 0; i < BOUNCY_N; ++i) {
    const Bouncy& b = s.bouncy[i];
    if (b.on && b.x == x && b.y == y && b.z == z) return true;
  }
  return false;
}

// ---- the compass ----------------------------------------------------------------

// The target if it is there to point at, else home.
static uint8_t compassTargetNow(const State& s) {
  switch (s.compassTarget) {
    case CT_MARK:   return s.markOn ? CT_MARK : CT_HOME;
    case CT_BED:    return s.hasBed ? CT_BED : CT_HOME;
    case CT_PORTAL: return s.portalOn ? CT_PORTAL : CT_HOME;
    default:        return CT_HOME;
  }
}

const char* compassTargetName(const State& s) {
  static const char* const kName[CT_COUNT] = { "Home", "Mark", "Bed", "Portal" };
  return kName[compassTargetNow(s)];
}

void compassPoint(const State& s, float& x, float& y) {
  switch (compassTargetNow(s)) {
    case CT_MARK:   x = (float)s.markX + 0.5f; y = (float)s.markY + 0.5f; return;
    case CT_BED:    x = s.bedX; y = s.bedY; return;
    case CT_PORTAL: x = (float)s.portalX + 0.5f; y = (float)s.portalY + 0.5f; return;
    default:        homePoint(s, x, y); return;
  }
}

// ---- pushing without hurting --------------------------------------------------------

// Walks a mob up to dist cells along (ux, uy), a quarter cell at a time, and
// stops at the first step it could not stand on. No hp change, no flash.
static void shoveMob(Mob& m, float ux, float uy, float dist) {
  for (float d = 0.0f; d < dist; d += 0.25f) {
    const float nx = world::wrapPX(m.x + ux * 0.25f);
    const float ny = world::wrapPY(m.y + uy * 0.25f);
    const uint8_t z = world::surfaceUnder((int)floorf(nx), (int)floorf(ny), m.z);
    if (z == world::NO_SURFACE || !world::fits(z, nx, ny, MOB_RADIUS)) break;
    m.x = nx; m.y = ny; m.z = z;
  }
}

static Toy* freeToy(State& s) {
  int best = 0;
  for (int i = 0; i < TOY_N; ++i) {
    if (!s.toys[i].life) return &s.toys[i];
    if (s.toys[i].life < s.toys[best].life) best = i;
  }
  return &s.toys[best];
}

// The slope of the crosshair's ray, up positive, from the pitch.
static float aimSlope(const State& s) {
  return (s.pitch - (float)raycast::crosshairRow()) / raycast::PROJ;
}

// ---- the creation gun's modes -------------------------------------------------------

static void gunLay(State& s, int x, int y, int z) {
  if (z < 0 || z >= world::MAX_H) return;
  x = world::wrapX(x); y = world::wrapY(y);
  if (world::isBedrock(x, y) || cellTaken(s, x, y, z)) return;
  world::place(x, y, z, s.gunMat);
}

// After the first block of a shot landed at (tx, ty, tz): the rest of the line
// away from the player along the look's main axis, or a wall across it.
static void gunPattern(State& s, int tx, int ty, int tz) {
  int ax = 0, ay = 0;
  if (fabsf(s.cam.dx) >= fabsf(s.cam.dy)) ax = s.cam.dx >= 0.0f ? 1 : -1;
  else ay = s.cam.dy >= 0.0f ? 1 : -1;
  if (s.gunMode == GM_LINE) {
    for (int k = 1; k < GUN_LINE; ++k) gunLay(s, tx + ax * k, ty + ay * k, tz);
  } else if (s.gunMode == GM_WALL) {
    const int px = -ay, py = ax;   // across the look
    for (int h = 0; h < GUN_WALL_H; ++h)
      for (int w = -GUN_WALL_W / 2; w <= GUN_WALL_W / 2; ++w)
        if (h || w) gunLay(s, tx + px * w, ty + py * w, tz + h);
  }
}

// ---- the waystones ------------------------------------------------------------------

static int nearWay(const State& s) {
  int best = -1;
  float bd = WAY_NEAR * WAY_NEAR;
  for (int i = 0; i < WAY_N; ++i) {
    const Waystone& w = s.ways[i];
    if (!w.on) continue;
    const float dx = world::deltaX(s.cam.px, (float)w.x + 0.5f);
    const float dy = world::deltaY(s.cam.py, (float)w.y + 0.5f);
    const int dz = (int)w.z - (int)s.feetZ;
    const float d = dx * dx + dy * dy;
    if (dz >= -2 && dz <= 2 && d <= bd) { bd = d; best = i; }
  }
  return best;
}

static uint32_t useWaystone(State& s) {
  const int n = nearWay(s);
  if (n >= 0) {
    Waystone& w = s.ways[n];
    if (!w.lit) {
      w.lit = true;
      spark(s, SP_TRAIL, (float)w.x + 0.5f, (float)w.y + 0.5f, (float)w.z + 1.0f,
            TR_SPARKLE, 255);
      return EV_PLACE;
    }
    for (int k = 1; k < WAY_N; ++k) {
      const Waystone& to = s.ways[(n + k) % WAY_N];
      if (!to.on || !to.lit) continue;
      if (!teleport(s, (float)to.x + 0.5f, (float)to.y + 0.5f)) return EV_CANT_PLACE;
      s.grappling = false;
      spark(s, SP_TRAIL, s.cam.px, s.cam.py, s.footZ + 1.0f, TR_SPARKLE, 255);
      return EV_LAND;
    }
    return EV_CANT_PLACE;   // lit, but no other lit one to go to
  }
  // Nothing near: set one down on the top face in the crosshair.
  if (!s.aimValid || !s.aimOnTop) return EV_WHIFF;
  const int x = s.aimX, y = s.aimY, z = s.aimZ + 1;
  if (z >= world::MAX_H || world::solidAt(x, y, z)) return EV_CANT_PLACE;
  for (int i = 0; i < WAY_N; ++i) {
    Waystone& w = s.ways[i];
    if (w.on) continue;
    w = Waystone{};
    w.on = true; w.x = (int16_t)x; w.y = (int16_t)y; w.z = (uint8_t)z;
    return EV_PLACE;
  }
  return EV_CANT_PLACE;     // all eight are out
}

// ---- the tap -----------------------------------------------------------------------

static uint32_t juiceUse(State& s, uint8_t kind) {
  if (kind >= SI_JUICE_SPEED && kind <= SI_JUICE_TINY) {
    if (s.useCool) return 0;
    s.useCool = (uint16_t)(TICK_HZ / 2);
    s.juiceT[kind - SI_JUICE_SPEED] = JUICE_TICKS;
    // Big and Tiny cancel each other: the last drink wins.
    if (kind == SI_JUICE_BIG) s.juiceT[SI_JUICE_TINY - SI_JUICE_SPEED] = 0;
    if (kind == SI_JUICE_TINY) s.juiceT[SI_JUICE_BIG - SI_JUICE_SPEED] = 0;
    spark(s, SP_TRAIL, s.cam.px + s.cam.dx * 0.6f, s.cam.py + s.cam.dy * 0.6f,
          s.cam.z - 0.3f, TR_SPARKLE, 200);
    return EV_EAT;
  }
  switch (kind) {
    case SI_JUICE_BOUNCY: {
      if (!s.aimValid) return EV_WHIFF;
      if (isBouncy(s, s.aimX, s.aimY, s.aimZ)) return 0;
      int slot = -1;
      for (int i = 0; i < BOUNCY_N && slot < 0; ++i) if (!s.bouncy[i].on) slot = i;
      if (slot < 0) { slot = s.bouncyNext; s.bouncyNext = (uint8_t)((slot + 1) % BOUNCY_N); }
      Bouncy& b = s.bouncy[slot];
      b.on = true; b.x = (int16_t)s.aimX; b.y = (int16_t)s.aimY; b.z = (uint8_t)s.aimZ;
      spark(s, SP_TRAIL, (float)s.aimX + 0.5f, (float)s.aimY + 0.5f,
            (float)s.aimZ + 1.0f, TR_BALL, 220);
      return EV_PLACE;
    }

    case SI_PLUNGER: {
      raycast::Hit hit;
      if (!raycast::pick(s.cam, PLUNGER_REACH, hit)) return EV_WHIFF;
      const bool topFree = !world::solidAt(hit.x, hit.y, hit.z + 1) &&
                           !world::solidAt(hit.x, hit.y, hit.z + 2);
      if (topFree && hit.z + 1 < world::MAX_H) {
        s.gX = (float)hit.x + 0.5f; s.gY = (float)hit.y + 0.5f; s.gZ = (float)(hit.z + 1);
      } else {
        s.gX = (float)hit.x + 0.5f + 0.75f * (float)hit.nx;
        s.gY = (float)hit.y + 0.5f + 0.75f * (float)hit.ny;
        s.gZ = (float)(hit.nz < 0 ? hit.z - world::HEADROOM : hit.z + (hit.nz > 0 ? 1 : 0));
        if (s.gZ < 0.0f) s.gZ = 0.0f;
      }
      s.gX = world::wrapPX(s.gX); s.gY = world::wrapPY(s.gY);
      s.grappling = true;
      s.gTicks = PLUNGER_TICKS;
      s.gStuck = 0;
      spark(s, SP_TRAIL, (float)hit.x + 0.5f + 0.5f * (float)hit.nx,
            (float)hit.y + 0.5f + 0.5f * (float)hit.ny,
            (float)hit.z + 0.5f + 0.5f * (float)hit.nz, TR_HOOK, 255);
      return EV_SWING;
    }

    case SI_BUBBLE_WAND: {
      if (s.useCool) return 0;
      s.useCool = (uint16_t)(TICK_HZ / 3);
      // Aimed at the ground at your feet: a bubble lifts you.
      if (s.aimValid && s.aimOnTop && !s.airborne) {
        const float dx = world::deltaX(s.cam.px, (float)s.aimX + 0.5f);
        const float dy = world::deltaY(s.cam.py, (float)s.aimY + 0.5f);
        if (dx * dx + dy * dy <= 2.5f * 2.5f && s.aimZ + 1 <= (int)s.feetZ) {
          hop(s, launchFor(LIFT_HEIGHT), 0.0f, 0.0f);
          spark(s, SP_TRAIL, s.cam.px, s.cam.py, (float)s.feetZ + 0.3f, TR_BUBBLE, 255);
          return EV_JUMP;
        }
      }
      Toy& t = *freeToy(s);
      t = Toy{};
      t.kind = TOY_BUBBLE;
      t.x = s.cam.px + s.cam.dx * 0.6f; t.y = s.cam.py + s.cam.dy * 0.6f;
      t.z = s.cam.z - 0.2f;
      t.vx = s.cam.dx * BUBBLE_SPEED; t.vy = s.cam.dy * BUBBLE_SPEED;
      t.vz = aimSlope(s) * BUBBLE_SPEED + 0.004f;
      t.life = BUBBLE_LIFE;
      return EV_SWING;
    }

    case SI_BALL_CANNON: {
      if (s.useCool) return 0;
      s.useCool = (uint16_t)(TICK_HZ / 4);
      Toy& t = *freeToy(s);
      t = Toy{};
      t.kind = TOY_BALL;
      t.x = s.cam.px + s.cam.dx * 0.6f; t.y = s.cam.py + s.cam.dy * 0.6f;
      t.z = s.cam.z - 0.2f;
      t.vx = s.cam.dx * BALL_SPEED; t.vy = s.cam.dy * BALL_SPEED;
      t.vz = aimSlope(s) * BALL_SPEED + 0.05f;
      t.life = BALL_LIFE;
      return EV_SWING;
    }

    case SI_WAYSTONE:
      return useWaystone(s);

    case SI_MAP_COMPASS: {
      // Marks the cell in the crosshair, or the one you stand on.
      s.markX = (int16_t)(s.aimValid ? s.aimX : (int)s.cam.px);
      s.markY = (int16_t)(s.aimValid ? s.aimY : (int)s.cam.py);
      s.markOn = true;
      s.compassTarget = CT_MARK;
      spark(s, SP_TRAIL, (float)s.markX + 0.5f, (float)s.markY + 0.5f,
            (float)(s.aimValid ? s.aimZ + 1 : s.feetZ) + 0.2f, TR_SPARKLE, 255);
      return EV_PLACE;
    }

    case SI_HAT_BOX:
      s.hat = (uint8_t)((s.hat + 1) % (hatsUnlocked(s) + 1));
      return EV_SWING;

    case SI_PET_ROCK: {
      s.petOut = !s.petOut;
      if (s.petOut) {
        s.petX = world::wrapPX(s.cam.px + s.cam.dx * 1.5f);
        s.petY = world::wrapPY(s.cam.py + s.cam.dy * 1.5f);
        uint8_t z = world::surfaceUnder((int)floorf(s.petX), (int)floorf(s.petY), s.feetZ);
        if (z == world::NO_SURFACE) { s.petX = s.cam.px; s.petY = s.cam.py; z = s.feetZ; }
        s.petZ = (float)z;
        s.petWalk = 0.0f;
      }
      return EV_PLACE;
    }

    default:
      return 0;
  }
}

// The build key on a toy: the map compass steps through what it points at.
static uint32_t juiceBuild(State& s, uint8_t kind) {
  if (kind != SI_MAP_COMPASS) return 0;
  for (int k = 1; k <= CT_COUNT; ++k) {
    const uint8_t t = (uint8_t)((s.compassTarget + k) % CT_COUNT);
    const bool there = t == CT_HOME || (t == CT_MARK && s.markOn) ||
                       (t == CT_BED && s.hasBed) || (t == CT_PORTAL && s.portalOn);
    if (there) { s.compassTarget = t; break; }
  }
  return EV_SWING;
}

// ---- every tick -----------------------------------------------------------------------

static void stepBody(State& s) {
  const bool big = s.juiceT[SI_JUICE_BIG - SI_JUICE_SPEED] != 0;
  const bool tiny = s.juiceT[SI_JUICE_TINY - SI_JUICE_SPEED] != 0;
  const float eyeTo = (big ? BIG_EYE : (tiny ? TINY_EYE : 0.0f)) + (onChicken() ? RIDE_EYE : 0.0f);
  const float rTo = big ? BIG_R : (tiny ? TINY_R : PLAYER_RADIUS);
  if (s.eyeExtra < eyeTo) s.eyeExtra = fminf(eyeTo, s.eyeExtra + EYE_EASE);
  else if (s.eyeExtra > eyeTo) s.eyeExtra = fmaxf(eyeTo, s.eyeExtra - EYE_EASE);
  if (s.bodyR > rTo) {
    s.bodyR = fmaxf(rTo, s.bodyR - R_EASE);
  } else if (s.bodyR < rTo) {
    // Grows only into room it has: a body never swells into a wall. Next to
    // one it waits, and grows the moment it steps clear.
    const float r = fminf(rTo, s.bodyR + R_EASE);
    const int fz = s.airborne ? (int)floorf(s.footZ) : (int)s.feetZ;
    if (world::fits(fz, s.cam.px, s.cam.py, r)) s.bodyR = r;
  }
}

static uint32_t stepBouncy(State& s) {
  for (int i = 0; i < BOUNCY_N; ++i) {
    Bouncy& b = s.bouncy[i];
    if (b.on && !world::solidAt(b.x, b.y, b.z)) b.on = false;   // mined or blown away
    // It glints now and then, so a bouncy block is found by sight, not hue.
    if (b.on && ((s.phaseTick + (uint32_t)i * 11u) % 45u) == 0u)
      spark(s, SP_TRAIL, (float)b.x + 0.5f, (float)b.y + 0.5f, (float)b.z + 1.05f, TR_BALL, 90);
  }
  if (s.airborne || s.flying || s.feetZ == 0 || s.dead) return 0;
  if (!isBouncy(s, (int)floorf(s.cam.px), (int)floorf(s.cam.py), (int)s.feetZ - 1)) return 0;
  hop(s, launchFor(BOUNCE_HEIGHT), 0.0f, 0.0f);
  return EV_JUMP;
}

static void stepGrapple(State& s) {
  if (!s.grappling) return;
  if (s.gTicks) --s.gTicks;
  const float fz = s.airborne ? s.footZ : (float)s.feetZ;
  const float dx = world::deltaX(s.cam.px, s.gX), dy = world::deltaY(s.cam.py, s.gY);
  const float dz = s.gZ - fz;
  const float len = sqrtf(dx * dx + dy * dy + dz * dz);
  if (len < 0.4f || s.gTicks == 0 || s.gStuck > 8) {
    s.grappling = false;
    if (s.airborne && !s.flying) { s.jumpVel = 0.0f; s.airDX = s.airDY = 0.0f; }
    return;
  }
  const float step = len < PLUNGER_SPEED ? len : PLUNGER_SPEED;
  const float ux = dx / len * step, uy = dy / len * step, uz = dz / len * step;
  if (!s.airborne) { s.footZ = (float)s.feetZ; s.airborne = true; }
  s.airDX = s.airDY = 0.0f;
  const float ox = s.cam.px, oy = s.cam.py, oz = s.footZ;
  slide(s.cam.px, s.cam.py, ux, uy, s.bodyR, (int)floorf(s.footZ), s.footZ);
  float nz = s.footZ + uz;
  const int cx = (int)floorf(s.cam.px), cy = (int)floorf(s.cam.py);
  if (uz > 0.0f) {
    const int hz = (int)floorf(nz + (float)world::HEADROOM);
    if (overBody(s.cam.px, s.cam.py, s.bodyR, hz))
      nz = fmaxf(s.footZ, (float)hz - (float)world::HEADROOM);
  } else {
    const uint8_t sfc = world::surfaceUnder(cx, cy, (int)floorf(s.footZ));
    if (sfc != world::NO_SURFACE && nz < (float)sfc) nz = (float)sfc;
  }
  s.footZ = nz;
  s.feetZ = (uint8_t)floorf(nz);
  const float moved = fabsf(world::deltaX(ox, s.cam.px)) + fabsf(world::deltaY(oy, s.cam.py)) +
                      fabsf(nz - oz);
  s.gStuck = moved < 0.02f ? (uint8_t)(s.gStuck + 1) : 0;
  // The airborne branch takes G off next tick; this puts it back, so the
  // plunger, not gravity, decides the height while it pulls.
  if (!s.flying) s.jumpVel = gravity() / (float)TICK_HZ / (float)TICK_HZ;
  s.eyeZ = s.footZ + raycast::EYE;
  s.cam.z = s.eyeZ + s.eyeExtra;
}

static bool toyHitsSolid(float x, float y, float z) {
  if (z < 0.0f) return true;
  if (z >= (float)world::MAX_H) return false;
  return world::solidAt((int)floorf(x), (int)floorf(y), (int)floorf(z));
}

static uint32_t stepToys(State& s) {
  uint32_t ev = 0;
  const float G = gravity() / (float)TICK_HZ / (float)TICK_HZ;
  for (int i = 0; i < TOY_N; ++i) {
    Toy& t = s.toys[i];
    if (!t.life) continue;
    --t.life;
    const float spd = sqrtf(t.vx * t.vx + t.vy * t.vy);
    const float ux = spd > 1e-5f ? t.vx / spd : s.cam.dx;
    const float uy = spd > 1e-5f ? t.vy / spd : s.cam.dy;
    bool gone = false;
    if (t.kind == TOY_BUBBLE) {
      const float nx = world::wrapPX(t.x + t.vx), ny = world::wrapPY(t.y + t.vy);
      const float nz = t.z + t.vz;
      if (toyHitsSolid(nx, ny, nz)) gone = true;
      else { t.x = nx; t.y = ny; t.z = nz; }
    } else {
      t.vz -= G * 0.6f;   // a light ball: a floatier arc than a body
      float nx = world::wrapPX(t.x + t.vx);
      if (toyHitsSolid(nx, t.y, t.z)) { t.vx = -t.vx * 0.7f; ++t.bounces; nx = t.x; }
      float ny = world::wrapPY(t.y + t.vy);
      if (toyHitsSolid(nx, ny, t.z)) { t.vy = -t.vy * 0.7f; ++t.bounces; ny = t.y; }
      float nz = t.z + t.vz;
      if (toyHitsSolid(nx, ny, nz)) {
        t.vz = -t.vz * 0.7f; ++t.bounces; nz = t.z;
        if (fabsf(t.vz) < 0.02f) gone = true;   // it has stopped bouncing
      }
      t.x = nx; t.y = ny; t.z = nz;
      if (t.bounces > BALL_BOUNCES) gone = true;
    }
    // A mob it touches is carried off, unhurt.
    for (int m = 0; m < MAX_MOBS && !gone; ++m) {
      Mob& mb = s.mobs[m];
      if (!mb.alive) continue;
      const float dx = world::deltaX(t.x, mb.x), dy = world::deltaY(t.y, mb.y);
      const float dz = t.z - ((float)mb.z + 0.9f);
      if (dx * dx + dy * dy > TOY_HIT_R * TOY_HIT_R || dz * dz > 1.2f) continue;
      shoveMob(mb, ux, uy, t.kind == TOY_BUBBLE ? BUBBLE_PUSH : BALL_PUSH);
      if (t.kind == TOY_BUBBLE) gone = true;
      else { t.vx = -t.vx * 0.6f; t.vy = -t.vy * 0.6f; ++t.bounces; }
    }
    // A ball that has bounced back to the player gives him a little shove.
    if (!gone && t.kind == TOY_BALL && t.bounces > 0) {
      const float dx = world::deltaX(s.cam.px, t.x), dy = world::deltaY(s.cam.py, t.y);
      const float fz = s.airborne ? s.footZ : (float)s.feetZ;
      if (dx * dx + dy * dy < TOY_HIT_R * TOY_HIT_R && t.z >= fz && t.z <= fz + 2.0f) {
        hop(s, launchFor(0.6f), ux * 0.06f, uy * 0.06f);
        gone = true;
        ev |= EV_JUMP;
      }
    }
    if (gone || !t.life) {
      t.life = 0;
      spark(s, SP_TRAIL, t.x, t.y, t.z, t.kind == TOY_BUBBLE ? TR_BUBBLE : TR_BALL, 160);
    }
  }
  return ev;
}

static void stepWays(State& s) {
  for (int i = 0; i < WAY_N; ++i) {
    Waystone& w = s.ways[i];
    if (!w.on) continue;
    const uint8_t z = world::surfaceUnder(w.x, w.y, w.z);
    if (z != world::NO_SURFACE) w.z = z;
    // A lit one glints now and then, so it reads as lit without its color.
    if (w.lit && ((s.phaseTick + (uint32_t)i * 17u) % 40u) == 0u)
      spark(s, SP_TRAIL, (float)w.x + 0.5f, (float)w.y + 0.5f, (float)w.z + 1.3f,
            TR_SPARKLE, 120);
  }
}

static void stepPet(State& s) {
  if (!s.petOut) return;
  const float dx = world::deltaX(s.petX, s.cam.px), dy = world::deltaY(s.petY, s.cam.py);
  const float d = sqrtf(dx * dx + dy * dy);
  if (d > PET_FAR) {
    // Lost: it rolls up behind you.
    const float bx = world::wrapPX(s.cam.px - s.cam.dx * 1.5f);
    const float by = world::wrapPY(s.cam.py - s.cam.dy * 1.5f);
    const uint8_t z = world::surfaceUnder((int)floorf(bx), (int)floorf(by), s.feetZ);
    if (z != world::NO_SURFACE) { s.petX = bx; s.petY = by; s.petZ = (float)z; }
    else { s.petX = s.cam.px; s.petY = s.cam.py; s.petZ = (float)s.feetZ; }
    return;
  }
  if (d > PET_FOLLOW) {
    const float nx = world::wrapPX(s.petX + dx / d * PET_SPEED);
    const float ny = world::wrapPY(s.petY + dy / d * PET_SPEED);
    const uint8_t z = world::surfaceUnder((int)floorf(nx), (int)floorf(ny), (int)s.petZ);
    if (z != world::NO_SURFACE) {
      s.petX = nx; s.petY = ny;
      s.petZ += ((float)z - s.petZ) * 0.3f;   // hops up a step rather than snapping
      s.petWalk += PET_SPEED;
    }
  } else {
    const uint8_t z = world::surfaceUnder((int)floorf(s.petX), (int)floorf(s.petY), (int)(s.petZ + 0.5f));
    if (z != world::NO_SURFACE) s.petZ += ((float)z - s.petZ) * 0.3f;
  }
}

static uint32_t juiceStep(State& s) {
  uint32_t ev = 0;
  for (int i = 0; i < JUICE_N; ++i) if (s.juiceT[i]) --s.juiceT[i];
  stepBody(s);
  ev |= stepBouncy(s);
  stepGrapple(s);
  ev |= stepToys(s);
  stepWays(s);
  stepPet(s);
  // The Glow juice: a soft light around the player.
  if (s.juiceT[SI_JUICE_GLOW - SI_JUICE_SPEED] && (s.phaseTick % 30u) == 0u)
    spark(s, SP_TRAIL, s.cam.px + s.cam.dx * 0.8f, s.cam.py + s.cam.dy * 0.8f,
          s.cam.z - 0.5f, TR_SPARKLE, 90);
  return ev;
}
