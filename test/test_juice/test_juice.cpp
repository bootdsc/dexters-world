// =============================================================================
//  test_juice — the v4 toys (game_juice.inl): the juice bottles, the plunger,
//  the bubble wand, the ball cannon, waystones, the map compass, hats, the pet
//  rock and the creation gun's line and wall modes. One test or more per item.
//  Host only, env native.
// =============================================================================
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <unity.h>

#include "content/tuning.h"
#include "game.h"
#include "raycast.h"
#include "world.h"

using namespace game;

static State fresh(uint32_t seed = 4242) {
  raycast::init();
  tuneReset();
  State s;
  begin(s, seed);
  for (int i = 0; i < MAX_MOBS; ++i) s.mobs[i].alive = false;
  s.maxHp = 5000; s.hp = 5000;    // nothing here hurts; the night must not either
  s.points = 1000000;
  return s;
}

static uint32_t run(State& s, const Input& in, int ticks) {
  uint32_t ev = 0;
  for (int i = 0; i < ticks; ++i) ev |= tick(s, in);
  return ev;
}

// One press of a key: down for a tick, then up for a tick, so the next press
// is an edge again.
static uint32_t press(State& s, bool Input::*key) {
  Input in; in.*key = true;
  uint32_t ev = tick(s, in);
  ev |= tick(s, Input{});
  return ev;
}

// A flat, open square of land round a cell: generated terrain rolls, so the
// square is levelled by hand (mined down and filled up to the middle's height),
// and walking, jumping and aiming are then the same on every seed. A square
// with a slab, bedrock or lava in it is passed over.
static bool levelAt(int x, int y, int half) {
  const int g = (int)world::height(x, y);
  if (g < 2 || g + 6 >= world::MAX_H) return false;
  for (int dy = -half; dy <= half; ++dy)
    for (int dx = -half; dx <= half; ++dx) {
      const int cx = world::wrapX(x + dx), cy = world::wrapY(y + dy);
      if (world::hasSlab(cx, cy) || world::isBedrock(cx, cy) ||
          world::topMat(cx, cy) == world::B_LAVA)
        return false;
    }
  for (int dy = -half; dy <= half; ++dy)
    for (int dx = -half; dx <= half; ++dx) {
      const int cx = world::wrapX(x + dx), cy = world::wrapY(y + dy);
      while ((int)world::height(cx, cy) > g) {
        uint8_t m = 0, b = 0;
        world::mine(cx, cy, world::height(cx, cy) - 1, 1 << 20, m, b);
      }
      while ((int)world::height(cx, cy) < g) world::place(cx, cy, world::B_GRASS);
    }
  return true;
}

// Stands the player at the middle of a levelled square, facing +x at the
// resting tilt.
static void standOnFlat(State& s, int half = 8) {
  for (int y = 24; y < world::H - 24; y += 7)
    for (int x = 24; x < world::W - 24; x += 7)
      if (levelAt(x, y, half)) {
        TEST_ASSERT_TRUE(teleport(s, (float)x + 0.5f, (float)y + 0.5f));
        s.angle = 0.0f; raycast::setAngle(s.cam, s.angle);
        run(s, Input{}, 4);
        TEST_ASSERT_FALSE(s.airborne);
        TEST_ASSERT_EQUAL_INT(world::height(x, y), s.feetZ);
        return;
      }
  TEST_FAIL_MESSAGE("no square to level on this seed");
}

static void lookDown(State& s, int rows) {
  s.pitch -= (float)(rows * raycast::VIEW_SCALE);
  raycast::setPitch(s.cam, (int)(s.pitch + 0.5f));
}

// Puts a toy the shop does not sell (the creation gun) in the hand.
static void takeGiven(State& s, uint8_t kind) {
  if (!onBar(s, kind)) TEST_ASSERT_EQUAL_INT(1, giveItem(s, specialId(kind), 1));
  for (int i = 0; i < SLOT_N; ++i)
    if (s.slot[i] == specialId(kind)) { selectSlot(s, i); return; }
  TEST_FAIL_MESSAGE("not on the bar");
}

// Buys a toy from the shop (it lands in the hand) and checks that it did.
static void take(State& s, uint8_t kind) {
  TEST_ASSERT_EQUAL_UINT8(BUY_OK, buy(s, kind));
  TEST_ASSERT_EQUAL_UINT8(specialId(kind), s.slot[s.sel]);
}

static float flatDist(float ax, float ay, float bx, float by) {
  const float dx = world::deltaX(ax, bx), dy = world::deltaY(ay, by);
  return sqrtf(dx * dx + dy * dy);
}

// ---- the shop -------------------------------------------------------------------

// Every toy is on the shop's table once, after the first shelf, with a name
// and a price, and none of them is a mining tool.
static void test_every_toy_is_sold_once(void) {
  TEST_ASSERT_EQUAL_INT(SHOP_FIRST + 13, SHOP_N);
  int seen[SI_COUNT] = {0};
  for (int i = 0; i < SHOP_N; ++i) ++seen[shopKind(i)];
  for (uint8_t k = SI_JUICE_SPEED; k < SI_COUNT; ++k) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, seen[k], specialInfo(k).name);
    TEST_ASSERT_TRUE(isSpecial(specialId(k)));
    TEST_ASSERT_TRUE(strlen(specialInfo(k).name) > 0);
    TEST_ASSERT_TRUE(specialInfo(k).price > 0);
  }
  State s = fresh();
  s.points = 0;
  TEST_ASSERT_EQUAL_UINT8(BUY_POOR, buyCheck(s, SI_JUICE_SPEED));
}

// ---- the juices -------------------------------------------------------------------

// A drink starts its timer, the timer runs out, and the bottle is kept.
static void test_a_juice_lasts_its_time_and_the_bottle_stays(void) {
  for (uint8_t k = SI_JUICE_SPEED; k <= SI_JUICE_TINY; ++k) {
    State s = fresh();
    standOnFlat(s);
    take(s, k);
    press(s, &Input::act);
    TEST_ASSERT_TRUE_MESSAGE(juiceLeft(s, k) >= JUICE_TICKS - 2, specialInfo(k).name);
    run(s, Input{}, JUICE_TICKS);
    TEST_ASSERT_EQUAL_UINT16_MESSAGE(0, juiceLeft(s, k), specialInfo(k).name);
    TEST_ASSERT_TRUE(onBar(s, k));
  }
}

// Speed juice: the same walk goes much further.
static void test_speed_juice_walks_faster(void) {
  float walked[2];
  for (int drink = 0; drink < 2; ++drink) {
    State s = fresh();
    standOnFlat(s);
    if (drink) { take(s, SI_JUICE_SPEED); press(s, &Input::act); }
    const float x0 = s.cam.px, y0 = s.cam.py;
    Input fwd; fwd.fwd = true;
    run(s, fwd, TICK_HZ / 2);
    walked[drink] = flatDist(x0, y0, s.cam.px, s.cam.py);
  }
  TEST_ASSERT_TRUE(walked[0] > 0.5f);
  TEST_ASSERT_TRUE(walked[1] > walked[0] * 1.5f);
}

// Jump juice: a jump goes well over a block higher than a plain one.
static void test_jump_juice_jumps_higher(void) {
  float top[2];
  for (int drink = 0; drink < 2; ++drink) {
    State s = fresh();
    standOnFlat(s);
    if (drink) { take(s, SI_JUICE_JUMP); press(s, &Input::act); }
    const float z0 = (float)s.feetZ;
    Input j; j.jump = true;
    tick(s, j);
    float hi = z0;
    for (int i = 0; i < 2 * TICK_HZ; ++i) {
      tick(s, Input{});
      if (s.footZ > hi) hi = s.footZ;
    }
    top[drink] = hi - z0;
    TEST_ASSERT_FALSE(s.airborne);
  }
  TEST_ASSERT_TRUE(top[0] > 0.5f);
  TEST_ASSERT_TRUE(top[1] > top[0] * 1.6f);
}

// Big juice: taller eyes and a wider body; Tiny the other way; each cancels
// the other; both ease back to normal when the drink runs out.
static void test_big_and_tiny_change_the_body(void) {
  State s = fresh();
  standOnFlat(s);
  take(s, SI_JUICE_BIG);
  press(s, &Input::act);
  run(s, Input{}, TICK_HZ);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.6f, s.eyeExtra);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.40f, s.bodyR);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, s.eyeZ + 0.6f, s.cam.z);
  TEST_ASSERT_TRUE(s.cam.z - (float)s.feetZ < (float)world::HEADROOM);

  take(s, SI_JUICE_TINY);
  press(s, &Input::act);
  TEST_ASSERT_EQUAL_UINT16(0, juiceLeft(s, SI_JUICE_BIG));   // the last drink wins
  run(s, Input{}, 2 * TICK_HZ);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, -0.6f, s.eyeExtra);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.14f, s.bodyR);

  run(s, Input{}, JUICE_TICKS);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, s.eyeExtra);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, PLAYER_RADIUS, s.bodyR);
}

// Big beside a wall grows only into the room it has: never into the wall,
// so a big player can always walk out. Stepping clear lets it finish.
static void test_big_never_grows_into_a_wall(void) {
  State s = fresh();
  standOnFlat(s);
  const int cx = (int)floorf(s.cam.px), cy = (int)floorf(s.cam.py), z = s.feetZ;
  for (int h = 0; h < 3; ++h)
    for (int dy = -1; dy <= 1; ++dy)
      TEST_ASSERT_EQUAL_INT(world::PLACE_OK, world::place(cx + 1, cy + dy, z + h, world::B_STONE));
  s.cam.px = (float)cx + 0.70f;      // 0.30 from the wall: room for 0.26, not 0.40
  take(s, SI_JUICE_BIG);
  press(s, &Input::act);
  run(s, Input{}, TICK_HZ);
  TEST_ASSERT_TRUE(s.bodyR <= 0.30f);
  TEST_ASSERT_TRUE(world::fits(s.feetZ, s.cam.px, s.cam.py, s.bodyR));
  // Walks away from the wall: the body grows the moment it has room.
  s.angle = 3.1415927f; raycast::setAngle(s.cam, s.angle);
  Input fwd; fwd.fwd = true;
  run(s, fwd, TICK_HZ / 2);
  run(s, Input{}, TICK_HZ);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.40f, s.bodyR);
}

// Bouncy juice poured on a block makes it throw the player up, again and
// again, with no harm.
static void test_bouncy_juice_bounces_the_player(void) {
  State s = fresh();
  standOnFlat(s);
  take(s, SI_JUICE_BOUNCY);
  lookDown(s, 20);
  tick(s, Input{});
  TEST_ASSERT_TRUE(s.aimValid);
  const int bx = s.aimX, by = s.aimY, bz = s.aimZ;
  press(s, &Input::act);
  TEST_ASSERT_TRUE(isBouncy(s, bx, by, bz));
  const int hp = s.hp;
  // Step onto it.
  s.cam.px = (float)bx + 0.5f; s.cam.py = (float)by + 0.5f;
  float hi = 0.0f;
  // A bounce lands and leaves in the same tick, so it is counted where the
  // fall turns into a rise.
  int launches = 0;
  float lastZ = s.footZ, lastD = 0.0f;
  for (int i = 0; i < 4 * TICK_HZ; ++i) {
    tick(s, Input{});
    const float z = s.airborne ? s.footZ : (float)s.feetZ;
    const float d = z - lastZ;
    if (d > 0.0f && lastD <= 0.0f) ++launches;
    if (d != 0.0f) lastD = d;
    lastZ = z;
    if (z - (float)(bz + 1) > hi) hi = z - (float)(bz + 1);
  }
  TEST_ASSERT_TRUE(hi > 2.5f);
  TEST_ASSERT_TRUE(launches >= 2);
  TEST_ASSERT_EQUAL_INT(hp, s.hp);
  // Mined, it is a plain block again.
  uint8_t m = 0, b = 0;
  world::mine(bx, by, bz, 1 << 20, m, b);
  tick(s, Input{});
  TEST_ASSERT_FALSE(isBouncy(s, bx, by, bz));
}

// ---- the plunger --------------------------------------------------------------------

// The plunger hits a wall five cells off and pulls the player up to it.
static void test_the_plunger_pulls_the_player_to_the_wall(void) {
  State s = fresh();
  standOnFlat(s);
  const int cx = (int)floorf(s.cam.px), cy = (int)floorf(s.cam.py), z = s.feetZ;
  for (int h = 0; h < 4; ++h)
    for (int dy = -2; dy <= 2; ++dy)
      TEST_ASSERT_EQUAL_INT(world::PLACE_OK, world::place(cx + 5, cy + dy, z + h, world::B_STONE));
  take(s, SI_PLUNGER);
  const float d0 = (float)(cx + 5) - s.cam.px;
  press(s, &Input::act);
  TEST_ASSERT_TRUE(s.grappling);
  const int hp = s.hp;
  run(s, Input{}, 3 * TICK_HZ);
  TEST_ASSERT_FALSE(s.grappling);
  const float d1 = (float)(cx + 5) - s.cam.px;
  TEST_ASSERT_TRUE(d0 > 4.0f);
  TEST_ASSERT_TRUE(d1 < 1.3f);
  TEST_ASSERT_TRUE(d1 >= s.bodyR - 0.01f);   // against it, not in it
  TEST_ASSERT_EQUAL_INT(hp, s.hp);
}

// ---- the bubble wand and the ball cannon ----------------------------------------------

// Fires a toy at a mob straight ahead and reports the biggest one-tick move
// the mob made: a shove is a cell or more at once, which no walk is.
static float shoveOf(uint8_t kind, int* hpAfter) {
  State s = fresh();
  standOnFlat(s);
  Mob& m = s.mobs[0];
  m = Mob{};
  m.alive = true; m.kind = MOB_ZOMBIE; m.hp = 40;
  m.x = s.cam.px + 2.5f; m.y = s.cam.py;
  m.z = (uint8_t)world::groundAt(m.x, m.y);
  m.bestDist = 99.0f;
  take(s, kind);
  Input act; act.act = true;
  tick(s, act);
  float most = 0.0f, px = m.x, py = m.y;
  for (int i = 0; i < 2 * TICK_HZ && m.alive; ++i) {
    tick(s, Input{});
    const float d = flatDist(px, py, m.x, m.y);
    if (d > most) most = d;
    px = m.x; py = m.y;
  }
  *hpAfter = m.hp;
  return most;
}

static void test_the_bubble_carries_a_mob_off_unhurt(void) {
  int hp = 0;
  TEST_ASSERT_TRUE(shoveOf(SI_BUBBLE_WAND, &hp) >= 1.0f);
  TEST_ASSERT_EQUAL_INT(40, hp);
}

static void test_the_ball_knocks_a_mob_back_unhurt(void) {
  int hp = 0;
  TEST_ASSERT_TRUE(shoveOf(SI_BALL_CANNON, &hp) >= 1.0f);
  TEST_ASSERT_EQUAL_INT(40, hp);
}

// The bubble wand aimed at your own feet lifts you.
static void test_a_bubble_at_your_feet_lifts_you(void) {
  State s = fresh();
  standOnFlat(s);
  take(s, SI_BUBBLE_WAND);
  lookDown(s, 120);
  tick(s, Input{});
  TEST_ASSERT_TRUE(s.aimValid);
  const float z0 = (float)s.feetZ;
  press(s, &Input::act);
  float hi = 0.0f;
  for (int i = 0; i < 2 * TICK_HZ; ++i) {
    tick(s, Input{});
    if (s.footZ - z0 > hi) hi = s.footZ - z0;
  }
  TEST_ASSERT_TRUE(hi > 2.0f);
}

// A ball that has bounced back into the player gives him a hop, no harm.
static void test_a_ball_back_at_the_player_bumps_him(void) {
  State s = fresh();
  standOnFlat(s);
  const int hp = s.hp;
  Toy& t = s.toys[0];
  t = Toy{};
  t.kind = TOY_BALL; t.life = 100; t.bounces = 1;
  t.x = s.cam.px + 0.1f; t.y = s.cam.py; t.z = (float)s.feetZ + 1.0f;
  t.vx = -0.05f;
  tick(s, Input{});
  TEST_ASSERT_TRUE(s.airborne);
  TEST_ASSERT_EQUAL_UINT16(0, s.toys[0].life);
  run(s, Input{}, TICK_HZ);
  TEST_ASSERT_EQUAL_INT(hp, s.hp);
}

// ---- waystones ------------------------------------------------------------------------

// Set one down, light it, and with a second lit one, tapping it warps there.
static void test_waystones_light_and_warp(void) {
  State s = fresh();
  standOnFlat(s);
  take(s, SI_WAYSTONE);
  lookDown(s, 20);
  tick(s, Input{});
  TEST_ASSERT_TRUE(s.aimValid && s.aimOnTop);
  press(s, &Input::act);
  TEST_ASSERT_TRUE(s.ways[0].on);
  TEST_ASSERT_FALSE(s.ways[0].lit);
  // Walk up beside it and tap: it lights. One lit stone goes nowhere.
  s.cam.px = (float)s.ways[0].x - 0.5f; s.cam.py = (float)s.ways[0].y + 0.5f;
  press(s, &Input::act);
  TEST_ASSERT_TRUE(s.ways[0].lit);
  TEST_ASSERT_EQUAL_UINT32(EV_CANT_PLACE, press(s, &Input::act) & EV_CANT_PLACE);
  // A second lit stone six cells back on the same flat square.
  const float hx = s.cam.px, hy = s.cam.py;
  Waystone& w2 = s.ways[1];
  w2.on = true; w2.lit = true;
  w2.x = (int16_t)world::wrapX((int)floorf(hx) - 6);
  w2.y = (int16_t)world::wrapY((int)floorf(hy) + 3);
  w2.z = (uint8_t)world::groundAt((float)w2.x + 0.5f, (float)w2.y + 0.5f);
  press(s, &Input::act);
  TEST_ASSERT_TRUE(flatDist(s.cam.px, s.cam.py, (float)w2.x + 0.5f, (float)w2.y + 0.5f) < 1.5f);
}

// ---- the map compass --------------------------------------------------------------------

// A tap marks a place and points there; the build key steps the target over
// what is there to point at, and comes back round.
static void test_the_map_compass_marks_and_picks(void) {
  State s = fresh();
  standOnFlat(s);
  take(s, SI_MAP_COMPASS);
  TEST_ASSERT_TRUE(hasCompass(s));
  TEST_ASSERT_EQUAL_STRING("Home", compassTargetName(s));
  lookDown(s, 20);
  tick(s, Input{});
  TEST_ASSERT_TRUE(s.aimValid);
  const int ax = s.aimX, ay = s.aimY;
  press(s, &Input::act);
  TEST_ASSERT_TRUE(s.markOn);
  TEST_ASSERT_EQUAL_STRING("Mark", compassTargetName(s));
  float x = 0, y = 0;
  compassPoint(s, x, y);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, (float)ax + 0.5f, x);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, (float)ay + 0.5f, y);
  // No bed and no portal: the build key goes Mark, Home, Mark.
  s.hasBed = false; s.portalOn = false;
  press(s, &Input::build);
  TEST_ASSERT_EQUAL_STRING("Home", compassTargetName(s));
  press(s, &Input::build);
  TEST_ASSERT_EQUAL_STRING("Mark", compassTargetName(s));
}

// ---- hats ----------------------------------------------------------------------------

// The hat box steps through the unlocked hats and back to none; every
// milestone unlocks one more, up to five.
static void test_hats_cycle_and_unlock(void) {
  State s = fresh();
  standOnFlat(s);
  take(s, SI_HAT_BOX);
  const int n = hatsUnlocked(s);
  TEST_ASSERT_TRUE(n >= 1 && n < HAT_N);
  for (int i = 1; i <= n; ++i) {
    press(s, &Input::act);
    TEST_ASSERT_EQUAL_UINT8(i, s.hat);
    TEST_ASSERT_TRUE(strlen(hatName(s.hat)) > 0);
  }
  press(s, &Input::act);
  TEST_ASSERT_EQUAL_UINT8(0, s.hat);
  TEST_ASSERT_EQUAL_STRING("", hatName(0));
  s.milestones = 0xFF;
  TEST_ASSERT_EQUAL_INT(HAT_N - 1, hatsUnlocked(s));
}

// ---- the pet rock -----------------------------------------------------------------------

// Out of the box it sits by you; walk off and it follows; get far away and it
// turns up behind you; tap again and it goes back in.
static void test_the_pet_rock_follows(void) {
  State s = fresh();
  standOnFlat(s);
  take(s, SI_PET_ROCK);
  press(s, &Input::act);
  TEST_ASSERT_TRUE(s.petOut);
  TEST_ASSERT_TRUE(flatDist(s.petX, s.petY, s.cam.px, s.cam.py) < 2.5f);
  // Five cells off: it rolls after you.
  s.cam.px = world::wrapPX(s.cam.px - 5.0f);
  run(s, Input{}, 3 * TICK_HZ);
  TEST_ASSERT_TRUE(flatDist(s.petX, s.petY, s.cam.px, s.cam.py) < 2.5f);
  TEST_ASSERT_TRUE(s.petWalk > 0.0f);
  // A warp away: it catches up at once.
  s.cam.py = world::wrapPY(s.cam.py + 40.0f);
  run(s, Input{}, 2);
  TEST_ASSERT_TRUE(flatDist(s.petX, s.petY, s.cam.px, s.cam.py) < 2.5f);
  press(s, &Input::act);
  TEST_ASSERT_FALSE(s.petOut);
}

// ---- the creation gun's modes ----------------------------------------------------------

static int countSolid(int x0, int y0, int z0, int w, int d, int h) {
  int n = 0;
  for (int z = z0; z < z0 + h; ++z)
    for (int y = y0; y < y0 + d; ++y)
      for (int x = x0; x < x0 + w; ++x) n += world::solidAt(x, y, z) ? 1 : 0;
  return n;
}

// The drop key steps the gun through Single, Line, Wall and back; the gun is
// never dropped.
static void test_the_drop_key_steps_the_gun_mode(void) {
  State s = fresh();
  standOnFlat(s);
  takeGiven(s, SI_CREATOR);
  TEST_ASSERT_EQUAL_STRING("Single", gunModeName(s.gunMode));
  press(s, &Input::drop);
  TEST_ASSERT_EQUAL_STRING("Line", gunModeName(s.gunMode));
  press(s, &Input::drop);
  TEST_ASSERT_EQUAL_STRING("Wall", gunModeName(s.gunMode));
  press(s, &Input::drop);
  TEST_ASSERT_EQUAL_STRING("Single", gunModeName(s.gunMode));
  TEST_ASSERT_TRUE(onBar(s, SI_CREATOR));
}

// Line lays five blocks in a row away from the player, Wall a 5 by 3 wall
// across the look, each from the one shot.
static void test_line_and_wall_modes_lay_their_shape(void) {
  for (int mode = GM_LINE; mode <= GM_WALL; ++mode) {
    State s = fresh();
    standOnFlat(s, 10);
    takeGiven(s, SI_CREATOR);
    s.gunMode = (uint8_t)mode;
    s.gunMat = world::B_STONE;
    lookDown(s, 20);
    tick(s, Input{});
    TEST_ASSERT_TRUE(s.aimValid && s.aimOnTop);
    const int ax = s.aimX, ay = s.aimY, z = s.aimZ + 1;
    TEST_ASSERT_EQUAL_INT(0, countSolid(ax - 1, ay - 3, z, 7, 7, 4));
    Input act; act.act = true;
    tick(s, act);
    if (mode == GM_LINE) {
      TEST_ASSERT_EQUAL_INT(5, countSolid(ax, ay, z, 5, 1, 1));
      TEST_ASSERT_EQUAL_INT(5, countSolid(ax - 1, ay - 3, z, 7, 7, 4));
    } else {
      TEST_ASSERT_EQUAL_INT(15, countSolid(ax, ay - 2, z, 1, 5, 3));
      TEST_ASSERT_EQUAL_INT(15, countSolid(ax - 1, ay - 3, z, 7, 7, 4));
    }
  }
}

// ---- the console ---------------------------------------------------------------------------

// Every toy can be given by its item id, and lands on the bar.
static void test_every_toy_can_be_given(void) {
  for (uint8_t k = SI_JUICE_SPEED; k < SI_COUNT; ++k) {
    State s = fresh();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, giveItem(s, specialId(k), 1), specialInfo(k).name);
    TEST_ASSERT_TRUE(onBar(s, k));
    TEST_ASSERT_EQUAL_UINT16(1, itemCount(s, specialId(k)));
  }
}

void setUp(void) {}
void tearDown(void) {}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_every_toy_is_sold_once);
  RUN_TEST(test_a_juice_lasts_its_time_and_the_bottle_stays);
  RUN_TEST(test_speed_juice_walks_faster);
  RUN_TEST(test_jump_juice_jumps_higher);
  RUN_TEST(test_big_and_tiny_change_the_body);
  RUN_TEST(test_big_never_grows_into_a_wall);
  RUN_TEST(test_bouncy_juice_bounces_the_player);
  RUN_TEST(test_the_plunger_pulls_the_player_to_the_wall);
  RUN_TEST(test_the_bubble_carries_a_mob_off_unhurt);
  RUN_TEST(test_the_ball_knocks_a_mob_back_unhurt);
  RUN_TEST(test_a_bubble_at_your_feet_lifts_you);
  RUN_TEST(test_a_ball_back_at_the_player_bumps_him);
  RUN_TEST(test_waystones_light_and_warp);
  RUN_TEST(test_the_map_compass_marks_and_picks);
  RUN_TEST(test_hats_cycle_and_unlock);
  RUN_TEST(test_the_pet_rock_follows);
  RUN_TEST(test_the_drop_key_steps_the_gun_mode);
  RUN_TEST(test_line_and_wall_modes_lay_their_shape);
  RUN_TEST(test_every_toy_can_be_given);
  return UNITY_END();
}
