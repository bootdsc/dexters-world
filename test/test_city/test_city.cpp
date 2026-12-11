// =============================================================================
//  test_city — Neo Tokyo and the written mission list (v4, 2026-12-03).
//  The city's towers can be climbed from the yard, the builders a bigger world
//  calls work anywhere, and the missions play in order: each from its giver,
//  the go-to kinds paid on arrival, the bring kinds paid by handing it over.
//  Host only, env native.
// =============================================================================
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include "content/tuning.h"
#include "game.h"
#include "raycast.h"
#include "world.h"

using namespace game;

void setUp(void) {}
void tearDown(void) {}

// The tower offsets from the yard centre, as world_city.inl lays them out.
static const int kTower[3][2] = { { -7, -7 }, { 7, -7 }, { -7, 7 } };

// ---- the city ----------------------------------------------------------------------

// Every cell a body can reach from (sx, sy) on foot, by the game's own step
// rule: up one, down any, headroom over the feet. reach[y][x] is the highest
// surface reached in that cell, or -1.
static int s_reach[world::H][world::W];
static void walkFrom(int sx, int sy) {
  static bool seen[world::H][world::W][world::MAX_H + 1];
  static int16_t qx[world::W * world::H * 8], qy[world::W * world::H * 8];
  static uint8_t qz[world::W * world::H * 8];
  memset(seen, 0, sizeof seen);
  for (int y = 0; y < world::H; ++y) for (int x = 0; x < world::W; ++x) s_reach[y][x] = -1;
  int head = 0, tail = 0;
  const uint8_t z0 = world::height(sx, sy);
  qx[tail] = (int16_t)sx; qy[tail] = (int16_t)sy; qz[tail++] = z0;
  seen[sy][sx][z0] = true;
  static const int d[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
  while (head < tail) {
    const int x = qx[head], y = qy[head], z = qz[head++];
    if (z > s_reach[y][x]) s_reach[y][x] = z;
    for (const auto& k : d) {
      const int nx = world::wrapX(x + k[0]), ny = world::wrapY(y + k[1]);
      const uint8_t nz = world::surfaceUnder(nx, ny, z);
      if (nz == world::NO_SURFACE || nz > world::MAX_H || seen[ny][nx][nz]) continue;
      if (tail >= (int)(sizeof qz)) continue;
      seen[ny][nx][nz] = true;
      qx[tail] = (int16_t)nx; qy[tail] = (int16_t)ny; qz[tail++] = nz;
    }
  }
}

// On today's map the town is always the city, and every tower is dark glass
// with a lit band, a sign on the yard side, and a roof the yard can walk up to.
static void test_the_city_towers_stand_and_can_be_climbed(void) {
  int cities = 0;
  for (uint32_t seed = 1; seed <= 24; ++seed) {
    world::generate(seed);
    int vx, vy;
    if (!world::villageAt(vx, vy)) continue;
    ++cities;
    TEST_ASSERT_EQUAL_INT(world::TOWN_CITY, world::townKind());
    walkFrom(vx, vy);
    for (const auto& t : kTower) {
      const int tx = world::wrapX(vx + t[0]), ty = world::wrapY(vy + t[1]);
      const int top = world::height(tx, ty);
      TEST_ASSERT_TRUE(top >= world::height(vx, vy) + 9);
      TEST_ASSERT_EQUAL_UINT8(world::B_GLASS, world::topMat(tx, ty));
      TEST_ASSERT_TRUE(world::standable(tx, ty));
      // Neon on the edge, two courses up, and some sign on the tower.
      TEST_ASSERT_EQUAL_UINT8(world::B_NEON,
                              world::blockAt(world::wrapX(tx - 2), ty, world::height(vx, vy) + 2));
      int signs = 0;
      for (int y = ty - 2; y <= ty + 2; ++y)
        for (int x = tx - 2; x <= tx + 2; ++x)
          for (int z = 0; z < top; ++z)
            if (world::blockAt(world::wrapX(x), world::wrapY(y), z) == world::B_SIGN) ++signs;
      TEST_ASSERT_TRUE(signs >= 8);
      char msg[64];
      snprintf(msg, sizeof msg, "seed %u tower %d,%d roof %d reached %d", (unsigned)seed,
               t[0], t[1], top, s_reach[ty][tx]);
      TEST_ASSERT_EQUAL_INT_MESSAGE(top, s_reach[ty][tx], msg);
    }
    // The city is lit: neon is a light source, as torches are.
    TEST_ASSERT_TRUE(world::emission(world::B_NEON) > 0);
    TEST_ASSERT_EQUAL_UINT8(0, world::emission(world::B_GLASS));
  }
  TEST_ASSERT_TRUE(cities >= 18);
}

// Every named place resolves on a city seed, and the ones the missions walk to
// can be walked to.
static void test_every_town_place_resolves(void) {
  world::generate(4242);
  int vx, vy;
  TEST_ASSERT_TRUE(world::villageAt(vx, vy));
  walkFrom(vx, vy);
  for (uint8_t p = world::PL_YARD; p < world::PL_COUNT; ++p) {
    int x = -1, y = -1, z = -1;
    TEST_ASSERT_TRUE(world::townPlace(p, x, y, z));
    TEST_ASSERT_TRUE(x >= 0 && x < world::W && y >= 0 && y < world::H);
    TEST_ASSERT_TRUE(z >= 0 && z <= world::MAX_H);
  }
  int x, y, z;
  TEST_ASSERT_FALSE(world::townPlace(world::PL_NONE, x, y, z));
  // The glyph is a lit sign panel buried under the street.
  TEST_ASSERT_TRUE(world::townPlace(world::PL_GLYPH, x, y, z));
  TEST_ASSERT_EQUAL_UINT8(world::B_SIGN, world::blockAt(x, y, z));
  TEST_ASSERT_TRUE(world::height(x, y) > z + 1);
  // The roof is the top of a tower the yard can climb.
  TEST_ASSERT_TRUE(world::townPlace(world::PL_TOWER_ROOF, x, y, z));
  TEST_ASSERT_EQUAL_INT(z, s_reach[y][x]);
  // The station's gap is next to ground he can walk to.
  TEST_ASSERT_TRUE(world::townPlace(world::PL_STATION, x, y, z));
  bool near = false;
  for (int dy = -3; dy <= 3; ++dy)
    for (int dx = -3; dx <= 3; ++dx)
      if (s_reach[world::wrapY(y + dy)][world::wrapX(x + dx)] >= 0) near = true;
  TEST_ASSERT_TRUE(near);
}

// The builders the bigger-world job calls: a plain village and a second city
// anywhere there is room, neither taking over as the run's town.
static void test_the_builders_place_a_village_and_a_city_anywhere(void) {
  // A full map has trees and ruins nearly everywhere; the builders refuse
  // those, so the test looks for any clear site away from the town.
  int villages = 0, cities = 0;
  for (uint32_t seed = 1; seed <= 12; ++seed) {
    int vx, vy;
    for (int kind = 0; kind < 2; ++kind) {
      world::generate(seed);
      if (!world::villageAt(vx, vy)) break;
      bool done = false;
      for (int cy = 0; cy < world::H && !done; cy += 2)
        for (int cx = 0; cx < world::W && !done; cx += 2) {
          const int ddx = abs(world::wrapX(cx - vx + world::W / 2) - world::W / 2);
          const int ddy = abs(world::wrapY(cy - vy + world::H / 2) - world::H / 2);
          if (ddx < 22 && ddy < 22) continue;
          const int freeBefore = world::marksFree();
          if (kind == 0 ? !world::buildVillage(cx, cy, seed, 12)
                        : !world::buildNeoTokyo(cx, cy, seed, 12, false)) continue;
          // The markers it takes come from the pool the player builds from:
          // the plain village takes about 550, the city about 750.
          TEST_ASSERT_TRUE(freeBefore - world::marksFree() <= (kind == 0 ? 700 : 900));
          done = true;
          int structure = 0, glass = 0;
          for (int y = cy - 10; y <= cy + 10; ++y)
            for (int x = cx - 10; x <= cx + 10; ++x) {
              const uint8_t t = world::topMat(world::wrapX(x), world::wrapY(y));
              if (world::isStructure(t)) ++structure;
              if (t == world::B_GLASS) ++glass;
            }
          TEST_ASSERT_TRUE(structure >= 10);
          if (kind == 1) TEST_ASSERT_TRUE(glass >= 3 * 25);
          int ax, ay;
          TEST_ASSERT_TRUE(world::villageAt(ax, ay));
          TEST_ASSERT_EQUAL_INT(vx, ax);
          TEST_ASSERT_EQUAL_INT(vy, ay);
          TEST_ASSERT_EQUAL_INT(world::TOWN_CITY, world::townKind());
        }
      if (done) ++(kind == 0 ? villages : cities);
    }
  }
  char msg[48];
  snprintf(msg, sizeof msg, "villages %d cities %d of 12", villages, cities);
  TEST_ASSERT_TRUE_MESSAGE(villages >= 3 && cities >= 3, msg);
}

// ---- the missions -----------------------------------------------------------------

static State fresh(uint32_t seed = 4242) {
  raycast::init();
  tuneReset();
  State s;
  begin(s, seed);
  return s;
}

static void pastIntro(State& s) {
  Input none;
  const float px = s.cam.px, py = s.cam.py;
  s.cam.px = world::W / 2 + 0.5f;
  s.cam.py = world::H / 2 + 0.5f;
  for (int t = 0; t < 30 * TICK_HZ && (s.introStep < INTRO_LINES || s.chatGap); ++t)
    tick(s, none);
  TEST_ASSERT_EQUAL_UINT8(INTRO_LINES, s.introStep);
  s.cam.px = px;
  s.cam.py = py;
}

// Stands next to villager `who`, every other one sent off, until he speaks.
static uint32_t talkTo(State& s, int who, int& line, int maxTicks = 20 * TICK_HZ) {
  Input none;
  line = -1;
  for (int i = 0; i < VILLAGERS; ++i)
    if (i != who) { s.villagers[i].x = 3.5f; s.villagers[i].y = 3.5f; }
  for (int t = 0; t < maxTicks; ++t) {
    const Villager& v = s.villagers[who];
    s.cam.px = v.x + 0.9f;
    s.cam.py = v.y;
    const uint32_t ev = tick(s, none);
    const ChatLine& c = s.chat[CHAT_LINES - 1];
    if (c.ticks == CHAT_SHOW && c.who == who) { line = c.line; return ev; }
  }
  return 0;
}

// Puts him standing at (x, y) on whatever is there.
static void standAt(State& s, int x, int y) {
  s.cam.px = (float)x + 0.5f;
  s.cam.py = (float)y + 0.5f;
  s.feetZ = world::height(x, y);
  s.footZ = (float)s.feetZ;
  s.cam.z = (float)s.feetZ + raycast::EYE;
  s.airborne = false;
}

// Takes the mission at missionStep from its giver.
static void takeMission(State& s) {
  const int g = missionGiver(s.missionStep);
  int line;
  const uint32_t ev = talkTo(s, g, line);
  char msg[64];
  snprintf(msg, sizeof msg, "mission %d giver %d line %d quest %d", s.missionStep, g, line, s.quest);
  TEST_ASSERT_TRUE_MESSAGE(ev & EV_QUEST, msg);
  TEST_ASSERT_EQUAL_UINT8(MISSION_Q0 + s.missionStep, s.quest);
  TEST_ASSERT_EQUAL_UINT8(g, s.questGiver);
  TEST_ASSERT_EQUAL_INT(questInfo(s.quest).offerLine, line);
}

// The default is the written list, the same in every world, from the giver
// the list names; anyone else sends him to that giver.
static void test_the_first_mission_comes_from_its_giver(void) {
  State s = fresh();
  TEST_ASSERT_FALSE(s.randomJobs);
  TEST_ASSERT_EQUAL_UINT8(0, s.missionStep);
  TEST_ASSERT_EQUAL_STRING("Ken", villagerName(0));
  TEST_ASSERT_EQUAL_STRING("CEO", villagerName(3));
  TEST_ASSERT_EQUAL_UINT8(LOOK_COMPANY, s.villagers[0].look);
  TEST_ASSERT_EQUAL_UINT8(LOOK_CEO, s.villagers[3].look);
  pastIntro(s);
  int line;
  talkTo(s, 2, line);
  TEST_ASSERT_EQUAL_STRING("See Ken for a job.", chatText((uint8_t)line));
  TEST_ASSERT_EQUAL_UINT8(QUEST_NONE, s.quest);
  talkTo(s, 0, line);
  TEST_ASSERT_EQUAL_UINT8(MISSION_Q0, s.quest);
  TEST_ASSERT_EQUAL_STRING("Bring me 8 wood.", chatText((uint8_t)line));
  TEST_ASSERT_EQUAL_STRING("Gather wood", questText(s));
  // A giver who is gone hands his job to whoever is near.
  State t = fresh();
  pastIntro(t);
  t.villagers[0].alive = false;
  talkTo(t, 1, line);
  TEST_ASSERT_EQUAL_UINT8(MISSION_Q0, t.quest);
  TEST_ASSERT_EQUAL_UINT8(1, t.questGiver);
}

// Every mission in order, each done the way its kind asks, paid, and the next
// one offered by its own giver.
static void test_the_missions_play_in_order(void) {
  State s = fresh();
  pastIntro(s);
  s.maxHp = s.hp = 5000;
  Input none;
  for (int m = 0; m < missionCount(); ++m) {
    TEST_ASSERT_EQUAL_UINT8(m, s.missionStep);
    s.phaseTick = 0;   // keep it morning: a dusk warning is not a job offer
    takeMission(s);
    const QuestInfo& q = questInfo(s.quest);
    TEST_ASSERT_FALSE(questComplete(s));
    const uint32_t before = s.points;
    switch (q.kind) {
      case QK_GATHER: case QK_BRING:
        if (q.mat < world::B_ITEMS) s.inv[q.mat] = 0;
        {
          char msg[96];
          int used = 0;
          for (int i = 0; i < SLOT_N; ++i) used += s.slot[i] != SLOT_EMPTY;
          snprintf(msg, sizeof msg, "mission %d item %d slots %d %d %d %d %d %d %d %d %d %d", m, q.mat, s.slot[0], s.slot[1], s.slot[2], s.slot[3], s.slot[4], s.slot[5], s.slot[6], s.slot[7], s.slot[8], s.slot[9]);
          // A full bar by the end of the list: he puts away a stack of blocks
          // from an earlier job, as a player would.
          for (int i = 0; i < SLOT_N && used == SLOT_N && q.mat >= world::B_ITEMS; ++i)
            if (s.slot[i] < world::B_ITEMS && s.slot[i] != world::B_TORCH) {
              s.inv[s.slot[i]] = 0;
              s.slot[i] = SLOT_EMPTY;
              --used;
            }
          TEST_ASSERT_EQUAL_INT_MESSAGE(q.need, giveItem(s, q.mat, q.need), msg);
        }
        break;
      case QK_BUILD:   s.missionTally = q.need; break;
      case QK_DEFEAT:  s.mobsDefeated += q.need; break;
      case QK_SURVIVE: s.nightsSurvived += q.need; break;
      case QK_GOTO:    break;
      default: TEST_FAIL_MESSAGE("a mission kind the test does not know");
    }
    if (q.kind == QK_GOTO) {
      // Go there: the roof and the far tower by standing on them, the
      // glyph by digging down to it.
      int x, y, z;
      if (s.goalX < 0) TEST_FAIL_MESSAGE("a go-to mission with no place");
      x = s.goalX; y = s.goalY; z = s.goalZ;
      uint8_t dm, db;
      for (int k = 0; k < 40 && world::height(x, y) > z + 1; ++k) world::mineTop(x, y, 100000, dm, db);
      standAt(s, x, y);
      const uint32_t ev = tick(s, none);
      TEST_ASSERT_TRUE_MESSAGE(ev & EV_QUEST, "not paid on arrival");
    } else {
      tick(s, none);
      TEST_ASSERT_TRUE(questComplete(s));
      int line;
      const uint32_t ev = talkTo(s, s.questGiver, line);
      TEST_ASSERT_TRUE(ev & EV_QUEST);
      TEST_ASSERT_EQUAL_STRING("Thanks! Take this.", chatText((uint8_t)line));
    }
    TEST_ASSERT_EQUAL_UINT32(before + q.points, s.points);
    TEST_ASSERT_EQUAL_UINT8(QUEST_NONE, s.quest);
    TEST_ASSERT_EQUAL_UINT8(m + 1, s.missionStep);
    TEST_ASSERT_TRUE(itemCount(s, q.item) >= q.itemN || q.item == ITEM_NONE);
  }
  // The list is done: no more jobs, no crash, small talk again.
  int line;
  talkTo(s, 0, line);
  TEST_ASSERT_EQUAL_UINT8(QUEST_NONE, s.quest);
  TEST_ASSERT_TRUE(line >= INTRO_LINES);
}

// Going to the CEO's tower: standing at its foot is not the roof; the roof is.
// The compass points at the goal while the mission is on.
static void test_go_to_the_roof_pays_only_on_the_roof(void) {
  State s = fresh();
  pastIntro(s);
  s.missionStep = 9;
  takeMission(s);
  TEST_ASSERT_EQUAL_UINT8(QK_GOTO, questInfo(s.quest).kind);
  int x, y, z;
  TEST_ASSERT_TRUE(world::townPlace(world::PL_TOWER_ROOF, x, y, z));
  TEST_ASSERT_EQUAL_INT(x, s.goalX);
  TEST_ASSERT_EQUAL_INT(y, s.goalY);
  TEST_ASSERT_EQUAL_INT(z, s.goalZ);
  TEST_ASSERT_TRUE(homeDistance(s) > 3.0f);
  Input none;
  // At the foot of the tower, inside the reach but on the street.
  standAt(s, world::wrapX(x + 3), y);
  TEST_ASSERT_TRUE(world::height(world::wrapX(x + 3), y) < z);
  for (int t = 0; t < 10; ++t) TEST_ASSERT_FALSE(tick(s, none) & EV_QUEST);
  TEST_ASSERT_EQUAL_UINT8(MISSION_Q0 + 9, s.quest);
  // On the roof.
  standAt(s, x, y);
  TEST_ASSERT_TRUE(homeDistance(s) < 0.1f);
  const uint16_t had = s.inv[world::B_DIAMOND];
  TEST_ASSERT_TRUE(tick(s, none) & EV_QUEST);
  TEST_ASSERT_EQUAL_UINT8(10, s.missionStep);
  TEST_ASSERT_EQUAL_UINT16(had + 1, s.inv[world::B_DIAMOND]);
}

// The glyph under the stall: standing on the street over it is not finding
// it; dug down to it is.
static void test_the_glyph_is_found_by_digging(void) {
  State s = fresh();
  pastIntro(s);
  s.missionStep = 5;
  takeMission(s);
  const int x = s.goalX, y = s.goalY, z = s.goalZ;
  TEST_ASSERT_EQUAL_UINT8(world::B_SIGN, world::blockAt(x, y, z));
  Input none;
  standAt(s, x, y);
  for (int t = 0; t < 10; ++t) TEST_ASSERT_FALSE(tick(s, none) & EV_QUEST);
  uint8_t dm, db;
  for (int k = 0; k < 40 && world::height(x, y) > z + 1; ++k) world::mineTop(x, y, 100000, dm, db);
  TEST_ASSERT_EQUAL_INT(z + 1, world::height(x, y));
  standAt(s, x, y);
  TEST_ASSERT_TRUE(tick(s, none) & EV_QUEST);
  TEST_ASSERT_EQUAL_UINT8(6, s.missionStep);
}

// Bringing: iron to the CEO is taken from the bar and paid with the sword;
// the party apples are taken as goods.
static void test_bring_takes_the_items(void) {
  State s = fresh();
  pastIntro(s);
  s.missionStep = 6;
  takeMission(s);
  TEST_ASSERT_EQUAL_UINT8(QK_BRING, questInfo(s.quest).kind);
  TEST_ASSERT_EQUAL_INT(2, giveItem(s, world::B_IRON, 2));
  Input none;
  tick(s, none);
  TEST_ASSERT_FALSE(questComplete(s));
  int line;
  talkTo(s, 3, line);
  TEST_ASSERT_EQUAL_STRING("Not done yet. Go on!", chatText((uint8_t)line));
  TEST_ASSERT_EQUAL_INT(1, giveItem(s, world::B_IRON, 1));
  tick(s, none);
  TEST_ASSERT_TRUE(questComplete(s));
  talkTo(s, 3, line);
  TEST_ASSERT_EQUAL_UINT8(7, s.missionStep);
  TEST_ASSERT_EQUAL_UINT16(0, s.inv[world::B_IRON]);
  TEST_ASSERT_EQUAL_UINT16(1, itemCount(s, toolId(TK_SWORD, TT_IRON)));

  s.missionStep = 11;
  takeMission(s);
  TEST_ASSERT_EQUAL_INT(5, giveItem(s, ITEM_APPLE, 5));
  tick(s, none);
  TEST_ASSERT_TRUE(questComplete(s));
  talkTo(s, 3, line);
  TEST_ASSERT_EQUAL_UINT8(12, s.missionStep);
  TEST_ASSERT_EQUAL_UINT16(1, itemCount(s, ITEM_APPLE));
}

// Building: blocks count only if they are the right block, put down in the
// right place. Torches for the yard count in the yard and not out of town.
static void test_build_counts_the_right_blocks_in_the_right_place(void) {
  State s = fresh();
  pastIntro(s);
  s.missionStep = 1;
  takeMission(s);
  TEST_ASSERT_EQUAL_UINT8(QK_BUILD, questInfo(s.quest).kind);
  for (int i = 0; i < VILLAGERS; ++i) s.villagers[i].alive = false;
  Input none, build;
  build.build = true;
  // Look down at the ground in front of him and put down whatever is held.
  auto placeSome = [&](uint8_t mat) {
    giveItem(s, mat, 8);
    for (int i = 0; i < SLOT_N; ++i) if (s.slot[i] == mat) selectSlot(s, i);
    s.pitch = -30.0f * raycast::VIEW_SCALE;
    raycast::setPitch(s.cam, (int)(s.pitch + 0.5f));
    uint32_t placed = 0;
    for (int a = 0; a < 8; ++a) {
      s.angle = (float)a * 0.785398f;
      raycast::setAngle(s.cam, s.angle);
      tick(s, none);
      if (tick(s, build) & EV_PLACE) ++placed;
    }
    return placed;
  };
  int vx, vy;
  TEST_ASSERT_TRUE(world::villageAt(vx, vy));
  standAt(s, vx, vy);
  // Dirt is not planks.
  TEST_ASSERT_TRUE(placeSome(world::B_DIRT) >= 1);
  TEST_ASSERT_EQUAL_UINT16(0, s.missionTally);
  standAt(s, world::wrapX(vx + 2), vy);
  const uint32_t planks = placeSome(world::B_PLANK);
  TEST_ASSERT_TRUE(planks >= 1);
  TEST_ASSERT_EQUAL_UINT16(planks, s.missionTally);

  // The yard's torches.
  s.quest = QUEST_NONE;
  s.missionStep = 2;
  s.villagers[2].alive = true;
  takeMission(s);
  for (int i = 0; i < VILLAGERS; ++i) s.villagers[i].alive = false;
  TEST_ASSERT_EQUAL_UINT16(0, s.missionTally);
  // Out of town: none of them count.
  standAt(s, world::wrapX(vx + 40), world::wrapY(vy + 40));
  placeSome(world::B_TORCH);
  TEST_ASSERT_EQUAL_UINT16(0, s.missionTally);
  standAt(s, world::wrapX(vx - 2), world::wrapY(vy + 1));
  TEST_ASSERT_TRUE(placeSome(world::B_TORCH) >= 1);
  TEST_ASSERT_TRUE(s.missionTally >= 1);
}

// The random chains stay as a world option, off by default.
static void test_random_jobs_are_an_option(void) {
  TEST_ASSERT_FALSE(randomJobsDefault());
  setRandomJobs(true);
  State s = fresh();
  setRandomJobs(false);
  TEST_ASSERT_TRUE(s.randomJobs);
  pastIntro(s);
  int line;
  talkTo(s, 2, line);
  TEST_ASSERT_EQUAL_UINT8(2 * QUESTS_PER, s.quest);
  TEST_ASSERT_EQUAL_UINT8(0, s.missionStep);
  State t = fresh();
  TEST_ASSERT_FALSE(t.randomJobs);
}

// Every mission is well formed: a giver, an offer line that fits, a short HUD
// text, a reward that exists, and a place for the kinds that need one.
static void test_every_mission_is_well_formed(void) {
  world::generate(4242);
  for (int m = 0; m < missionCount(); ++m) {
    const QuestInfo& q = questInfo((uint8_t)(MISSION_Q0 + m));
    TEST_ASSERT_TRUE(missionGiver(m) < VILLAGERS);
    TEST_ASSERT_TRUE(q.kind < QK_COUNT);
    TEST_ASSERT_TRUE(q.need > 0);
    TEST_ASSERT_TRUE(q.offerLine < chatLineCount());
    TEST_ASSERT_TRUE(strlen(chatText(q.offerLine)) <= 20);
    TEST_ASSERT_TRUE(strlen(q.hud) > 0 && strlen(q.hud) <= 16);
    TEST_ASSERT_TRUE(q.item == ITEM_NONE || q.item < world::B_ITEMS || isTool(q.item) ||
                     isGood(q.item));
    for (int n = 0; n < m; ++n)
      TEST_ASSERT_TRUE(questInfo((uint8_t)(MISSION_Q0 + n)).offerLine != q.offerLine);
  }
  TEST_ASSERT_TRUE(MISSION_Q0 + missionCount() < QUEST_NONE);
}

// The city is built of placed-material markers, from the same pool of 4096
// the player's own blocks come from. Trees and ruins take most of it already;
// after the city, seeds 1 to 12 left 1055 to 1776, and the secret shop room
// takes about 200 more: 843 to 1575 (2026-12-03). A floor, so a bigger city
// does not quietly take the player's building room.
static void test_the_city_leaves_room_to_build(void) {
  int worst = 1 << 30;
  for (uint32_t seed = 1; seed <= 12; ++seed) {
    world::generate(seed);
    const int f = world::marksFree();
    if (f < worst) worst = f;
  }
  TEST_ASSERT_TRUE(worst >= 800);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_the_city_leaves_room_to_build);
  RUN_TEST(test_the_city_towers_stand_and_can_be_climbed);
  RUN_TEST(test_every_town_place_resolves);
  RUN_TEST(test_the_builders_place_a_village_and_a_city_anywhere);
  RUN_TEST(test_the_first_mission_comes_from_its_giver);
  RUN_TEST(test_the_missions_play_in_order);
  RUN_TEST(test_go_to_the_roof_pays_only_on_the_roof);
  RUN_TEST(test_the_glyph_is_found_by_digging);
  RUN_TEST(test_bring_takes_the_items);
  RUN_TEST(test_build_counts_the_right_blocks_in_the_right_place);
  RUN_TEST(test_random_jobs_are_an_option);
  RUN_TEST(test_every_mission_is_well_formed);
  return UNITY_END();
}
