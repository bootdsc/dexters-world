// The console's keepwalk (WORKLIST 17) and the game on a big world's window.
#include <stdio.h>
#include <unity.h>

#include <math.h>
#include <string.h>

#include "game.h"
#include "raycast.h"
#include "world.h"

using namespace game;

static State freshRun(uint32_t seed = 4242) {
  raycast::init();
  State s;
  begin(s, seed);
  s.maxHp = 5000; s.hp = 5000;
  return s;
}

static void ticks(State& s, const Input& in, int n) {
  for (int i = 0; i < n; ++i) tick(s, in);
}

// Nothing about: no mob or villager pushes him off his line.
static void quiet(State& s) {
  for (int i = 0; i < MAX_MOBS; ++i) s.mobs[i].alive = false;
  for (int i = 0; i < VILLAGERS; ++i) s.villagers[i].alive = false;
}

// Stands him facing +x one cell in from the west end of a flat open patch w by
// h cells, all at one height with nothing on it, at its middle row.
static bool flatPatch(State& s, int w, int h) {
  const int N = world::W;
  for (int y = 2; y + h < N - 2; ++y)
    for (int x = 2; x + w < N - 2; ++x) {
      const uint8_t g = world::height(x, y);
      bool ok = true;
      for (int j = 0; j < h && ok; ++j)
        for (int i = 0; i < w && ok; ++i) {
          const int cx = x + i, cy = y + j;
          ok = world::height(cx, cy) == g && !world::hasSlab(cx, cy)
               && world::canEnter(g, cx, cy) && !world::isStructure(world::topMat(cx, cy));
        }
      if (!ok) continue;
      if (!teleport(s, (float)x + 1.5f, (float)y + (float)(h / 2) + 0.5f)) return false;
      quiet(s);
      s.angle = 0.0f; raycast::setAngle(s.cam, s.angle);
      return true;
    }
  return false;
}

// A run with such a patch: the first seed from 4242 on that has one.
static State arenaRun(int w, int h) {
  for (uint32_t seed = 4242; seed < 4242 + 64; ++seed) {
    State s = freshRun(seed);
    if (flatPatch(s, w, h)) return s;
  }
  // No seed has one (a town can take the open ground): level one on the first,
  // down to the lowest column only, since mining needs no marker and a town can
  // leave the marker pool too short to place dirt.
  State s = freshRun(4242);
  // The first spot with no slab over it: a tree's leaf ring is not mined by mineTop.
  int x0 = -1, y0 = -1;
  for (int y = 4; y + h + 4 < world::H && x0 < 0; ++y)
    for (int x = 4; x + w + 4 < world::W && x0 < 0; ++x) {
      bool clear = true;
      for (int j = -1; j <= h && clear; ++j)
        for (int i = -1; i <= w && clear; ++i) clear = !world::hasSlab(x + i, y + j);
      if (clear) { x0 = x; y0 = y; }
    }
  if (x0 < 0) TEST_FAIL_MESSAGE("no slab-free spot to level");
  int g = 255;
  for (int j = -1; j <= h; ++j)
    for (int i = -1; i <= w; ++i)
      if (world::height(x0 + i, y0 + j) < g) g = world::height(x0 + i, y0 + j);
  for (int j = -1; j <= h; ++j)
    for (int i = -1; i <= w; ++i) {
      const int cx = x0 + i, cy = y0 + j;
      uint8_t dm, db;
      for (int k = 0; k < 64; ++k) {
        if (world::height(cx, cy) > g) world::mineTop(cx, cy, 100000, dm, db);
        else break;
      }
    }
  // Its floor may be pavement, which flatPatch refuses; stand him on it here.
  if (teleport(s, (float)x0 + 1.5f, (float)y0 + (float)(h / 2) + 0.5f)) {
    quiet(s);
    s.angle = 0.0f; raycast::setAngle(s.cam, s.angle);
    return s;
  }
  TEST_FAIL_MESSAGE("no flat patch, and levelling one failed");
  return State();
}

// A wall three high across the way: it turns, walks along it, and once past
// its end turns back to the heading it was started on and goes on.
static void test_keepwalk_turns_at_a_wall_and_back(void) {
  State s = arenaRun(12, 11);
  const int px = (int)s.cam.px, py = (int)s.cam.py;
  const int wallX = px + 3;
  for (int y = py - 2; y <= py + 2; ++y)
    for (int k = 0; k < 3; ++k) world::place(wallX, y, world::B_STONE);
  keepWalkStart(s);
  const Input none;
  bool turned = false;
  for (int i = 0; i < 6 * TICK_HZ && s.keepWalk; ++i) {
    tick(s, none);
    quiet(s);
    if (s.kwTurns) turned = true;
    // Never through the wall.
    if ((int)s.cam.px == wallX)
      TEST_ASSERT_TRUE((int)s.cam.py < py - 2 || (int)s.cam.py > py + 2);
    if (turned && s.kwTurns == 0 && s.cam.px > (float)wallX + 1.5f) break;
  }
  TEST_ASSERT_TRUE(s.keepWalk);
  TEST_ASSERT_TRUE(turned);
  TEST_ASSERT_EQUAL_UINT8(0, s.kwTurns);           // back on its first heading
  TEST_ASSERT_TRUE(s.cam.px > (float)wallX + 1.5f); // and past the wall
  TEST_ASSERT_TRUE(s.kwCells >= 4);
}

// A single block is stepped up without stopping.
static void test_keepwalk_climbs_a_single_block(void) {
  State s = arenaRun(12, 7);
  const int px = (int)s.cam.px, py = (int)s.cam.py;
  for (int y = py - 2; y <= py + 2; ++y) world::place(px + 2, y, world::B_PLANK);
  keepWalkStart(s);
  ticks(s, Input(), 2 * TICK_HZ);
  TEST_ASSERT_TRUE(s.keepWalk);
  TEST_ASSERT_TRUE(s.cam.px > (float)(px + 3));
}

// Any movement key of his stops it, and he keeps facing the way it went.
static void test_keepwalk_stops_on_any_movement_key(void) {
  for (int k = 0; k < 5; ++k) {
    State s = arenaRun(12, 7);
    keepWalkStart(s);
    ticks(s, Input(), 10);
    TEST_ASSERT_TRUE(s.keepWalk);
    const float facing = s.angle;
    Input in;
    if (k == 0) in.fwd = true;
    if (k == 1) in.back = true;
    if (k == 2) in.left = true;
    if (k == 3) in.right = true;
    if (k == 4) in.jump = true;
    tick(s, in);
    TEST_ASSERT_FALSE(s.keepWalk);
    if (k != 2 && k != 3) TEST_ASSERT_FLOAT_WITHIN(0.001f, facing, s.angle);
    // Stopped, with no key held, he stands (a jump lands first).
    ticks(s, Input(), TICK_HZ);
    TEST_ASSERT_FALSE(s.airborne);
    const float x = s.cam.px, y = s.cam.py;
    ticks(s, Input(), 30);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, x, s.cam.px);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, y, s.cam.py);
  }
}

// The HUD line: time, cells, and the lap once the start column comes round.
static void test_keepwalk_line_and_the_lap(void) {
  State s = freshRun();
  keepWalkStart(s);
  s.kwTicks = 75 * TICK_HZ;
  s.kwCells = 300;
  char buf[48];
  keepWalkLine(s, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("Walk 1:15  300 cells", buf);

  // Nearly a whole world along x: the next steps bring the start round.
  s = freshRun();
  s.angle = 0.0f; raycast::setAngle(s.cam, s.angle);
  keepWalkStart(s);
  s.kwDX = (float)world::worldCells() - 0.05f;
  tick(s, Input());
  int i = 0;
  while (s.kwLaps == 0 && i++ < TICK_HZ) tick(s, Input());
  TEST_ASSERT_EQUAL_UINT16(1, s.kwLaps);
  keepWalkLine(s, buf, sizeof buf);
  TEST_ASSERT_NOT_NULL(strstr(buf, "lap 1"));
}

// On a big world the window follows him: the world position runs on past the
// 96 cells the window holds, and a teleport lands at the world cell asked for.
static void test_a_big_world_follows_the_player(void) {
  world::setNextSize(world::WS_MEDIUM);
  State s = freshRun(777);
  TEST_ASSERT_TRUE(world::windowed());
  TEST_ASSERT_EQUAL_INT(256, world::worldCells());
  // On the meadow north-west of the lake, facing east along open ground.
  TEST_ASSERT_TRUE(teleportWorld(s, 88.5f, 78.5f));
  TEST_ASSERT_INT_WITHIN(2, 88, (int)world::worldPX(s.cam.px));
  TEST_ASSERT_INT_WITHIN(2, 78, (int)world::worldPY(s.cam.py));
  s.angle = 0.0f; raycast::setAngle(s.cam, s.angle);
  const float startW = world::worldPX(s.cam.px);
  keepWalkStart(s);
  // Fifteen seconds: far enough to leave the window, and short of half the
  // 256-cell world, past which the short way round runs the other way.
  ticks(s, Input(), 15 * TICK_HZ);
  TEST_ASSERT_TRUE(s.keepWalk);
  TEST_ASSERT_TRUE(s.kwCells > 60);
  TEST_ASSERT_TRUE(fabsf(s.kwDX) < 120.0f);
  // Moved well past the window's own half width, in world cells, and the
  // world position agrees with the distance kept.
  const float far = fabsf(s.kwDX) > fabsf(s.kwDY) ? fabsf(s.kwDX) : fabsf(s.kwDY);
  TEST_ASSERT_TRUE(far > 48.0f);
  TEST_ASSERT_FLOAT_WITHIN(0.5f, s.kwDX, world::worldDelta(startW, world::worldPX(s.cam.px)));
  world::setNextSize(world::WS_SMALL);
  world::generate(7);
}

// The lands of a big world (2026-12-11): one of each, round the lake in the
// middle. On a Large world, whatever the seed: the snow land is north, the
// desert east, the forest south, the lava land west, the lake in the middle
// with its island, the cloud banks over the meadow's north-east. Lava has
// pools and no leaves, snow is snow and ice, the desert sand and red rock, the
// forest leaves, the lake water. The start is on the meadow, and Small has no
// lands at all.
struct LandAt { uint8_t want; float dx, dy; };
static const LandAt kLands[] = {
  { world::KD_ICE, 0.0f, -224.0f },   { world::KD_DESERT, 224.0f, 0.0f },
  { world::KD_WOODS, 0.0f, 224.0f },  { world::KD_LAVA, -224.0f, 0.0f },
  { world::KD_LAKE, 12.0f, 0.0f },    { world::KD_CLOUD, 50.0f, -50.0f },
};

static void test_climate_kingdoms(void) {
  int lavaPools = 0, lavaLeaves = 0, lavaRock = 0, iceCells = 0, iceSnow = 0, cloudSlabs = 0;
  int sand = 0, desert = 0, leaves = 0, water = 0, isle = 0;
  for (uint32_t seed = 1; seed <= 6; ++seed) {
    world::setNextSize(world::WS_LARGE);
    State s = freshRun(seed);
    const float mid = (float)(world::worldCells() / 2) + 0.5f;
    TEST_ASSERT_EQUAL_UINT8(world::KD_NONE,
                            world::kingdomAt((int)s.cam.px, (int)s.cam.py));
    for (const LandAt& at : kLands) {
      TEST_ASSERT_TRUE(teleportWorld(s, mid + at.dx, mid + at.dy));
      char msg[64];
      snprintf(msg, sizeof msg, "seed %u, land %d", (unsigned)seed, (int)at.want);
      // The cloud banks have gaps; the others are where they are for certain.
      if (at.want != world::KD_CLOUD)
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(at.want, world::kingdomAt(world::W / 2, world::H / 2), msg);
      for (int y = 8; y < world::H - 8; ++y)
        for (int x = 8; x < world::W - 8; ++x) {
          const uint8_t k = world::kingdomAt(x, y);
          const uint8_t m = world::topMat(x, y);
          if (k == world::KD_LAVA) {
            if (m == world::B_LAVA) ++lavaPools;
            if (m == world::B_LEAVES) ++lavaLeaves;
            if (m == world::B_BASALT || m == world::B_MAGMA) ++lavaRock;
          } else if (k == world::KD_ICE && !world::isStructure(m)) {
            ++iceCells;
            if (m == world::B_SNOW || m == world::B_ICE || m == world::B_STONE) ++iceSnow;
          } else if (k == world::KD_CLOUD && world::slabTop(x, y) > world::GROUND + 10) {
            ++cloudSlabs;
          } else if (k == world::KD_DESERT && !world::isStructure(m)) {
            ++desert;
            if (m == world::B_SAND) ++sand;
          } else if (k == world::KD_WOODS) {
            if (m == world::B_LEAVES) ++leaves;
          } else if (k == world::KD_LAKE) {
            if (m == world::B_WATER) ++water; else ++isle;
          }
        }
    }
  }
  world::setNextSize(world::WS_SMALL);
  world::generate(7);
  TEST_ASSERT_TRUE(lavaPools > 200);
  TEST_ASSERT_EQUAL_INT(0, lavaLeaves);
  TEST_ASSERT_TRUE(lavaRock > 2000);
  TEST_ASSERT_TRUE(iceCells > 0);
  TEST_ASSERT_TRUE(iceSnow * 10 >= iceCells * 9);
  TEST_ASSERT_TRUE(cloudSlabs > 20);
  TEST_ASSERT_TRUE(sand * 10 >= desert * 8);
  printf("lands: lava pools %d rock %d, ice %d of %d, clouds %d, sand %d of %d, leaves %d, water %d, isle %d\n",
         lavaPools, lavaRock, iceSnow, iceCells, cloudSlabs, sand, desert, leaves, water, isle);
  TEST_ASSERT_TRUE(leaves > 200);
  TEST_ASSERT_TRUE(water > 2000);
  TEST_ASSERT_TRUE(isle > 20);
  for (int y = 0; y < world::H; ++y)
    for (int x = 0; x < world::W; ++x)
      TEST_ASSERT_EQUAL_UINT8(world::KD_NONE, world::kingdomAt(x, y));
}

// Walking into one says which, and water is waded slowly.
static void test_entering_a_kingdom_says_so(void) {
  world::setNextSize(world::WS_LARGE);
  State s = freshRun(3);
  const float mid = (float)(world::worldCells() / 2) + 0.5f;
  for (const LandAt& at : kLands) {
    if (at.want == world::KD_CLOUD) continue;
    TEST_ASSERT_TRUE(teleportWorld(s, mid + at.dx, mid + at.dy));
    s.kingdom = world::KD_NONE;
    tick(s, Input());
    TEST_ASSERT_EQUAL_UINT8(at.want, s.kingdom);
  }
  // In the lake: he stands on water, a block below the bank, and a second of
  // walking covers a good deal less than it does on land.
  TEST_ASSERT_TRUE(teleportWorld(s, mid + 12.0f, mid));
  ticks(s, Input(), 30);
  TEST_ASSERT_TRUE(world::isWater(world::blockAt((int)s.cam.px, (int)s.cam.py, (int)s.feetZ - 1)));
  TEST_ASSERT_EQUAL_INT(world::GROUND - 1, (int)s.feetZ);
  s.angle = 0.0f; raycast::setAngle(s.cam, s.angle);
  Input fwd; fwd.fwd = true;
  const float x0 = s.cam.px;
  ticks(s, fwd, TICK_HZ);
  const float wet = s.cam.px - x0;
  TEST_ASSERT_TRUE(wet > 1.0f && wet < 4.5f);
  world::setNextSize(world::WS_SMALL);
  world::generate(7);
}

void runKeepWalkTests() {
  RUN_TEST(test_keepwalk_turns_at_a_wall_and_back);
  RUN_TEST(test_keepwalk_climbs_a_single_block);
  RUN_TEST(test_keepwalk_stops_on_any_movement_key);
  RUN_TEST(test_keepwalk_line_and_the_lap);
  RUN_TEST(test_a_big_world_follows_the_player);
  RUN_TEST(test_climate_kingdoms);
  RUN_TEST(test_entering_a_kingdom_says_so);
}
