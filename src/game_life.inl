// =============================================================================
//  game_life.inl — the village, quests, goods, milestones and the console
//
//  Included once, by game.cpp, after game_mod.inl and above playerAct: it uses
//  the simulation's file-static helpers (giveMat, giveGood, giveTool, takeItem,
//  spawnDrop, nextRand, freeSlotFor, the flow age), as game_mod.inl does.
//
//  Every chat line is said by somebody: a named villager, or the game itself
//  (WHO_GAME) when it has to say why something did not happen. The greeter's
//  intro comes first and in order; after that each villager has his own topics,
//  his own quests, and warns about the dark when it is coming.
// =============================================================================

// ---- milestones -----------------------------------------------------------------

static const char* const kMilestone[ML_COUNT] = {
  "First wood!",
  "Survived a night!",
  "100 blocks mined!",
  "First quest done!",
  "First shop buy!",
};

const char* milestoneText(uint8_t m) { return kMilestone[m < ML_COUNT ? m : 0]; }

static void reachMilestone(State& s, uint8_t m) {
  if (m >= ML_COUNT) return;
  const uint8_t bit = (uint8_t)(1u << m);
  if (s.milestones & bit) return;
  s.milestones = (uint8_t)(s.milestones | bit);
  s.milestoneFresh = (uint8_t)(s.milestoneFresh | bit);
  s.milestoneEv = true;
}

int takeMilestone(State& s) {
  for (int m = 0; m < ML_COUNT; ++m) {
    const uint8_t bit = (uint8_t)(1u << m);
    if (s.milestoneFresh & bit) {
      s.milestoneFresh = (uint8_t)(s.milestoneFresh & ~bit);
      return m;
    }
  }
  return -1;
}

// A block came off by hand or by pickaxe (not by a blast).
static uint32_t noteMined(State& s, uint8_t mat) {
  ++s.blocksMined;
  if (mat == world::B_WOOD) reachMilestone(s, ML_FIRST_WOOD);
  if (s.blocksMined >= 100) reachMilestone(s, ML_MINED_100);
  return 0;
}

// The apples' own dice, in [0, 1). xorshift, never zero: begin() seeds it odd.
static float lootRoll(State& s) {
  if (!s.lootRng) s.lootRng = 1u;
  s.lootRng ^= s.lootRng << 13;
  s.lootRng ^= s.lootRng >> 17;
  s.lootRng ^= s.lootRng << 5;
  return (float)(s.lootRng & 0xFFFFFFu) * (1.0f / 16777216.0f);
}

// ---- the chat lines ---------------------------------------------------------------

enum ChatId : uint8_t {
  CL_WELCOME, CL_INTRO2, CL_INTRO3,
  CL_BRAM1, CL_BRAM2, CL_BRAM3, CL_BRAM4,
  CL_OLA1, CL_OLA2, CL_OLA3, CL_OLA4,
  CL_PIP1, CL_PIP2, CL_PIP3, CL_PIP4,
  CL_WREN1, CL_WREN2, CL_WREN3, CL_WREN4,
  CL_WARN_DUSK, CL_WARN_NIGHT, CL_WARN_HURT,
  CL_Q_WOOD6, CL_Q_PLACE10, CL_Q_NIGHT, CL_Q_MINE20, CL_Q_COAL4, CL_Q_IRON3,
  CL_Q_DEFEAT2, CL_Q_DEFEAT6, CL_Q_DIRT8, CL_Q_STONE10, CL_Q_PLACE30,
  CL_THANKS, CL_NOT_YET,
  CL_BED_DAY, CL_BED_MOBS, CL_BED_OK, CL_FULL,
  CL_EDITS_FULL,
  // v4: the city's intro, the mission offers, and who to see for the next one
  CL_INTRO2_CITY,
  CL_M_WOOD8, CL_M_DESK, CL_M_LIGHT, CL_M_STONE6, CL_M_GLYPH, CL_M_RAIL,
  CL_M_DEFEAT3, CL_M_ROOF, CL_M_FAR, CL_M_PARTY,
  CL_SEE0, CL_SEE1, CL_SEE2, CL_SEE3,
  CL_SEE_CITY0, CL_SEE_CITY1, CL_SEE_CITY2, CL_SEE_CITY3,
  // v4: entering a climate kingdom, in world::Kingdom order from KD_LAVA
  CL_K_LAVA, CL_K_ICE, CL_K_CLOUD, CL_K_WOODS, CL_K_DESERT, CL_K_LAKE, CL_K_OCEAN,
  CL_COUNT
};

// In ChatId order. Each fits CHAT_COLS with the longest "Name: " in front of
// it (20 characters at most), in the font's range: space up to Z.
static const char* const kChat[CL_COUNT] = {
  "Welcome, traveler!",        // the greeter's intro, in order
  "This is our village.",
  "Talk to us for jobs.",
  "A block is a point.",       // BRAM: points and the shop
  "Place your spawner.",
  "Walk in it to shop.",
  "Save for the meteor!",
  "Chop trees by hand.",       // OLA: tools
  "Planks make tools.",
  "A stone pick is fast",
  "Iron hides in rock.",
  "Torches stop spawns.",      // PIP: the night
  "Wall up before dark.",
  "A sword hits harder.",
  "Puffcaps burst!",
  "Leaves hide apples.",       // WREN: food and the land
  "Eat food to heal.",
  "Mind the lava!",
  "Diamonds lie deep.",
  "Dusk! Monsters come.",      // warnings, from whoever is near
  "It is night. Hide!",
  "You are hurt. Eat!",
  "Bring me 6 wood.",          // quest offers
  "Place 10 blocks.",
  "Survive one night.",
  "Mine 20 blocks.",
  "Bring me 4 coal.",
  "Bring me 3 iron.",
  "Defeat 2 monsters.",
  "Defeat 6 monsters.",
  "Bring me 8 dirt.",
  "Bring me 10 stone.",
  "Place 30 blocks.",
  "Thanks! Take this.",        // a quest paid out
  "Not done yet. Go on!",      // ...or not yet
  "Sleep only at night.",      // the game: the bed and food
  "Monsters are near!",
  "You slept till dawn.",
  "Health is full.",
  "Far edits forgotten.",      // a big world's edit store ran out of room
  "This is Neo Tokyo.",        // the city's second intro line
  "Bring me 8 wood.",          // mission offers
  "Place 4 planks.",
  "Put 4 torches here.",
  "Bring me 6 stone.",
  "Dig under the stall.",
  "Mend the rail gap.",
  "Defeat 3 monsters.",
  "Climb my tower roof.",
  "Go to the far tower.",
  "Bring 4 party apples",
  "See Bram for a job.",       // the next mission is someone else's
  "See Ola for a job.",
  "See Pip for a job.",
  "See Wren for a job.",
  "See Ken for a job.",
  "See Yumi for a job.",
  "See Taro for a job.",
  "The CEO has a job.",
  "The Lava Land!",            // crossing into one of the world's lands
  "The Snow Land!",
  "The Cloud Banks!",
  "The Great Forest!",
  "The Desert!",
  "The Lake!",
  "The Ocean!",
};

static const char* const kVillagerNames[VILLAGERS] = { "Bram", "Ola", "Pip", "Wren" };
// Neo Tokyo's company men, in the same slots. The fourth is the boss.
static const char* const kCityNames[VILLAGERS] = { "Ken", "Yumi", "Taro", "CEO" };

static bool inCity() { return world::townKind() == world::TOWN_CITY; }

const char* villagerName(uint8_t who) {
  if (who == WHO_GAME) return "Game";
  return (inCity() ? kCityNames : kVillagerNames)[who < VILLAGERS ? who : 0];
}
// The intro's second line names the place: the same line id in a city, so
// the intro is three lines in order wherever it is said.
const char* chatText(uint8_t line) {
  if (line == CL_INTRO2 && inCity()) line = CL_INTRO2_CITY;
  return kChat[line < CL_COUNT ? line : 0];
}
int chatLineCount() { return CL_COUNT; }

static const uint8_t kIntro[INTRO_LINES] = { CL_WELCOME, CL_INTRO2, CL_INTRO3 };
constexpr int TOPICS = 4;
static const uint8_t kTopic[VILLAGERS][TOPICS] = {
  { CL_BRAM1, CL_BRAM2, CL_BRAM3, CL_BRAM4 },
  { CL_OLA1, CL_OLA2, CL_OLA3, CL_OLA4 },
  { CL_PIP1, CL_PIP2, CL_PIP3, CL_PIP4 },
  { CL_WREN1, CL_WREN2, CL_WREN3, CL_WREN4 },
};

// ---- quests -----------------------------------------------------------------------

// Three a villager, given in order. Deterministic and saved nowhere.
static const QuestInfo kQuest[VILLAGERS * QUESTS_PER] = {
  // kind        mat              need pts  reward                       n  offer          hud
  { QK_GATHER,  world::B_WOOD,     6,  10, ITEM_BREAD,                  2, CL_Q_WOOD6,    "Gather wood" },
  { QK_PLACE,   0,                10,  20, ITEM_COMPASS,                1, CL_Q_PLACE10,  "Place blocks" },
  { QK_SURVIVE, 0,                 1,  50, ITEM_BREAD,                  3, CL_Q_NIGHT,    "Survive a night" },
  { QK_MINE,    0,                20,  15, world::B_TORCH,              4, CL_Q_MINE20,   "Mine blocks" },
  { QK_GATHER,  world::B_COAL,     4,  25, toolId(TK_PICK, TT_STONE),   1, CL_Q_COAL4,    "Gather coal" },
  { QK_GATHER,  world::B_IRON,     3,  50, toolId(TK_SWORD, TT_IRON),   1, CL_Q_IRON3,    "Gather iron" },
  { QK_DEFEAT,  0,                 2,  20, ITEM_BREAD,                  1, CL_Q_DEFEAT2,  "Defeat monsters" },
  { QK_SURVIVE, 0,                 1,  40, ITEM_BED,                    1, CL_Q_NIGHT,    "Survive a night" },
  { QK_DEFEAT,  0,                 6,  60, ITEM_BREAD,                  3, CL_Q_DEFEAT6,  "Defeat monsters" },
  { QK_GATHER,  world::B_DIRT,     8,  10, ITEM_APPLE,                  2, CL_Q_DIRT8,    "Gather dirt" },
  { QK_GATHER,  world::B_STONE,   10,  20, ITEM_BED,                    1, CL_Q_STONE10,  "Gather stone" },
  { QK_PLACE,   0,                30,  40, ITEM_COMPASS,                1, CL_Q_PLACE30,  "Place blocks" },
};
constexpr int QUEST_N = (int)(sizeof(kQuest) / sizeof(kQuest[0]));

#include "content/missions.h"

static bool isMission(uint8_t q) { return q >= MISSION_Q0 && q < MISSION_Q0 + MISSION_N; }

const QuestInfo& questInfo(uint8_t q) {
  if (isMission(q)) return kMission[q - MISSION_Q0].q;
  return kQuest[q < QUEST_N ? q : 0];
}
int questCount() { return QUEST_N; }
int missionCount() { return MISSION_N; }
uint8_t missionGiver(int m) { return kMission[(m >= 0 && m < MISSION_N) ? m : 0].giver; }

void setRandomJobs(bool on) { s_randomJobs = on; }
bool randomJobsDefault() { return s_randomJobs; }

static uint32_t questCounter(const State& s, uint8_t kind) {
  switch (kind) {
    case QK_MINE:    return s.blocksMined;
    case QK_PLACE:   return s.blocksPlaced;
    case QK_DEFEAT:  return s.mobsDefeated;
    case QK_SURVIVE: return s.nightsSurvived;
    default:         return 0;
  }
}

// How far along the active quest is, uncapped.
static uint32_t questProgress(const State& s) {
  if (s.quest == QUEST_NONE) return 0;
  const QuestInfo& q = questInfo(s.quest);
  if (q.kind == QK_GATHER) return q.mat < world::B_ITEMS ? s.inv[q.mat] : 0;
  if (q.kind == QK_BRING) return itemCount(s, q.mat);
  if (q.kind == QK_BUILD || q.kind == QK_GOTO) return s.missionTally;
  const uint32_t c = questCounter(s, q.kind);
  return c >= s.questBase ? c - s.questBase : 0;
}

bool questComplete(const State& s) {
  if (s.quest == QUEST_NONE) return false;
  return questProgress(s) >= questInfo(s.quest).need;
}

const char* questText(const State& s) {
  return s.quest == QUEST_NONE ? "" : questInfo(s.quest).hud;
}

static void updateQuest(State& s) {
  if (s.quest == QUEST_NONE) { s.questHave = 0; s.questNeed = 0; return; }
  const QuestInfo& q = questInfo(s.quest);
  const uint32_t have = questProgress(s);
  s.questNeed = q.need;
  s.questHave = (uint16_t)(have > q.need ? q.need : have);
}

void refreshQuest(State& s) { updateQuest(s); }

// ---- items ------------------------------------------------------------------------

uint16_t itemCount(const State& s, uint8_t item) {
  if (item < world::B_ITEMS) return s.inv[item];
  if (isGood(item)) return s.goods[goodKind(item)];
  if (isTool(item) || isSpecial(item)) {
    uint16_t n = 0;
    for (int i = 0; i < SLOT_N; ++i) if (s.slot[i] == item) ++n;
    return n;
  }
  return 0;
}

int giveItem(State& s, uint8_t item, int n) {
  if (n <= 0) return 0;
  if (n > (int)STACK_MAX) n = (int)STACK_MAX;
  // Lava and bedrock are the world's, not things to carry: a placed bedrock
  // block could never be taken back out.
  if (item == world::B_LAVA || item == world::B_BEDROCK || item == world::B_GLOW) return 0;
  if (item < world::B_ITEMS) return giveMat(s, item, n);
  if (isGood(item)) return giveGood(s, goodKind(item), n);
  if (isTool(item)) {
    int k = 0;
    while (k < n && k < SLOT_N && giveTool(s, item)) ++k;
    return k;
  }
  if (isSpecial(item)) {
    const uint8_t kind = specialKind(item);
    if (onBar(s, kind)) { s.owned[kind] = true; return 0; }
    const int i = freeSlotFor(s);
    if (i < 0) return 0;
    s.owned[kind] = true;
    s.slot[i] = item;
    s.dur[i] = 0;
    return 1;
  }
  return 0;
}

// A reward onto the bar, and what will not fit at his feet: never lost.
static void giveOrSpill(State& s, uint8_t item, int n) {
  const int got = giveItem(s, item, n);
  int left = n - got;
  const float x = s.cam.px, y = s.cam.py, z = (float)s.feetZ + 0.3f;
  while (left > 0) {
    if (isTool(item)) {
      spawnDrop(s, item, 1, toolInfo(toolKind(item), toolTier(item)).durability,
                x, y, z, 0.0f, 0.0f, 0.0f, 0);
      --left;
    } else if (item < world::B_ITEMS || isGood(item)) {
      // One pile for the lot: a drop counts to STACK_MAX, and a pile per 255
      // would overrun the sixteen drop slots and recycle the rest away.
      const int k = left > (int)STACK_MAX ? (int)STACK_MAX : left;
      spawnDrop(s, item, (uint16_t)k, 0, x, y, z, 0.0f, 0.0f, 0.0f, 0);
      left -= k;
    } else {
      break;
    }
  }
}

// ---- dawn, the bed and food ---------------------------------------------------------

// The night is over: by the clock, or slept through.
static uint32_t dawnBreaks(State& s) {
  s.phase = PH_DAY;
  s.phaseTick = 0;
  if (s.night < 0xFFFF) ++s.night;
  for (int i = 0; i < MAX_MOBS; ++i) s.mobs[i].alive = false;   // they burn off
  s.sealedTicks = 0;
  ++s.nightsSurvived;
  reachMilestone(s, ML_NIGHT_SURVIVED);
  return EV_DAWN;
}

static void sayLine(State& s, uint8_t who, uint8_t line);

constexpr float BED_SAFE = 10.0f;   // cells: no mob this near, or no sleep

static uint32_t useBed(State& s) {
  if (s.phase != PH_NIGHT) { sayLine(s, WHO_GAME, CL_BED_DAY); return EV_CANT_PLACE; }
  for (int i = 0; i < MAX_MOBS; ++i) {
    const Mob& m = s.mobs[i];
    if (!m.alive) continue;
    const float dx = world::deltaX(s.cam.px, m.x), dy = world::deltaY(s.cam.py, m.y);
    if (dx * dx + dy * dy <= BED_SAFE * BED_SAFE) {
      sayLine(s, WHO_GAME, CL_BED_MOBS);
      return EV_CANT_PLACE;
    }
  }
  s.hasBed = true;
  s.bedX = s.cam.px;
  s.bedY = s.cam.py;
  s.bedWX = world::worldPX(s.cam.px);
  s.bedWY = world::worldPY(s.cam.py);
  const uint32_t ev = dawnBreaks(s);
  sayLine(s, WHO_GAME, CL_BED_OK);
  return ev;
}

static uint32_t eat(State& s, uint8_t kind, int16_t heal) {
  if (s.hp >= s.maxHp) { sayLine(s, WHO_GAME, CL_FULL); return 0; }
  s.hp = (int16_t)(s.hp + heal > s.maxHp ? s.maxHp : s.hp + heal);
  takeGood(s, kind, 1);
  return EV_EAT | EV_HEAL;
}

static uint32_t useGood(State& s, uint8_t kind) {
  if (kind >= GD_COUNT || s.goods[kind] == 0) return 0;
  switch (kind) {
    case GD_APPLE: return eat(s, GD_APPLE, APPLE_HEAL);
    case GD_BREAD: return eat(s, GD_BREAD, BREAD_HEAL);
    case GD_BED:   return useBed(s);
    default:       return 0;      // the compass works by being carried
  }
}

// ---- home -----------------------------------------------------------------------------

static void homePoint(const State& s, float& hx, float& hy) {
  // A mission that sends him somewhere: the compass points there instead.
  if (isMission(s.quest) && questInfo(s.quest).kind == QK_GOTO && s.goalX >= 0) {
    hx = (float)s.goalX + 0.5f; hy = (float)s.goalY + 0.5f;
    return;
  }
  if (world::windowed()) {
    // The world's middle, as the shortest way round from where he stands: the
    // window does not hold it once he is more than 48 cells out.
    int sx, sy;
    world::spawnCell(sx, sy);
    hx = s.cam.px + world::worldDelta(world::worldPX(s.cam.px), (float)sx + 0.5f);
    hy = s.cam.py + world::worldDelta(world::worldPY(s.cam.py), (float)sy + 0.5f);
    return;
  }
  if (s.vilX >= 0) { hx = (float)s.vilX + 0.5f; hy = (float)s.vilY + 0.5f; }
  else { hx = (float)(world::W / 2) + 0.5f; hy = (float)(world::H / 2) + 0.5f; }
}

float homeBearing(const State& s) {
  float hx, hy;
  compassPoint(s, hx, hy);   // home unless the map compass picked another place
  const float dx = world::deltaX(s.cam.px, hx), dy = world::deltaY(s.cam.py, hy);
  if (dx * dx + dy * dy < 1e-8f) return 0.0f;
  constexpr float PI = 3.14159265f, TAU = 6.28318531f;
  float b = fmodf(atan2f(dy, dx) - s.angle, TAU);   // (-TAU, TAU)
  if (notFinite(b)) return 0.0f;
  if (b <= -PI) b += TAU;
  if (b > PI) b -= TAU;
  return b;
}

float homeDistance(const State& s) {
  float hx, hy;
  compassPoint(s, hx, hy);
  const float dx = world::deltaX(s.cam.px, hx), dy = world::deltaY(s.cam.py, hy);
  return sqrtf(dx * dx + dy * dy);
}

// ---- the village ------------------------------------------------------------------

static uint32_t vRand(State& s) {
  s.vrng = s.vrng * 1664525u + 1013904223u;
  return s.vrng >> 8;
}

static float vFrand(State& s) {                     // 0..1
  return (float)(vRand(s) & 0xFFFF) * (1.0f / 65535.0f);
}

static void sayLine(State& s, uint8_t who, uint8_t line) {
  for (int i = 0; i + 1 < CHAT_LINES; ++i) s.chat[i] = s.chat[i + 1];
  s.chat[CHAT_LINES - 1] = ChatLine{ who, line, (uint16_t)CHAT_SHOW };
  s.chatGap = (uint16_t)CHAT_GAP;
  if (who >= VILLAGERS) return;
  Villager& v = s.villagers[who];
  v.quiet = (uint16_t)CHAT_QUIET;
  v.talk = (uint16_t)CHAT_SHOW;
}

// Four villagers on yard cells a body fits in, none on the player's own cell.
// The first stands four ahead of where he faces at the start and one aside,
// down the open street, so the welcome comes from someone he can see without
// a face filling the screen.
static void placeVillagers(State& s) {
  s.vrng = (s.seed ? s.seed : 1u) * 2654435761u + 7u;
  if (s.vilX < 0) return;
  static const int8_t kOff[][2] = {
    { 4, 1 }, { 1, -2 }, { -2, 1 }, { 0, 2 }, { -2, -1 }, { 1, 2 },
    { 3, -1 }, { 2, 0 }, { 2, -1 }, { -1, -2 }, { 2, 2 }, { -2, 2 }, { -2, -2 }, { 2, -2 },
    { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 },
  };
  int n = 0;
  for (const auto& o : kOff) {
    if (n >= VILLAGERS) break;
    const float x = (float)(s.vilX + o[0]) + 0.5f, y = (float)(s.vilY + o[1]) + 0.5f;
    const uint8_t z = world::groundAt(x, y);
    if (!world::fits(z, x, y, VILLAGER_R)) continue;
    Villager& v = s.villagers[n];
    v = Villager{};
    v.x = v.tx = x; v.y = v.ty = y; v.z = z;
    v.name = (uint8_t)n;
    v.look = !inCity() ? (uint8_t)LOOK_FARMER : (n == 3 ? (uint8_t)LOOK_CEO : (uint8_t)LOOK_COMPANY);
    v.alive = true;
    // Facing the player, so the first look at them is a face.
    const float fx = world::deltaX(x, s.cam.px), fy = world::deltaY(y, s.cam.py);
    const float fl = sqrtf(fx * fx + fy * fy);
    if (fl > 1e-4f) { v.hx = (int8_t)(fx / fl * 127.0f); v.hy = (int8_t)(fy / fl * 127.0f); }
    v.leg = (uint16_t)(TICK_HZ + (vRand(s) % (2 * TICK_HZ)));
    v.quiet = (uint16_t)(2 * TICK_HZ * (n + 1));    // they do not all talk at once
    ++n;
  }
  if (n) s.greetIn = (uint16_t)GREET_AT;
  s.introStep = n ? 0 : (uint8_t)INTRO_LINES;
}

static void faceToward(Villager& v, float dx, float dy) {
  const float l = sqrtf(dx * dx + dy * dy);
  if (l < 1e-4f) return;
  v.hx = (int8_t)(dx / l * 127.0f);
  v.hy = (int8_t)(dy / l * 127.0f);
}

// He walks up with no quest: the villager's next one, as a chat line.
static uint32_t offerQuest(State& s, int who) {
  const uint8_t q = (uint8_t)(who * QUESTS_PER + s.questStep[who]);
  s.quest = q;
  s.questGiver = (uint8_t)who;
  s.questBase = questCounter(s, questInfo(q).kind);
  updateQuest(s);
  sayLine(s, (uint8_t)who, questInfo(q).offerLine);
  return EV_QUEST;
}

// The next written mission, from its giver. A place it names is looked up
// now, once, so the goal holds still while he works on it.
static uint32_t offerMission(State& s, int who) {
  const Mission& m = kMission[s.missionStep];
  s.quest = (uint8_t)(MISSION_Q0 + s.missionStep);
  s.questGiver = (uint8_t)who;
  s.questBase = questCounter(s, m.q.kind);
  s.missionTally = 0;
  s.goalX = s.goalY = -1;
  s.goalZ = 0;
  int gx, gy, gz;
  if (m.place != world::PL_NONE && world::townPlace(m.place, gx, gy, gz)) {
    s.goalX = (int16_t)gx; s.goalY = (int16_t)gy; s.goalZ = (uint8_t)gz;
  }
  updateQuest(s);
  sayLine(s, (uint8_t)who, m.q.offerLine);
  return EV_QUEST;
}

// Inside the mission's square round its place, wrapped.
static bool nearGoal(const State& s, float x, float y, int reach) {
  if (s.goalX < 0) return true;
  const float dx = world::deltaX((float)s.goalX + 0.5f, x);
  const float dy = world::deltaY((float)s.goalY + 0.5f, y);
  const float r = (float)reach + 0.5f;
  return dx >= -r && dx <= r && dy >= -r && dy <= r;
}

// A block went down at (x, y): a building mission counts it if it is the
// right block in the right place.
static void notePlaced(State& s, uint8_t mat, int x, int y) {
  if (!isMission(s.quest)) return;
  const Mission& m = kMission[s.quest - MISSION_Q0];
  if (m.q.kind != QK_BUILD) return;
  if (m.q.mat != BUILD_ANY && m.q.mat != mat) return;
  if (!nearGoal(s, (float)x + 0.5f, (float)y + 0.5f, m.reach)) return;
  if (s.missionTally < 0xFFFF) ++s.missionTally;
  updateQuest(s);
}

// A go-to mission: there yet? Square reach round the place, and the height
// rule: on a roof, or dug down to it.
static bool missionArrived(const State& s) {
  if (!isMission(s.quest)) return false;
  const Mission& m = kMission[s.quest - MISSION_Q0];
  if (m.q.kind != QK_GOTO || s.goalX < 0) return false;
  if (!nearGoal(s, s.cam.px, s.cam.py, m.reach)) return false;
  if (m.zMode == MZ_ABOVE) return s.feetZ >= s.goalZ;
  if (m.zMode == MZ_BELOW) return s.feetZ <= s.goalZ + 1;
  return true;
}

// He comes back with it done: points, the item, and the chain moves on. The
// villager may speak again soon, so the next offer follows the thanks.
static uint32_t payQuest(State& s, int who) {
  const QuestInfo& q = questInfo(s.quest);
  const bool mission = isMission(s.quest);
  if (q.kind == QK_GATHER) takeItem(s, q.mat, q.need);
  if (q.kind == QK_BRING) {
    if (q.mat < world::B_ITEMS) takeItem(s, q.mat, q.need);
    else if (isGood(q.mat)) takeGood(s, goodKind(q.mat), q.need);
  }
  s.points += q.points;
  if (q.item != ITEM_NONE && q.itemN) giveOrSpill(s, q.item, q.itemN);
  s.quest = QUEST_NONE;
  s.missionTally = 0;
  s.goalX = s.goalY = -1;
  if (mission) { if (s.missionStep < MISSION_N) ++s.missionStep; }
  else if (s.questStep[who] < QUESTS_PER) ++s.questStep[who];
  if (s.questsDone < 0xFFFF) ++s.questsDone;
  updateQuest(s);
  reachMilestone(s, ML_FIRST_QUEST);
  sayLine(s, (uint8_t)who, CL_THANKS);
  s.villagers[who].quiet = (uint16_t)CHAT_GAP;
  return EV_QUEST;
}

static uint32_t villagerStep(State& s) {
  for (int i = 0; i < CHAT_LINES; ++i) if (s.chat[i].ticks) --s.chat[i].ticks;
  if (s.chatGap) --s.chatGap;
  if (s.hurtWarnCool) --s.hurtWarnCool;
  // A go-to mission pays where he stands, the giver's thanks over the chat:
  // walking back across the map to be told "well done" is no game.
  if (!s.worldGone && missionArrived(s)) {
    s.missionTally = 1;
    return payQuest(s, s.questGiver < VILLAGERS ? s.questGiver : 0);
  }
  if (s.vilX < 0 || s.worldGone) return 0;

  const float cx = (float)s.vilX + 0.5f, cy = (float)s.vilY + 0.5f;
  int nearest = -1;
  float best = 1e9f;
  for (int i = 0; i < VILLAGERS; ++i) {
    Villager& v = s.villagers[i];
    if (!v.alive) continue;
    if (v.quiet) --v.quiet;
    if (v.talk) --v.talk;

    // The ground can leave from under them: a blast, his digging. They come
    // down with it and never hurt from the fall.
    {
      const uint8_t sfc = world::surfaceUnder((int)v.x, (int)v.y, (int)v.z);
      v.z = (sfc == world::NO_SURFACE) ? world::groundAt(v.x, v.y) : sfc;
    }

    const float px = world::deltaX(v.x, s.cam.px), py = world::deltaY(v.y, s.cam.py);
    const float pd = sqrtf(px * px + py * py);
    if (pd < best) { best = pd; nearest = i; }

    // Talking: stand still and look at him.
    if (v.talk) { faceToward(v, px, py); continue; }

    if (v.leg) --v.leg;
    if (!v.leg) {
      // A new leg: half the time a stroll to a yard cell, half a rest. Too far
      // from home, the stroll goes back to the middle.
      v.walking = (vRand(s) & 1u) != 0;
      const float hx = world::deltaX(cx, v.x), hy = world::deltaY(cy, v.y);
      if (hx * hx + hy * hy > VILLAGER_LEASH * VILLAGER_LEASH) {
        v.walking = true;
        v.tx = cx; v.ty = cy;
      } else if (v.walking) {
        v.tx = cx + (vFrand(s) * 2.0f - 1.0f) * 3.0f;
        v.ty = cy + (vFrand(s) * 2.0f - 1.0f) * 3.0f;
      }
      v.leg = (uint16_t)(TICK_HZ + (vRand(s) % (3 * TICK_HZ)));
    }
    if (!v.walking) continue;

    float dx = world::deltaX(v.x, v.tx), dy = world::deltaY(v.y, v.ty);
    const float dl = sqrtf(dx * dx + dy * dy);
    if (dl < 0.15f) { v.walking = false; continue; }
    const float step = VILLAGER_SPEED / (float)TICK_HZ;
    dx = dx / dl * step; dy = dy / dl * step;

    // Never into him. A step that would come within reach of the player is
    // not taken, and the leg ends: they wait for him to pass.
    const float nx = v.x + dx - s.cam.px, ny = v.y + dy - s.cam.py;
    const float keep = PLAYER_RADIUS + VILLAGER_R + 0.15f;
    if (nx * nx + ny * ny < keep * keep && pd > 1e-4f &&
        nx * nx + ny * ny < px * px + py * py) {
      v.walking = false;
      continue;
    }

    const float wasX = v.x, wasY = v.y;
    slide(v.x, v.y, dx, dy, VILLAGER_R, (int)v.z);
    const float mx = world::deltaX(wasX, v.x), my = world::deltaY(wasY, v.y);
    const float moved = sqrtf(mx * mx + my * my);
    v.walk += moved;
    if (moved > 1e-4f) faceToward(v, mx, my);
    else v.walking = false;                        // a wall: rest and try again
    const uint8_t sfc = world::surfaceUnder((int)v.x, (int)v.y, (int)v.z);
    v.z = (sfc == world::NO_SURFACE) ? world::groundAt(v.x, v.y) : sfc;
  }

  // -- the intro: the greeter's lines, in order, and nobody else until they
  // are all said. From the villager placed in front of him, or whoever is
  // nearest if that one is gone.
  if (s.introStep < INTRO_LINES) {
    if (s.greetIn && --s.greetIn) return 0;
    const int who = s.villagers[0].alive ? 0 : nearest;
    if (who < 0) { s.introStep = (uint8_t)INTRO_LINES; return 0; }
    sayLine(s, (uint8_t)who, kIntro[s.introStep]);
    ++s.introStep;
    s.greetIn = (uint16_t)CHAT_GAP;
    return 0;
  }
  if (s.chatGap || nearest < 0) return 0;

  // -- warnings, in context, from whoever is near: the dark coming, the dark
  // here. Once a day each, and they outrank small talk and quests.
  if (best <= WARN_NEAR) {
    const uint32_t len = dayTicks();
    if (s.phase == PH_DAY && s.phaseTick >= len - len / 4 && s.warnedDusk != s.night) {
      s.warnedDusk = s.night;
      sayLine(s, (uint8_t)nearest, CL_WARN_DUSK);
      return 0;
    }
    if (s.phase == PH_NIGHT && s.warnedNight != s.night) {
      s.warnedNight = s.night;
      sayLine(s, (uint8_t)nearest, CL_WARN_NIGHT);
      return 0;
    }
  }
  if (best > CHAT_NEAR) return 0;
  Villager& v = s.villagers[nearest];
  if (v.quiet) return 0;

  // -- his quest: given when you have none, paid when you bring it back done.
  // The written missions come from their own giver; anyone else sends him
  // there. A giver who is gone hands the job to whoever is near.
  if (!s.randomJobs) {
    if (s.quest == QUEST_NONE && s.missionStep < MISSION_N) {
      const int g = kMission[s.missionStep].giver;
      if (g == nearest || g >= VILLAGERS || !s.villagers[g].alive) return offerMission(s, nearest);
      sayLine(s, (uint8_t)nearest, (uint8_t)((inCity() ? CL_SEE_CITY0 : CL_SEE0) + g));
      return 0;
    }
  } else if (s.quest == QUEST_NONE && s.questStep[nearest] < QUESTS_PER) {
    return offerQuest(s, nearest);
  }
  if (s.quest != QUEST_NONE && s.questGiver == nearest) {
    if (questComplete(s)) return payQuest(s, nearest);
    sayLine(s, (uint8_t)nearest, CL_NOT_YET);
    return 0;
  }

  // -- hurt: someone tells him to eat, once a minute at most.
  if (s.hp * 2 <= s.maxHp && !s.hurtWarnCool) {
    s.hurtWarnCool = (uint16_t)(60 * TICK_HZ);
    sayLine(s, (uint8_t)nearest, CL_WARN_HURT);
    return 0;
  }

  // -- otherwise his own topic, the next one in order.
  const uint8_t who = v.name < VILLAGERS ? v.name : (uint8_t)nearest;
  sayLine(s, (uint8_t)nearest, kTopic[who][v.topic % TOPICS]);
  v.topic = (uint8_t)((v.topic + 1) % TOPICS);
  return 0;
}

// ---- the console ---------------------------------------------------------------------

void setTimeOfDay(State& s, int phase, float frac) {
  if (notFinite(frac)) frac = frac > 0.0f ? 1.0f : 0.0f;
  frac = frac < 0.0f ? 0.0f : (frac > 1.0f ? 1.0f : frac);
  if (phase == PH_NIGHT) {
    if (s.phase != PH_NIGHT) s.spawnTimer = 0;
    s.phase = PH_NIGHT;
  } else {
    if (s.phase == PH_NIGHT) {
      for (int i = 0; i < MAX_MOBS; ++i) s.mobs[i].alive = false;
      s.sealedTicks = 0;
    }
    s.phase = PH_DAY;
  }
  const uint32_t len = s.phase == PH_DAY ? dayTicks() : nightTicks();
  uint32_t t = (uint32_t)(frac * (float)len);
  if (t >= len) t = len - 1;
  s.phaseTick = t;
}

bool teleport(State& s, float x, float y) {
  if (notFinite(x) || notFinite(y)) return false;
  const float lo = 2.5f;
  const float hx = (float)world::W - 2.5f, hy = (float)world::H - 2.5f;
  x = x < lo ? lo : (x > hx ? hx : x);
  y = y < lo ? lo : (y > hy ? hy : y);
  const int bx = (int)x, by = (int)y;
  for (int r = 0; r <= 4; ++r) {
    for (int dy = -r; dy <= r; ++dy) {
      for (int dx = -r; dx <= r; ++dx) {
        if ((dx < 0 ? -dx : dx) != r && (dy < 0 ? -dy : dy) != r) continue;
        const int cx = bx + dx, cy = by + dy;
        if (world::isBedrock(cx, cy) || !world::standable(cx, cy)) continue;
        const float px = r ? (float)cx + 0.5f : x, py = r ? (float)cy + 0.5f : y;
        const uint8_t z = world::groundAt(px, py);
        if (!world::fits(z, px, py, PLAYER_RADIUS)) continue;
        if (s.aimValid) world::resetDamage(s.aimX, s.aimY, s.aimZ);
        s.aimValid = false;
        s.cam.px = px;
        s.cam.py = py;
        s.feetZ = z;
        s.footZ = (float)z;
        s.airborne = false;
        s.jumpVel = 0.0f;
        s.airDX = s.airDY = 0.0f;
        s.eyeZ = (float)z + raycast::EYE;
        s.eyeVel = 0.0f;
        s.cam.z = s.eyeZ;
        s.hooked = false;
        s_flowAge = FLOW_PERIOD;
        return true;
      }
    }
  }
  return false;
}

int spawnMob(State& s, uint8_t kind, int n) {
  if (kind >= MOB_COUNT || n <= 0 || s.worldGone) return 0;
  if (n > MAX_MOBS) n = MAX_MOBS;
  int made = 0;
  for (int tries = 0; tries < 400 && made < n; ++tries) {
    int slot = -1;
    for (int i = 0; i < MAX_MOBS; ++i) if (!s.mobs[i].alive) { slot = i; break; }
    if (slot < 0) break;
    const float a = frand(s) * 6.2831853f;
    const float d = 6.0f + frand(s) * 6.0f;
    const int x = world::wrapX((int)floorf(s.cam.px + cosf(a) * d));
    const int y = world::wrapY((int)floorf(s.cam.py + sinf(a) * d));
    if (world::isBedrock(x, y) || !world::standable(x, y)) continue;
    const float fx = (float)x + 0.5f, fy = (float)y + 0.5f;
    const uint8_t z = world::groundAt(fx, fy);
    if (!world::fits(z, fx, fy, MOB_RADIUS)) continue;
    Mob& m = s.mobs[slot];
    m = Mob{};
    m.alive = true;
    m.kind = kind;
    m.hp = kMob[kind].hp;
    m.x = fx; m.y = fy; m.z = z;
    m.bestDist = 1e9f;
    m.side = (uint8_t)(nextRand(s) & 1u);
    m.voice = (uint16_t)(TICK_HZ + nextRand(s) % (uint32_t)(5 * TICK_HZ));
    m.state = MS_ALERT;
    m.memX = (uint8_t)s.cam.px;
    m.memY = (uint8_t)s.cam.py;
    ++made;
  }
  return made;
}

int killMobs(State& s) {
  int n = 0;
  for (int i = 0; i < MAX_MOBS; ++i)
    if (s.mobs[i].alive) { s.mobs[i].alive = false; ++n; }
  for (int i = 0; i < MAX_ARROWS; ++i) s.arrows[i].alive = false;
  return n;
}

void healFull(State& s) {
  if (s.dead) return;
  s.hp = s.maxHp;
  s.burn = 0;
  s.hurtFlash = 0;
}

void setGodMode(State& s, bool on) { s.god = on; }
void setPoints(State& s, uint32_t n) { s.points = n; }
void newRun(State& s, uint32_t seed, world::GenProgress progress, void* ctx) {
  begin(s, seed, progress, ctx);
}

bool respawn(State& s) {
  if (!s.dead || !s.hasBed) return false;
  s.dead = false;
  s.hp = s.maxHp;
  s.burn = 0;
  s.hurtFlash = 0;
  s.iframes = (uint16_t)(3 * TICK_HZ);
  killMobs(s);
  s.phase = PH_DAY;
  s.phaseTick = 0;
  s.sealedTicks = 0;
  if (world::windowed()) {
    if (!teleportWorld(s, s.bedWX, s.bedWY)) {
      int sx, sy;
      world::spawnCell(sx, sy);
      teleportWorld(s, (float)sx + 0.5f, (float)sy + 0.5f);
    }
    return true;
  }
  if (!teleport(s, s.bedX, s.bedY)) {
    float hx, hy;
    homePoint(s, hx, hy);
    teleport(s, hx, hy);
  }
  return true;
}
