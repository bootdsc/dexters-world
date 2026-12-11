// =============================================================================
//  test_soak — many seeds, thousands of ticks of random keys, every invariant
//  checked after every tick. Host only, env native.
//
//  Invariants: the player inside the world and not inside a solid block, hp in
//  range, every count on the bar valid, the mob count within its cap, no NaN
//  anywhere in the state, and points never going down inside a run.
// =============================================================================
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <initializer_list>

#include <unity.h>

#include "content/tuning.h"
#include "game.h"
#include "raycast.h"
#include "world.h"

using namespace game;

static uint32_t roll(uint32_t& r) {
  r = r * 1664525u + 1013904223u;
  return r >> 8;
}

// By the bits: the build has -ffast-math, which may delete a `v == v` test.
static bool finite(float v) {
  uint32_t b;
  memcpy(&b, &v, sizeof b);
  return (b & 0x7F800000u) != 0x7F800000u && v > -1e30f && v < 1e30f;
}

static char g_where[96];

#define CHECK(cond) TEST_ASSERT_TRUE_MESSAGE((cond), g_where)

static void checkState(const State& s, uint32_t prevPoints) {
  // -- where he is
  CHECK(finite(s.cam.px) && finite(s.cam.py) && finite(s.cam.z));
  CHECK(finite(s.angle) && finite(s.pitch) && finite(s.eyeZ) && finite(s.footZ));
  CHECK(finite(s.jumpVel) && finite(s.eyeVel) && finite(s.airDX) && finite(s.airDY));
  CHECK(finite(s.cam.dx) && finite(s.cam.dy));
  CHECK(s.cam.px >= 0.0f && s.cam.px < (float)world::W);
  CHECK(s.cam.py >= 0.0f && s.cam.py < (float)world::H);
  if (!s.airborne && s.feetZ < world::MAX_H)
    CHECK(!world::solidAt((int)s.cam.px, (int)s.cam.py, s.feetZ));
  // Never under the floor of the world, in the air or not: a jump that does
  // not land falls forever.
  CHECK(s.footZ >= 0.0f && s.cam.z >= 0.0f);
  CHECK(s.footZ <= FLY_TOP);   // the flight ceiling, the highest a body goes
  // -- health
  CHECK(s.hp >= 0 && s.hp <= s.maxHp);
  CHECK(s.maxHp == 10);
  // -- the bar
  CHECK(s.sel < SLOT_N);
  for (int m = 0; m < world::B_ITEMS; ++m) {
    int slots = 0;
    for (int i = 0; i < SLOT_N; ++i) if (s.slot[i] == m) ++slots;
    CHECK(slots == (s.inv[m] ? 1 : 0));
    CHECK(s.inv[m] <= STACK_MAX);
  }
  for (int g = 0; g < GD_COUNT; ++g) {
    int slots = 0;
    for (int i = 0; i < SLOT_N; ++i) if (s.slot[i] == GOOD_BASE + g) ++slots;
    CHECK(slots == (s.goods[g] ? 1 : 0));
    CHECK(s.goods[g] <= STACK_MAX);
  }
  for (int i = 0; i < SLOT_N; ++i) {
    const uint8_t it = s.slot[i];
    CHECK(it == SLOT_EMPTY || it < world::B_ITEMS || isTool(it) || isSpecial(it) || isGood(it));
    if (isTool(it)) {
      CHECK(s.dur[i] >= 1);
      CHECK(s.dur[i] <= toolInfo(toolKind(it), toolTier(it)).durability);
    }
    if (isSpecial(it)) CHECK(s.owned[specialKind(it)]);
  }
  // -- mobs
  int alive = 0;
  for (int i = 0; i < MAX_MOBS; ++i) {
    const Mob& m = s.mobs[i];
    if (!m.alive) continue;
    ++alive;
    CHECK(finite(m.x) && finite(m.y) && finite(m.walk));
    CHECK(m.x >= 0.0f && m.x < (float)world::W && m.y >= 0.0f && m.y < (float)world::H);
    CHECK(m.kind < MOB_COUNT);
  }
  CHECK(alive <= (int)(*findTune("mobcap")->value + 0.5f) + SIEGE_CAP);
  for (int i = 0; i < MAX_ARROWS; ++i)
    if (s.arrows[i].alive) CHECK(finite(s.arrows[i].x) && finite(s.arrows[i].y) && finite(s.arrows[i].z));
  for (int i = 0; i < MAX_DROPS; ++i)
    if (s.drops[i].alive) {
      CHECK(finite(s.drops[i].x) && finite(s.drops[i].y) && finite(s.drops[i].z));
      CHECK(s.drops[i].count >= 1);
    }
  for (int i = 0; i < MAX_SHOTS; ++i)
    if (s.shots[i].alive) CHECK(finite(s.shots[i].x) && finite(s.shots[i].y) && finite(s.shots[i].z));
  for (int i = 0; i < VILLAGERS; ++i)
    if (s.villagers[i].alive) CHECK(finite(s.villagers[i].x) && finite(s.villagers[i].y));
  CHECK(s.sparkN <= MAX_SPARKS);
  // -- the clock, the chat, the quest, the score
  CHECK(s.phase == PH_DAY || s.phase == PH_NIGHT);
  CHECK(s.phaseTick <= (s.phase == PH_DAY ? dayTicks() : nightTicks()));
  const float d = daylight(s);
  CHECK(d >= 0.0f && d <= 1.0f);
  for (int i = 0; i < CHAT_LINES; ++i)
    if (s.chat[i].ticks) {
      CHECK(s.chat[i].line < chatLineCount());
      CHECK(s.chat[i].who < VILLAGERS || s.chat[i].who == WHO_GAME);
    }
  CHECK(s.quest == QUEST_NONE || s.quest < questCount() ||
        (s.quest >= MISSION_Q0 && s.quest < MISSION_Q0 + missionCount()));
  CHECK(s.missionStep <= missionCount());
  CHECK(s.questHave <= s.questNeed);
  for (int i = 0; i < VILLAGERS; ++i) CHECK(s.questStep[i] <= QUESTS_PER);
  CHECK(s.points >= prevPoints);
}

// What a soak run hands the player now and then, so the bar, the goods and
// the shop items all get exercised by the same random keys.
static const uint8_t kGifts[] = {
  world::B_DIRT, world::B_STONE, world::B_PLANK, world::B_TORCH, world::B_WOOD,
  ITEM_APPLE, ITEM_BREAD, ITEM_BED, ITEM_COMPASS,
  toolId(TK_PICK, TT_WOOD), toolId(TK_PICK, TT_IRON), toolId(TK_SWORD, TT_STONE),
  specialId(SI_XL_PICK), specialId(SI_SUPER_PICK), specialId(SI_ROD_PICK),
  specialId(SI_TNT_PICK), specialId(SI_MEGA_DYNAMITE), specialId(SI_METEOR),
  specialId(SI_BLACK_HOLE), specialId(SI_SHOP),
};

struct SoakStats { int deaths; int nights; int broke; int placed; int ate; int quests; };

static void soak(uint32_t seed, int ticks, bool gifts, SoakStats& st) {
  State s;
  begin(s, seed);
  uint32_t r = seed * 2654435761u + 12345u;
  Input in;
  int hold = 0;
  uint32_t prevPoints = 0;
  for (int t = 0; t < ticks; ++t) {
    if (hold-- <= 0) {
      const uint32_t k = roll(r);
      in = Input{};
      in.fwd = (k & 3u) == 0 || (k & 3u) == 1;
      in.back = (k & 0x1Cu) == 0;
      in.left = (k >> 5) % 5 == 0;
      in.right = (k >> 5) % 5 == 1;
      in.act = (k >> 8) % 3 == 0;
      in.build = (k >> 10) % 4 == 0;
      in.jump = (k >> 12) % 6 == 0;
      in.lookUp = (k >> 15) % 7 == 0;
      in.lookDown = (k >> 15) % 7 == 1 || (k >> 15) % 7 == 2;
      in.lookCentre = (k >> 18) % 20 == 0;
      in.drop = (k >> 20) % 25 == 0;
      hold = 3 + (int)(roll(r) % 40u);
      if (roll(r) % 3u == 0) selectSlot(s, (int)(roll(r) % 12u) - 1);   // -1 and 9..10 too
    }
    if (gifts && t % 700 == 350) {
      const uint8_t g = kGifts[roll(r) % (uint32_t)(sizeof(kGifts) / sizeof(kGifts[0]))];
      giveItem(s, g, 1 + (int)(roll(r) % 20u));
    }
    snprintf(g_where, sizeof(g_where), "seed %lu tick %d", (unsigned long)seed, t);
    const uint32_t ev = tick(s, in);
    s.sparkN = 0;                      // what the renderer does every frame
    if (ev & EV_DAWN) ++st.nights;
    if (ev & EV_BLOCK_BROKE) ++st.broke;
    if (ev & EV_PLACE) ++st.placed;
    if (ev & EV_EAT) ++st.ate;
    if (ev & EV_QUEST) ++st.quests;
    if (s.dead) {
      CHECK(s.hp == 0);
      ++st.deaths;
      begin(s, seed + (uint32_t)st.deaths);
      prevPoints = 0;
      continue;
    }
    // A stand in the shop room sold something: the one other way points go
    // down. The app clears the flag every frame after playing its sound.
    if (s.buyFx == 1) prevPoints = s.points;
    s.buyFx = 0;
    checkState(s, prevPoints);
    prevPoints = s.points;
    // The bar every so often: the shop's own path, a purchase, now and then.
    if (gifts && t % 1500 == 1499) {
      s.points += 60;
      buy(s, (uint8_t)(SI_XL_PICK + roll(r) % 2u));
      prevPoints = s.points;
      checkState(s, prevPoints);
    }
  }
}

// Short days and nights, so a soak sees many of both.
static void soakSetup() {
  raycast::init();
  tuneReset();
  setTune("day", 25.0f);
  setTune("night", 25.0f);
}

static void test_soak_plain_keys(void) {
  soakSetup();
  SoakStats st = {};
  for (uint32_t seed : { 1u, 4242u, 77u, 9001u, 123456789u, 31337u })
    soak(seed, 9000, false, st);
  tuneReset();
  printf("plain: deaths %d nights %d broke %d placed %d quests %d\n",
         st.deaths, st.nights, st.broke, st.placed, st.quests);
  TEST_ASSERT_TRUE(st.nights > 0);
}

// A hard night: the cap doubled, spawns every fifth of a second and mobs that
// hit five times as hard, so the deaths and the restarts get soaked too.
static void test_soak_hard_nights(void) {
  soakSetup();
  setTune("mobcap", 16.0f);
  setTune("spawn", 0.2f);
  setTune("mobdmg", 5.0f);
  SoakStats st = {};
  for (uint32_t seed : { 3u, 99u, 4096u, 777777u })
    soak(seed, 9000, true, st);
  tuneReset();
  printf("hard: deaths %d nights %d broke %d placed %d ate %d quests %d\n",
         st.deaths, st.nights, st.broke, st.placed, st.ate, st.quests);
  TEST_ASSERT_TRUE(st.deaths > 0);
}

static void test_soak_with_items(void) {
  soakSetup();
  SoakStats st = {};
  for (uint32_t seed : { 2u, 555u, 8086u, 65535u, 271828u, 1000003u })
    soak(seed, 9000, true, st);
  tuneReset();
  printf("items: deaths %d nights %d broke %d placed %d ate %d quests %d\n",
         st.deaths, st.nights, st.broke, st.placed, st.ate, st.quests);
  TEST_ASSERT_TRUE(st.nights > 0);
  TEST_ASSERT_TRUE(st.broke > 0);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_soak_plain_keys);
  RUN_TEST(test_soak_with_items);
  RUN_TEST(test_soak_hard_nights);
  return UNITY_END();
}
