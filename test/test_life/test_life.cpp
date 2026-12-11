// =============================================================================
//  test_life — the village's quests and topics, goods, the bed, the compass,
//  milestones, the tunables, the console commands and the loading callback.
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

// NaN and infinity from their bits: the build has -ffast-math, under which the
// NAN and INFINITY macros are themselves undefined behavior.
static float fromBits(uint32_t b) { float f; memcpy(&f, &b, sizeof f); return f; }
static const float kNaN = fromBits(0x7FC00000u);
static const float kInf = fromBits(0x7F800000u);

static State fresh(uint32_t seed = 4242) {
  raycast::init();
  tuneReset();
  State s;
  begin(s, seed);
  return s;
}

static uint32_t run(State& s, const Input& in, int ticks) {
  uint32_t ev = 0;
  for (int i = 0; i < ticks; ++i) ev |= tick(s, in);
  return ev;
}

// Past the greeter's intro and the gap after it, out on the pad where no
// villager is near enough to start a conversation of his own.
static void pastIntro(State& s) {
  Input none;
  const float px = s.cam.px, py = s.cam.py;
  s.cam.px = world::W / 2 + 0.5f;
  s.cam.py = world::H / 2 + 0.5f;
  for (int t = 0; t < 30 * TICK_HZ && (s.introStep < INTRO_LINES || s.chatGap); ++t)
    tick(s, none);
  TEST_ASSERT_EQUAL_UINT8(INTRO_LINES, s.introStep);
  TEST_ASSERT_EQUAL_UINT8(QUEST_NONE, s.quest);
  s.cam.px = px;
  s.cam.py = py;
}

// Stands the player next to villager `who` (every other one sent far off, so
// he is the nearest) and waits for him to say something. Returns the events
// of the tick he spoke on, and -1 in `line` if he never did.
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

static void hold(State& s, uint8_t mat, uint16_t n) {
  for (int i = 0; i < SLOT_N; ++i) if (s.slot[i] == mat) { s.inv[mat] = n; return; }
  TEST_ASSERT_EQUAL_INT(n, giveItem(s, mat, n));
}

// Every material and good with a count has exactly one slot, and none without.
static void checkBar(const State& s) {
  for (int m = 0; m < world::B_ITEMS; ++m) {
    int slots = 0;
    for (int i = 0; i < SLOT_N; ++i) if (s.slot[i] == m) ++slots;
    TEST_ASSERT_EQUAL_INT(s.inv[m] ? 1 : 0, slots);
    TEST_ASSERT_TRUE(s.inv[m] <= STACK_MAX);
  }
  for (int g = 0; g < GD_COUNT; ++g) {
    int slots = 0;
    for (int i = 0; i < SLOT_N; ++i) if (s.slot[i] == GOOD_BASE + g) ++slots;
    TEST_ASSERT_EQUAL_INT(s.goods[g] ? 1 : 0, slots);
    TEST_ASSERT_TRUE(s.goods[g] <= STACK_MAX);
  }
}

// ---- topics ---------------------------------------------------------------------

// Each villager has topics of his own, said in order and round again, and no
// two villagers share one.
static void test_each_villager_has_his_own_topics_in_order(void) {
  int lines[VILLAGERS][5];
  for (int who = 0; who < VILLAGERS; ++who) {
    State s = fresh();
    s.randomJobs = true;   // the old random chains, a world option
    pastIntro(s);
    for (int i = 0; i < VILLAGERS; ++i) s.questStep[i] = QUESTS_PER;   // no quests left
    for (int k = 0; k < 5; ++k) {
      int line;
      talkTo(s, who, line);
      TEST_ASSERT_TRUE(line >= INTRO_LINES);
      lines[who][k] = line;
    }
    for (int a = 0; a < 4; ++a)
      for (int b = a + 1; b < 4; ++b) TEST_ASSERT_NOT_EQUAL(lines[who][a], lines[who][b]);
    TEST_ASSERT_EQUAL_INT(lines[who][0], lines[who][4]);           // round again
  }
  for (int a = 0; a < VILLAGERS; ++a)
    for (int b = a + 1; b < VILLAGERS; ++b)
      for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) TEST_ASSERT_NOT_EQUAL(lines[a][i], lines[b][j]);
}

// At dusk the villager near him warns that monsters come out at night, once.
static void test_a_villager_warns_at_dusk(void) {
  State s = fresh();
  s.randomJobs = true;   // the old random chains, a world option
  pastIntro(s);
  for (int i = 0; i < VILLAGERS; ++i) s.questStep[i] = QUESTS_PER;
  s.phaseTick = dayTicks() - dayTicks() / 4;     // the light starts to go
  int line;
  talkTo(s, 2, line, 4 * TICK_HZ);
  TEST_ASSERT_EQUAL_STRING("Dusk! Monsters come.", chatText((uint8_t)line));
  TEST_ASSERT_EQUAL_UINT8(2, s.chat[CHAT_LINES - 1].who);
  // Not again the same evening.
  for (int k = 0; k < 3; ++k) {
    talkTo(s, 2, line);
    TEST_ASSERT_TRUE(strcmp(chatText((uint8_t)line), "Dusk! Monsters come.") != 0);
  }
}

// ---- quests -----------------------------------------------------------------------

static void test_walking_up_with_no_quest_gets_his_quest(void) {
  State s = fresh();
  s.randomJobs = true;   // the old random chains, a world option
  pastIntro(s);
  TEST_ASSERT_FALSE(questActive(s));
  TEST_ASSERT_EQUAL_STRING("", questText(s));
  int line;
  const uint32_t ev = talkTo(s, 0, line);
  TEST_ASSERT_TRUE(ev & EV_QUEST);
  TEST_ASSERT_TRUE(questActive(s));
  TEST_ASSERT_EQUAL_UINT8(0, s.questGiver);
  TEST_ASSERT_EQUAL_UINT8(0, s.quest);
  TEST_ASSERT_EQUAL_INT(questInfo(0).offerLine, line);
  TEST_ASSERT_EQUAL_STRING("Bring me 6 wood.", chatText((uint8_t)line));
  TEST_ASSERT_EQUAL_STRING("Gather wood", questText(s));
  TEST_ASSERT_EQUAL_UINT16(6, s.questNeed);
  TEST_ASSERT_EQUAL_UINT16(0, s.questHave);
  // Another villager does not hand out a second one meanwhile.
  talkTo(s, 1, line);
  TEST_ASSERT_EQUAL_UINT8(0, s.quest);
}

static void test_a_done_quest_pays_and_the_next_is_offered(void) {
  State s = fresh();
  s.randomJobs = true;   // the old random chains, a world option
  pastIntro(s);
  int line;
  talkTo(s, 0, line);
  TEST_ASSERT_EQUAL_UINT8(0, s.quest);
  hold(s, world::B_WOOD, 4);
  Input none;
  tick(s, none);
  TEST_ASSERT_EQUAL_UINT16(4, s.questHave);
  TEST_ASSERT_FALSE(questComplete(s));
  talkTo(s, 0, line);                                  // not yet
  TEST_ASSERT_EQUAL_STRING("Not done yet. Go on!", chatText((uint8_t)line));
  hold(s, world::B_WOOD, 9);
  tick(s, none);
  TEST_ASSERT_EQUAL_UINT16(6, s.questHave);            // capped at need
  TEST_ASSERT_TRUE(questComplete(s));

  const uint32_t before = s.points;
  const uint32_t ev = talkTo(s, 0, line);
  TEST_ASSERT_TRUE(ev & EV_QUEST);
  TEST_ASSERT_EQUAL_STRING("Thanks! Take this.", chatText((uint8_t)line));
  TEST_ASSERT_EQUAL_UINT32(before + questInfo(0).points, s.points);
  TEST_ASSERT_EQUAL_UINT16(3, s.inv[world::B_WOOD]);   // he took six
  TEST_ASSERT_EQUAL_UINT16(2, itemCount(s, ITEM_BREAD));
  TEST_ASSERT_EQUAL_UINT8(1, s.questStep[0]);
  TEST_ASSERT_TRUE(s.milestones & (1u << ML_FIRST_QUEST));
  checkBar(s);
  // ...and he offers the next one when he next speaks.
  talkTo(s, 0, line);
  TEST_ASSERT_EQUAL_UINT8(1, s.quest);
  TEST_ASSERT_EQUAL_STRING("Place 10 blocks.", chatText((uint8_t)line));
}

// The counted kinds measure from when the quest was taken, not from the run.
static void test_counted_quests_measure_from_the_taking(void) {
  for (int q = 0; q < questCount(); ++q) {
    const QuestInfo& qi = questInfo((uint8_t)q);
    if (qi.kind == QK_GATHER) continue;
    State s = fresh();
    s.randomJobs = true;   // the old random chains, a world option
    pastIntro(s);
    s.blocksMined = 50; s.blocksPlaced = 50; s.mobsDefeated = 50; s.nightsSurvived = 50;
    const int who = q / QUESTS_PER;
    s.questStep[who] = (uint8_t)(q % QUESTS_PER);
    int line;
    talkTo(s, who, line);
    TEST_ASSERT_EQUAL_UINT8(q, s.quest);
    TEST_ASSERT_EQUAL_UINT16(0, s.questHave);
    uint32_t* c = qi.kind == QK_MINE ? &s.blocksMined : qi.kind == QK_PLACE ? &s.blocksPlaced
                : qi.kind == QK_DEFEAT ? &s.mobsDefeated : &s.nightsSurvived;
    *c += qi.need - 1u;
    Input none;
    tick(s, none);
    TEST_ASSERT_FALSE(questComplete(s));
    TEST_ASSERT_EQUAL_UINT16(qi.need - 1u, s.questHave);
    *c += 1u;
    tick(s, none);
    TEST_ASSERT_TRUE(questComplete(s));
    TEST_ASSERT_EQUAL_UINT16(qi.need, s.questHave);
  }
}

// Every quest is well formed: a giver's offer line, a short HUD text, a
// reward that exists, and a need above zero.
static void test_every_quest_is_well_formed(void) {
  TEST_ASSERT_EQUAL_INT(VILLAGERS * QUESTS_PER, questCount());
  for (int q = 0; q < questCount(); ++q) {
    const QuestInfo& qi = questInfo((uint8_t)q);
    TEST_ASSERT_TRUE(qi.kind < QK_COUNT);
    TEST_ASSERT_TRUE(qi.need > 0);
    TEST_ASSERT_TRUE(qi.offerLine < chatLineCount());
    TEST_ASSERT_TRUE(strlen(qi.hud) > 0 && strlen(qi.hud) <= 16);
    if (qi.kind == QK_GATHER) TEST_ASSERT_TRUE(qi.mat < world::B_ITEMS);
    TEST_ASSERT_TRUE(qi.item == ITEM_NONE || qi.item < world::B_ITEMS || isTool(qi.item) ||
                     isGood(qi.item));
  }
  // Out of range is safe.
  TEST_ASSERT_EQUAL_PTR(&questInfo(0), &questInfo(255));
}

// The real actions move the counters the quests read.
static void test_the_counters_follow_real_play(void) {
  State s = fresh();
  for (int i = 0; i < VILLAGERS; ++i) s.villagers[i].alive = false;
  s.pitch -= 20.0f * raycast::VIEW_SCALE;   // 20 rows of the old 160-row view
  raycast::setPitch(s.cam, (int)(s.pitch + 0.5f));
  Input act; act.act = true;
  uint32_t broke = 0;
  for (int i = 0; i < 1500; ++i) if (tick(s, act) & EV_BLOCK_BROKE) ++broke;
  TEST_ASSERT_TRUE(broke >= 2);
  TEST_ASSERT_EQUAL_UINT32(broke, s.blocksMined);
  // Build on fresh ground behind him.
  Input none;
  s.angle += 3.14159265f;
  raycast::setAngle(s.cam, s.angle);
  tick(s, none);
  hold(s, world::B_DIRT, 5);
  for (int i = 0; i < SLOT_N; ++i) if (s.slot[i] == world::B_DIRT) selectSlot(s, i);
  Input build; build.build = true;
  uint32_t placed = 0;
  for (int i = 0; i < 40; ++i) if (tick(s, build) & EV_PLACE) ++placed;
  TEST_ASSERT_TRUE(placed >= 1);
  TEST_ASSERT_EQUAL_UINT32(placed, s.blocksPlaced);
  // A night seen out.
  s.phase = PH_NIGHT;
  s.phaseTick = nightTicks() - 1;
  const uint32_t ev = tick(s, none);
  TEST_ASSERT_TRUE(ev & EV_DAWN);
  TEST_ASSERT_EQUAL_UINT32(1, s.nightsSurvived);
  // A mob put down by hand.
  s.maxHp = s.hp = 5000;
  Mob& m = s.mobs[0];
  m = Mob{};
  m.alive = true; m.kind = MOB_ZOMBIE; m.hp = 1;
  m.x = s.cam.px + s.cam.dx * 1.0f; m.y = s.cam.py + s.cam.dy * 1.0f;
  m.z = world::groundAt(m.x, m.y);
  m.bestDist = 99.0f;
  s.swingCooldown = 0;
  uint32_t died = 0;
  for (int i = 0; i < 30 && !died; ++i) died = tick(s, act) & EV_MOB_DIED;
  TEST_ASSERT_TRUE(died);
  TEST_ASSERT_EQUAL_UINT32(1, s.mobsDefeated);
}

// ---- goods --------------------------------------------------------------------------

static void selectItem(State& s, uint8_t item) {
  for (int i = 0; i < SLOT_N; ++i) if (s.slot[i] == item) { selectSlot(s, i); return; }
  TEST_FAIL_MESSAGE("not on the bar");
}

static void test_eating_heals_and_spends_one(void) {
  State s = fresh();
  TEST_ASSERT_EQUAL_INT(3, giveItem(s, ITEM_APPLE, 3));
  TEST_ASSERT_EQUAL_INT(1, giveItem(s, ITEM_BREAD, 1));
  checkBar(s);
  selectItem(s, ITEM_APPLE);
  Input build; build.build = true;
  Input none;
  // Full: refused, from the game, nothing spent.
  uint32_t ev = tick(s, build);
  TEST_ASSERT_FALSE(ev & EV_EAT);
  TEST_ASSERT_EQUAL_UINT16(3, itemCount(s, ITEM_APPLE));
  TEST_ASSERT_EQUAL_UINT8(WHO_GAME, s.chat[CHAT_LINES - 1].who);
  TEST_ASSERT_EQUAL_STRING("Game", villagerName(WHO_GAME));
  tick(s, none);
  s.hp = 3;
  ev = tick(s, build);
  TEST_ASSERT_TRUE(ev & EV_EAT);
  TEST_ASSERT_EQUAL_INT16(3 + APPLE_HEAL, s.hp);
  TEST_ASSERT_EQUAL_UINT16(2, itemCount(s, ITEM_APPLE));
  // Held down, it is one a press.
  ev = run(s, build, 30);
  TEST_ASSERT_FALSE(ev & EV_EAT);
  tick(s, none);
  selectItem(s, ITEM_BREAD);
  s.hp = 2;
  ev = tick(s, build);
  TEST_ASSERT_TRUE(ev & EV_EAT);
  TEST_ASSERT_EQUAL_INT16(2 + BREAD_HEAL, s.hp);
  TEST_ASSERT_EQUAL_UINT16(0, itemCount(s, ITEM_BREAD));   // the last one: slot freed
  checkBar(s);
  // Never over the top.
  tick(s, none);
  selectItem(s, ITEM_APPLE);
  s.hp = (int16_t)(s.maxHp - 1);
  tick(s, build);
  TEST_ASSERT_EQUAL_INT16(s.maxHp, s.hp);
}

// With the chance turned up to always, a leaf block gives an apple.
static void test_leaves_drop_apples(void) {
  State s = fresh();
  TEST_ASSERT_TRUE(setTune("apple", 1.0f));
  // Find a leaf block in reach: put one in front of the player.
  const int x = (int)(s.cam.px + s.cam.dx * 2.0f), y = (int)(s.cam.py + s.cam.dy * 2.0f);
  const int z = (int)s.feetZ;
  TEST_ASSERT_EQUAL(world::PLACE_OK, world::place(x, y, z, world::B_LEAVES));
  for (int i = 0; i < VILLAGERS; ++i) s.villagers[i].alive = false;
  Input act; act.act = true;
  uint32_t broke = 0;
  for (int i = 0; i < 400 && !broke; ++i) {
    // Look at it squarely.
    s.angle = atan2f((float)y + 0.5f - s.cam.py, (float)x + 0.5f - s.cam.px);
    raycast::setAngle(s.cam, s.angle);
    broke = tick(s, act) & EV_BLOCK_BROKE;
    if (broke) TEST_ASSERT_EQUAL_UINT8(world::B_LEAVES, s.sfxDigMat);
  }
  TEST_ASSERT_TRUE(broke);
  TEST_ASSERT_EQUAL_UINT16(1, itemCount(s, ITEM_APPLE));
  checkBar(s);
  tuneReset();
}

static void test_a_dropped_good_comes_back(void) {
  State s = fresh();
  giveItem(s, ITEM_APPLE, 2);
  selectItem(s, ITEM_APPLE);
  TEST_ASSERT_TRUE(dropOne(s));
  TEST_ASSERT_EQUAL_UINT16(1, itemCount(s, ITEM_APPLE));
  TEST_ASSERT_EQUAL_INT(1, dropsAlive(s));
  checkBar(s);
  Input none;
  run(s, none, 3 * TICK_HZ);
  // Walk onto it.
  for (int i = 0; i < MAX_DROPS; ++i)
    if (s.drops[i].alive) { s.cam.px = s.drops[i].x; s.cam.py = s.drops[i].y; }
  run(s, none, 2);
  TEST_ASSERT_EQUAL_UINT16(2, itemCount(s, ITEM_APPLE));
  checkBar(s);
}

// A bar full of goods still lets the shop sell: the goods are spilled whole,
// never left as a count with no slot.
static void test_buying_over_a_bar_of_goods_spills_them(void) {
  State s = fresh();
  s.slot[SLOT_N - 1] = SLOT_EMPTY;      // the spawner out of the way
  for (int g = 0; g < GD_COUNT; ++g) giveItem(s, (uint8_t)(GOOD_BASE + g), 3);
  for (int i = 0; i < SLOT_N; ++i)
    if (s.slot[i] == SLOT_EMPTY) giveItem(s, toolId(TK_PICK, TT_WOOD), 1);
  // Now only goods and tools: tools go first, then the goods.
  for (int i = 0; i < SLOT_N; ++i)
    if (isTool(s.slot[i])) s.slot[i] = SLOT_EMPTY;
  for (int i = 0; i < SLOT_N; ++i)
    if (s.slot[i] == SLOT_EMPTY) { s.slot[i] = specialId(SI_FRAME); s.owned[SI_FRAME] = true; break; }
  // Fill the rest with shop items so only goods can give way.
  uint8_t k = SI_XL_PICK;
  for (int i = 0; i < SLOT_N; ++i)
    if (s.slot[i] == SLOT_EMPTY) { s.slot[i] = specialId(k); s.owned[k] = true; ++k; }
  s.points = 1000000;
  checkBar(s);
  TEST_ASSERT_EQUAL(BUY_OK, buy(s, SI_WORLD_ENDER));
  checkBar(s);
  TEST_ASSERT_TRUE(dropsAlive(s) >= 1);
  TEST_ASSERT_TRUE(s.milestones & (1u << ML_FIRST_BUY));
}

// ---- the bed ------------------------------------------------------------------------

static void test_the_bed_skips_a_safe_night(void) {
  State s = fresh();
  giveItem(s, ITEM_BED, 1);
  selectItem(s, ITEM_BED);
  Input build; build.build = true;
  Input none;
  // By day: no, and the game says why.
  uint32_t ev = tick(s, build);
  TEST_ASSERT_TRUE(ev & EV_CANT_PLACE);
  TEST_ASSERT_EQUAL_UINT8(WHO_GAME, s.chat[CHAT_LINES - 1].who);
  TEST_ASSERT_EQUAL_STRING("Sleep only at night.", chatText(s.chat[CHAT_LINES - 1].line));
  TEST_ASSERT_FALSE(s.hasBed);
  tick(s, none);
  // At night with a zombie eight cells off: no.
  setTimeOfDay(s, PH_NIGHT, 0.5f);
  s.spawnTimer = 60000;
  Mob& m = s.mobs[0];
  m = Mob{};
  m.alive = true; m.kind = MOB_ZOMBIE; m.hp = 3;
  m.x = s.cam.px + 8.0f; m.y = s.cam.py; m.z = world::groundAt(m.x, m.y);
  m.bestDist = 99.0f;
  ev = tick(s, build);
  TEST_ASSERT_TRUE(ev & EV_CANT_PLACE);
  TEST_ASSERT_EQUAL_STRING("Monsters are near!", chatText(s.chat[CHAT_LINES - 1].line));
  TEST_ASSERT_EQUAL_UINT8(PH_NIGHT, s.phase);
  tick(s, none);
  // Twelve off: yes. Dawn, a night counted, the respawn point set.
  killMobs(s);
  m.alive = true; m.x = s.cam.px + 12.0f; m.y = s.cam.py; m.z = world::groundAt(m.x, m.y);
  const uint16_t night = s.night;
  ev = tick(s, build);
  TEST_ASSERT_TRUE(ev & EV_DAWN);
  TEST_ASSERT_EQUAL_UINT8(PH_DAY, s.phase);
  TEST_ASSERT_EQUAL_UINT16(night + 1, s.night);
  TEST_ASSERT_EQUAL_UINT32(1, s.nightsSurvived);
  TEST_ASSERT_TRUE(s.hasBed);
  TEST_ASSERT_EQUAL_UINT16(1, itemCount(s, ITEM_BED));     // kept
  TEST_ASSERT_FALSE(s.mobs[0].alive);
  TEST_ASSERT_TRUE(s.milestones & (1u << ML_NIGHT_SURVIVED));
  // Death, and the bed brings him back there.
  const float bx = s.bedX, by = s.bedY;
  TEST_ASSERT_TRUE(teleport(s, bx + 9.0f, by));
  s.dead = true; s.hp = 0;
  TEST_ASSERT_TRUE(respawn(s));
  TEST_ASSERT_FALSE(s.dead);
  TEST_ASSERT_EQUAL_INT16(s.maxHp, s.hp);
  TEST_ASSERT_TRUE(fabsf(s.cam.px - bx) < 1.5f && fabsf(s.cam.py - by) < 1.5f);
  // No bed, no respawn.
  State t = fresh();
  t.dead = true;
  TEST_ASSERT_FALSE(respawn(t));
}

// ---- home -----------------------------------------------------------------------------

// The worked example in game.h: facing +x, home straight along +y is a
// quarter turn to the right, and turning right toward it closes it.
static void test_the_bearing_home(void) {
  State s = fresh();
  TEST_ASSERT_FALSE(hasCompass(s));
  giveItem(s, ITEM_COMPASS, 1);
  TEST_ASSERT_TRUE(hasCompass(s));
  TEST_ASSERT_TRUE(s.vilX >= 0);
  const float hx = (float)s.vilX + 0.5f, hy = (float)s.vilY + 0.5f;
  s.cam.px = hx; s.cam.py = hy - 10.0f;
  s.angle = 0.0f;
  raycast::setAngle(s.cam, s.angle);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 1.5707963f, homeBearing(s));
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 10.0f, homeDistance(s));
  s.angle = 1.5707963f;            // turned right a quarter: facing it
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.0f, homeBearing(s));
  s.angle = 3.14159265f;           // facing -x: it is now on the left
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, -1.5707963f, homeBearing(s));
  s.angle = 1.5707963f + 40.0f * 6.2831853f;   // many turns later, same answer
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 0.0f, homeBearing(s));
  for (float a = -20.0f; a < 20.0f; a += 0.37f) {
    s.angle = a;
    const float b = homeBearing(s);
    TEST_ASSERT_TRUE(b > -3.1416f && b <= 3.1416f);
  }
}

// ---- milestones -------------------------------------------------------------------------

static void test_milestones_come_once_each(void) {
  State s = fresh();
  TEST_ASSERT_EQUAL_INT(-1, takeMilestone(s));
  s.blocksMined = 99;
  for (int i = 0; i < VILLAGERS; ++i) s.villagers[i].alive = false;
  // A wood block in front, at the feet.
  const int x = (int)(s.cam.px + s.cam.dx * 2.0f), y = (int)(s.cam.py + s.cam.dy * 2.0f);
  TEST_ASSERT_EQUAL(world::PLACE_OK, world::place(x, y, (int)s.feetZ, world::B_WOOD));
  Input act; act.act = true;
  uint32_t ev = 0;
  for (int i = 0; i < 1000 && !(ev & EV_BLOCK_BROKE); ++i) {
    s.angle = atan2f((float)y + 0.5f - s.cam.py, (float)x + 0.5f - s.cam.px);
    raycast::setAngle(s.cam, s.angle);
    ev = tick(s, act);
  }
  TEST_ASSERT_TRUE(ev & EV_BLOCK_BROKE);
  TEST_ASSERT_TRUE(ev & EV_MILESTONE);
  TEST_ASSERT_EQUAL_INT(ML_FIRST_WOOD, takeMilestone(s));
  TEST_ASSERT_EQUAL_INT(ML_MINED_100, takeMilestone(s));
  TEST_ASSERT_EQUAL_INT(-1, takeMilestone(s));
  // Not again.
  Input none;
  s.blocksMined = 500;
  ev = run(s, none, 5);
  TEST_ASSERT_FALSE(ev & EV_MILESTONE);
  // A purchase outside the tick shows on the next one.
  s.points = 10;
  TEST_ASSERT_EQUAL(BUY_OK, buy(s, SI_XL_PICK));
  ev = tick(s, none);
  TEST_ASSERT_TRUE(ev & EV_MILESTONE);
  TEST_ASSERT_EQUAL_INT(ML_FIRST_BUY, takeMilestone(s));
  for (int m = 0; m < ML_COUNT; ++m) TEST_ASSERT_TRUE(strlen(milestoneText((uint8_t)m)) > 0);
  TEST_ASSERT_EQUAL_PTR(milestoneText(0), milestoneText(200));
}

// ---- tunables ----------------------------------------------------------------------------

static void test_the_tunables_default_to_the_constants(void) {
  tuneReset();
  TEST_ASSERT_TRUE(tuneCount() >= 12);
  TEST_ASSERT_EQUAL_FLOAT(MOVE_SPEED, *findTune("walk")->value);
  TEST_ASSERT_EQUAL_FLOAT(TURN_SPEED, *findTune("turn")->value);
  TEST_ASSERT_EQUAL_FLOAT(JUMP_VEL, *findTune("jump")->value);
  TEST_ASSERT_EQUAL_FLOAT(DROP_GRAVITY, *findTune("gravity")->value);
  TEST_ASSERT_EQUAL_FLOAT(REACH, *findTune("reach")->value);
  TEST_ASSERT_EQUAL_FLOAT((float)MOB_CAP, *findTune("mobcap")->value);
  TEST_ASSERT_EQUAL_UINT32((uint32_t)DAY_TICKS, dayTicks());
  TEST_ASSERT_EQUAL_UINT32((uint32_t)NIGHT_TICKS, nightTicks());
  for (int i = 0; i < tuneCount(); ++i) {
    const TuneInfo& t = tuneInfo(i);
    TEST_ASSERT_NOT_NULL(t.name);
    TEST_ASSERT_NOT_NULL(t.help);
    TEST_ASSERT_TRUE(t.min <= *t.value && *t.value <= t.max);
    TEST_ASSERT_EQUAL_PTR(&t, findTune(t.name));
  }
  // Case does not matter; a stranger name, an empty one or none is nothing.
  TEST_ASSERT_EQUAL_PTR(findTune("walk"), findTune("WALK"));
  TEST_ASSERT_EQUAL_PTR(findTune("walk"), findTune("Walk"));
  TEST_ASSERT_NULL(findTune("walker"));
  TEST_ASSERT_NULL(findTune("wal"));
  TEST_ASSERT_NULL(findTune(""));
  TEST_ASSERT_NULL(findTune(nullptr));
  TEST_ASSERT_EQUAL_PTR(&tuneInfo(0), &tuneInfo(-5));
  TEST_ASSERT_EQUAL_PTR(&tuneInfo(0), &tuneInfo(1000));
}

static void test_setting_a_tunable_clamps_and_takes_effect(void) {
  tuneReset();
  TEST_ASSERT_TRUE(setTune("day", 1e9f));
  TEST_ASSERT_EQUAL_FLOAT(findTune("day")->max, *findTune("day")->value);
  TEST_ASSERT_FALSE(setTune("day", kNaN));
  TEST_ASSERT_FALSE(setTune("nope", 1.0f));
  TEST_ASSERT_TRUE(setTune("day", 20.0f));
  TEST_ASSERT_EQUAL_UINT32(20u * TICK_HZ, dayTicks());
  // A shorter day: dusk comes at 20 s.
  State s = fresh();
  setTune("day", 20.0f);
  Input none;
  const uint32_t ev = run(s, none, 20 * TICK_HZ);
  TEST_ASSERT_TRUE(ev & EV_DUSK);
  // Something wrote garbage through the pointer: the game reads the default.
  *findTune("walk")->value = kNaN;
  *findTune("day")->value = -50.0f;
  const float px = s.cam.px, py = s.cam.py;
  Input fwd; fwd.fwd = true;
  run(s, fwd, 10);
  TEST_ASSERT_TRUE(s.cam.px == s.cam.px && s.cam.py == s.cam.py);
  TEST_ASSERT_TRUE(fabsf(s.cam.px - px) + fabsf(s.cam.py - py) > 0.0f);
  TEST_ASSERT_TRUE(daylight(s) >= 0.0f && daylight(s) <= 1.0f);
  tuneReset();
  TEST_ASSERT_EQUAL_FLOAT(MOVE_SPEED, *findTune("walk")->value);
  TEST_ASSERT_EQUAL_UINT32((uint32_t)DAY_TICKS, dayTicks());
}

// The day shortened under a clock already past it: the light never goes
// below zero on the way to dusk.
static void test_daylight_stays_in_range_when_the_day_shrinks(void) {
  State s = fresh();
  s.phaseTick = 100 * TICK_HZ;
  setTune("day", 10.0f);
  TEST_ASSERT_TRUE(daylight(s) >= 0.0f && daylight(s) <= 1.0f);
  Input none;
  const uint32_t ev = tick(s, none);
  TEST_ASSERT_TRUE(ev & EV_DUSK);
  tuneReset();
}

// ---- console commands ---------------------------------------------------------------------

static void test_give_item_takes_any_id(void) {
  State s = fresh();
  for (int id = 0; id < 256; ++id) {
    giveItem(s, (uint8_t)id, 3);
    giveItem(s, (uint8_t)id, -7);
    giveItem(s, (uint8_t)id, 0);
    checkBar(s);
  }
  // Nothing wraps a stack.
  State t = fresh();
  TEST_ASSERT_EQUAL_INT(STACK_MAX, giveItem(t, world::B_STONE, 100000));
  TEST_ASSERT_EQUAL_INT(0, giveItem(t, world::B_STONE, 5));
  TEST_ASSERT_EQUAL_UINT16(STACK_MAX, t.inv[world::B_STONE]);
  TEST_ASSERT_EQUAL_INT(0, giveItem(t, world::B_LAVA, 1));
  TEST_ASSERT_EQUAL_INT(0, giveItem(t, world::B_BEDROCK, 1));
  TEST_ASSERT_EQUAL_INT(0, giveItem(t, ITEM_HEART, 1));
  TEST_ASSERT_EQUAL_INT(1, giveItem(t, specialId(SI_ULTRA_PICK), 5));
  TEST_ASSERT_TRUE(t.owned[SI_ULTRA_PICK]);
  TEST_ASSERT_TRUE(onBar(t, SI_ULTRA_PICK));
  checkBar(t);
}

static void test_time_teleport_and_mobs_take_any_input(void) {
  State s = fresh();
  setTimeOfDay(s, PH_NIGHT, kNaN);
  TEST_ASSERT_EQUAL_UINT8(PH_NIGHT, s.phase);
  TEST_ASSERT_EQUAL_UINT32(0, s.phaseTick);
  setTimeOfDay(s, PH_NIGHT, 7.0f);
  TEST_ASSERT_TRUE(s.phaseTick < nightTicks());
  TEST_ASSERT_EQUAL_INT(3, spawnMob(s, MOB_ZOMBIE, 3));
  setTimeOfDay(s, PH_DAY, -3.0f);          // day: they go, as at dawn
  TEST_ASSERT_EQUAL_UINT8(PH_DAY, s.phase);
  for (int i = 0; i < MAX_MOBS; ++i) TEST_ASSERT_FALSE(s.mobs[i].alive);
  setTimeOfDay(s, 99, 0.5f);               // anything not night is day
  TEST_ASSERT_EQUAL_UINT8(PH_DAY, s.phase);

  TEST_ASSERT_FALSE(teleport(s, kNaN, 10.0f));
  TEST_ASSERT_FALSE(teleport(s, 10.0f, kNaN));
  const float cases[][2] = { { -1e9f, -1e9f }, { 1e9f, 1e9f }, { kInf, -kInf },
                             { 0.0f, 0.0f }, { 48.5f, 48.5f }, { 95.9f, 3.0f } };
  for (const auto& c : cases) {
    if (teleport(s, c[0], c[1])) {
      TEST_ASSERT_FALSE(world::isBedrock((int)s.cam.px, (int)s.cam.py));
      TEST_ASSERT_TRUE(world::fits(s.feetZ, s.cam.px, s.cam.py, PLAYER_RADIUS));
      TEST_ASSERT_FALSE(world::solidAt((int)s.cam.px, (int)s.cam.py, s.feetZ));
    }
  }
  TEST_ASSERT_TRUE(teleport(s, 48.5f, 48.5f));   // the pad is always open
  Input none;
  run(s, none, 30);
  TEST_ASSERT_FALSE(s.dead);

  TEST_ASSERT_EQUAL_INT(0, spawnMob(s, MOB_COUNT, 3));
  TEST_ASSERT_EQUAL_INT(0, spawnMob(s, 255, 3));
  TEST_ASSERT_EQUAL_INT(0, spawnMob(s, MOB_ZOMBIE, -2));
  const int made = spawnMob(s, MOB_SKELETON, 100000);
  TEST_ASSERT_TRUE(made > 0 && made <= MAX_MOBS);
  for (int i = 0; i < MAX_MOBS; ++i)
    if (s.mobs[i].alive) {
      TEST_ASSERT_EQUAL_UINT8(MOB_SKELETON, s.mobs[i].kind);
      TEST_ASSERT_FALSE(world::isBedrock((int)s.mobs[i].x, (int)s.mobs[i].y));
    }
  TEST_ASSERT_EQUAL_INT(made, killMobs(s));
  TEST_ASSERT_EQUAL_INT(0, killMobs(s));
}

static void test_god_mode_heal_points_and_new_run(void) {
  State s = fresh();
  setGodMode(s, true);
  setTimeOfDay(s, PH_NIGHT, 0.0f);
  spawnMob(s, MOB_ZOMBIE, 6);
  spawnMob(s, MOB_SKELETON, 6);
  spawnMob(s, MOB_CREEPER, 6);
  Input none;
  for (int i = 0; i < 60 * TICK_HZ; ++i) {
    tick(s, none);
    TEST_ASSERT_EQUAL_INT16(s.maxHp, s.hp);
  }
  TEST_ASSERT_FALSE(s.dead);
  setGodMode(s, false);
  s.hp = 1; s.burn = 5;
  healFull(s);
  TEST_ASSERT_EQUAL_INT16(s.maxHp, s.hp);
  TEST_ASSERT_EQUAL_UINT16(0, s.burn);
  s.dead = true; s.hp = 0;
  healFull(s);                               // the dead stay dead
  TEST_ASSERT_EQUAL_INT16(0, s.hp);
  setPoints(s, 777);
  TEST_ASSERT_EQUAL_UINT32(777, s.points);
  newRun(s, 99);
  TEST_ASSERT_EQUAL_UINT32(0, s.points);
  TEST_ASSERT_FALSE(s.dead);
  TEST_ASSERT_FALSE(s.god);
  TEST_ASSERT_EQUAL_UINT8(QUEST_NONE, s.quest);
  TEST_ASSERT_EQUAL_UINT32(99, s.seed);
}

// ---- runs do not leak into each other ---------------------------------------------------

static uint32_t runHash(uint32_t seed) {
  State s = fresh(seed);
  setTimeOfDay(s, PH_NIGHT, 0.0f);
  s.maxHp = s.hp = 5000;
  Input in;
  uint32_t h = 2166136261u;
  for (int t = 0; t < 40 * TICK_HZ; ++t) {
    in.left = (t / 50) % 3 == 0;
    in.fwd = (t / 70) % 2 == 0;
    in.act = (t / 33) % 4 == 0;
    tick(s, in);
    for (int i = 0; i < MAX_MOBS; ++i) {
      if (!s.mobs[i].alive) continue;
      uint32_t bits;
      memcpy(&bits, &s.mobs[i].x, 4); h = (h ^ bits) * 16777619u;
      memcpy(&bits, &s.mobs[i].y, 4); h = (h ^ bits) * 16777619u;
    }
  }
  uint32_t bits;
  memcpy(&bits, &s.cam.px, 4); h = (h ^ bits) * 16777619u;
  return h ^ s.points;
}

// The same seed and the same keys give the same run, however many ran before:
// the line-of-sight stagger used to carry over from the last run.
static void test_a_run_does_not_inherit_the_last_one(void) {
  const uint32_t a = runHash(31337);
  runHash(5);
  const uint32_t b = runHash(31337);
  TEST_ASSERT_EQUAL_HEX32(a, b);
}

// ---- the jump that never landed ------------------------------------------------------

// Found by the soak (seed 9001): a jump whose arc carries the body over a cell
// one block higher on the very tick the feet drop below their own ground. The
// move was allowed as a step from the height it started at; the landing test
// then asked from the lower height, found that cell's top block in the way,
// and the player fell through it and on through the floor of the world.
// The numbers: JUMP_VEL 6.8 and gravity 26 put the feet at +0.042 after 30
// ticks and -0.069 after 31; JUMP_FWD 4.5 carries 0.075 a tick, so starting
// 2.3 cells short the centre crosses into the step on tick 31.
static void test_a_jump_onto_a_step_lands_on_it(void) {
  State s = fresh();
  for (int i = 0; i < VILLAGERS; ++i) s.villagers[i].alive = false;
  const int cy = world::H / 2, step = world::W / 2 + 3;
  TEST_ASSERT_EQUAL(world::PLACE_OK, world::place(step, cy, world::GROUND, world::B_STONE));
  s.cam.px = (float)step - 2.3f;
  s.cam.py = (float)cy + 0.5f;
  s.feetZ = world::GROUND;
  s.footZ = (float)world::GROUND;
  s.eyeZ = s.cam.z = (float)world::GROUND + raycast::EYE;
  s.angle = 0.0f;
  raycast::setAngle(s.cam, s.angle);
  Input jump; jump.jump = true;
  Input none;
  TEST_ASSERT_TRUE(tick(s, jump) & EV_JUMP);
  int t = 0;
  for (; t < 120 && s.airborne; ++t) tick(s, none);
  TEST_ASSERT_FALSE(s.airborne);
  TEST_ASSERT_EQUAL_INT(step, (int)s.cam.px);
  TEST_ASSERT_EQUAL_UINT8(world::GROUND + 1, s.feetZ);     // up on the step
  TEST_ASSERT_TRUE(s.footZ >= (float)world::GROUND);
}

// ---- loading ----------------------------------------------------------------------------

struct Seen { int n; int last; bool rising; int first; };
static void onProgress(int pct, void* ctx) {
  Seen* s = (Seen*)ctx;
  if (s->n == 0) s->first = pct;
  if (pct <= s->last) s->rising = false;
  s->last = pct;
  ++s->n;
}

static uint32_t worldHash() {
  uint32_t h = 2166136261u;
  for (int y = 0; y < world::H; ++y)
    for (int x = 0; x < world::W; ++x) {
      h = (h ^ world::cellAt(x, y).solid) * 16777619u;
      h = (h ^ world::topMat(x, y)) * 16777619u;
    }
  return h;
}

static void test_generate_reports_progress(void) {
  Seen seen = { 0, -1, true, -1 };
  world::generate(777u, onProgress, &seen);
  const uint32_t with = worldHash();
  TEST_ASSERT_TRUE(seen.n >= 10);
  TEST_ASSERT_EQUAL_INT(0, seen.first);
  TEST_ASSERT_EQUAL_INT(100, seen.last);
  TEST_ASSERT_TRUE(seen.rising);
  world::generate(777u);
  TEST_ASSERT_EQUAL_HEX32(with, worldHash());       // the same world either way
  // And the callback is not kept for the next one.
  Seen again = { 0, -1, true, -1 };
  world::generate(778u, onProgress, &again);
  const int n = again.n;
  world::generate(778u);
  TEST_ASSERT_EQUAL_INT(n, again.n);
  // A run started with a loading bar reports the same way.
  Seen run = { 0, -1, true, -1 };
  State s;
  newRun(s, 4242u, onProgress, &run);
  TEST_ASSERT_TRUE(run.n >= 10);
  TEST_ASSERT_EQUAL_INT(100, run.last);
  TEST_ASSERT_TRUE(run.rising);
  TEST_ASSERT_EQUAL_UINT32(4242u, s.seed);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_each_villager_has_his_own_topics_in_order);
  RUN_TEST(test_a_villager_warns_at_dusk);
  RUN_TEST(test_walking_up_with_no_quest_gets_his_quest);
  RUN_TEST(test_a_done_quest_pays_and_the_next_is_offered);
  RUN_TEST(test_counted_quests_measure_from_the_taking);
  RUN_TEST(test_every_quest_is_well_formed);
  RUN_TEST(test_the_counters_follow_real_play);
  RUN_TEST(test_eating_heals_and_spends_one);
  RUN_TEST(test_leaves_drop_apples);
  RUN_TEST(test_a_dropped_good_comes_back);
  RUN_TEST(test_buying_over_a_bar_of_goods_spills_them);
  RUN_TEST(test_the_bed_skips_a_safe_night);
  RUN_TEST(test_the_bearing_home);
  RUN_TEST(test_milestones_come_once_each);
  RUN_TEST(test_the_tunables_default_to_the_constants);
  RUN_TEST(test_setting_a_tunable_clamps_and_takes_effect);
  RUN_TEST(test_daylight_stays_in_range_when_the_day_shrinks);
  RUN_TEST(test_give_item_takes_any_id);
  RUN_TEST(test_time_teleport_and_mobs_take_any_input);
  RUN_TEST(test_god_mode_heal_points_and_new_run);
  RUN_TEST(test_a_run_does_not_inherit_the_last_one);
  RUN_TEST(test_a_jump_onto_a_step_lands_on_it);
  RUN_TEST(test_generate_reports_progress);
  return UNITY_END();
}
