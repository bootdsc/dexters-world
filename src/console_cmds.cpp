// =============================================================================
//  console_cmds.cpp -- the game's console commands, bound at startup
//
//  console::init() calls bindGameCommands() once. Each command is a static
//  const console::Command (it stays in flash) and one add() below. They act on
//  the run the app names with console::setGame(); with none named, each one
//  says so. Every reply is one line or two, an error starts with "error:", and
//  no input can crash a command: every number is range-checked and every name
//  looked up before the game is touched, and the game's console functions
//  (game.h, "console commands") are themselves safe for any input.
//
//  The renderer and the HUD (dist, fps, diag) are reached through
//  console::RenderHooks, which console_view.cpp fills in every drawing build,
//  so this file links without a renderer in the host tests.
// =============================================================================
#include "console.h"

#include <stdio.h>
#include <string.h>

#include "game.h"
#include "raycast.h"
#include "world.h"

namespace console {
namespace {

game::State* s_game = nullptr;
void (*s_newWorld)(uint32_t seed) = nullptr;
// The renderer and the HUD, set by console_view.cpp. Constant-initialised, so
// a setting made by another file's static initialiser is never overwritten.
RenderHooks s_render = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};

// Lowercase, so names compare without case.
inline char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }
bool same(const char* a, const char* b) {
  if (!a || !b) return false;
  for (; *a && *b; ++a, ++b)
    if (lower(*a) != lower(*b)) return false;
  return *a == *b;
}

// The run, or nullptr after telling the player there is none.
game::State* run() {
  if (!s_game) error("No game is running.");
  return s_game;
}

// A typed word quoted back, short.
const char* shown(const char* a, char* buf, size_t n) {
  snprintf(buf, n, "%s", a);
  if (strlen(a) >= n - 1 && n > 4) memcpy(buf + n - 4, "...", 4);
  return buf;
}

// ---- items: the names typed for them -----------------------------------------
//
// Every item giveItem() takes. Lava and bedrock are not items (giveItem gives
// none), and a pickup lives only on the floor.

struct ItemName { const char* name; uint8_t id; };

const ItemName kItems[] = {
  {"grass", world::B_GRASS}, {"dirt", world::B_DIRT}, {"stone", world::B_STONE},
  {"wood", world::B_WOOD}, {"leaves", world::B_LEAVES}, {"coal", world::B_COAL},
  {"iron", world::B_IRON}, {"sand", world::B_SAND}, {"snow", world::B_SNOW},
  {"brick", world::B_BRICK}, {"plank", world::B_PLANK}, {"masonry", world::B_MASONRY},
  {"torch", world::B_TORCH}, {"diamond", world::B_DIAMOND},
  {"glass", world::B_GLASS}, {"neon", world::B_NEON}, {"sign", world::B_SIGN},
  {"apple", game::ITEM_APPLE}, {"bread", game::ITEM_BREAD}, {"bed", game::ITEM_BED},
  {"compass", game::ITEM_COMPASS},
  {"wood_pick", game::toolId(game::TK_PICK, game::TT_WOOD)},
  {"stone_pick", game::toolId(game::TK_PICK, game::TT_STONE)},
  {"iron_pick", game::toolId(game::TK_PICK, game::TT_IRON)},
  {"diamond_pick", game::toolId(game::TK_PICK, game::TT_DIAMOND)},
  {"wood_sword", game::toolId(game::TK_SWORD, game::TT_WOOD)},
  {"stone_sword", game::toolId(game::TK_SWORD, game::TT_STONE)},
  {"iron_sword", game::toolId(game::TK_SWORD, game::TT_IRON)},
  {"diamond_sword", game::toolId(game::TK_SWORD, game::TT_DIAMOND)},
  {"shop", game::specialId(game::SI_SHOP)},
  {"xl_pick", game::specialId(game::SI_XL_PICK)},
  {"super_pick", game::specialId(game::SI_SUPER_PICK)},
  {"rod_pick", game::specialId(game::SI_ROD_PICK)},
  {"tnt_pick", game::specialId(game::SI_TNT_PICK)},
  {"ultra_pick", game::specialId(game::SI_ULTRA_PICK)},
  {"mega_dynamite", game::specialId(game::SI_MEGA_DYNAMITE)},
  {"meteor", game::specialId(game::SI_METEOR)},
  {"black_hole", game::specialId(game::SI_BLACK_HOLE)},
  {"world_ender", game::specialId(game::SI_WORLD_ENDER)},
  {"frame", game::specialId(game::SI_FRAME)},
  {"creator", game::specialId(game::SI_CREATOR)},
  {"eraser", game::specialId(game::SI_ERASER)},
  {"speed_juice", game::specialId(game::SI_JUICE_SPEED)},
  {"jump_juice", game::specialId(game::SI_JUICE_JUMP)},
  {"glow_juice", game::specialId(game::SI_JUICE_GLOW)},
  {"big_juice", game::specialId(game::SI_JUICE_BIG)},
  {"tiny_juice", game::specialId(game::SI_JUICE_TINY)},
  {"bouncy_juice", game::specialId(game::SI_JUICE_BOUNCY)},
  {"plunger", game::specialId(game::SI_PLUNGER)},
  {"bubble_wand", game::specialId(game::SI_BUBBLE_WAND)},
  {"ball_cannon", game::specialId(game::SI_BALL_CANNON)},
  {"waystone", game::specialId(game::SI_WAYSTONE)},
  {"map_compass", game::specialId(game::SI_MAP_COMPASS)},
  {"hat_box", game::specialId(game::SI_HAT_BOX)},
  {"pet_rock", game::specialId(game::SI_PET_ROCK)},
};
constexpr int ITEM_N = (int)(sizeof(kItems) / sizeof(kItems[0]));
// Every block but lava, bedrock and glow, every good, tool and shop item: a new one
// in game.h fails here until it has a typed name.
static_assert(ITEM_N == (world::B_COUNT - 3) + game::GD_COUNT + game::TOOL_N + game::SI_COUNT,
              "every item has a typed name");

const char* itemName(int i) { return (i >= 0 && i < ITEM_N) ? kItems[i].name : nullptr; }
int itemFind(const char* name) {
  for (int i = 0; i < ITEM_N; ++i)
    if (same(name, kItems[i].name)) return i;
  return -1;
}

// ---- mobs: the names the game shows, and the code names as aliases ------------

const char* const kMobNames[] = {"mirewalker", "puffcap", "birchling"};
const char* const kMobShown[] = {"Mirewalker", "Puffcap", "Birchling"};
const char* const kMobCode[]  = {"zombie", "creeper", "skeleton"};
static_assert(sizeof(kMobNames) / sizeof(kMobNames[0]) == game::MOB_COUNT, "a name per mob");

int mobFind(const char* name) {
  for (int i = 0; i < game::MOB_COUNT; ++i)
    if (same(name, kMobNames[i]) || same(name, kMobCode[i])) return i;
  return -1;
}

// ---- the clock -----------------------------------------------------------------
//
// A 24-hour clock over the two phases: the day runs 6:00 to 18:00 (sunrise at
// its start, sunset in its last quarter), the night 18:00 to 6:00, whatever
// their tunable lengths. Worked example: hour 12 is phase day, frac 0.5; hour 0
// is phase night, frac 0.5; hour 6 is day, frac 0; hour 19.5 is night, 0.125.

void setHour(game::State& s, float hour) {
  if (hour >= 24.0f) hour -= 24.0f;
  if (hour < 0.0f) hour = 0.0f;
  if (hour >= 6.0f && hour < 18.0f)
    game::setTimeOfDay(s, game::PH_DAY, (hour - 6.0f) / 12.0f);
  else
    game::setTimeOfDay(s, game::PH_NIGHT, (hour >= 18.0f ? hour - 18.0f : hour + 6.0f) / 12.0f);
}

float hourOf(const game::State& s) {
  const bool day = s.phase == game::PH_DAY;
  const uint32_t len = day ? game::dayTicks() : game::nightTicks();
  const float frac = len ? (float)s.phaseTick / (float)len : 0.0f;
  const float h = (day ? 6.0f : 18.0f) + 12.0f * frac;
  return h >= 24.0f ? h - 24.0f : h;
}

// =============================================================================
//  completion
// =============================================================================

const char* completeItem(int arg, int i) { return arg == 0 ? itemName(i) : nullptr; }
const char* completeMob(int arg, int i) {
  return (arg == 0 && i >= 0 && i < game::MOB_COUNT) ? kMobNames[i] : nullptr;
}
const char* completeTime(int arg, int i) {
  static const char* const k[] = {"dawn", "day", "dusk", "night"};
  return (arg == 0 && i >= 0 && i < 4) ? k[i] : nullptr;
}
const char* completeOnOff(int arg, int i) {
  static const char* const k[] = {"on", "off"};
  return (arg == 0 && i >= 0 && i < 2) ? k[i] : nullptr;
}
const char* completeTunable(int arg, int i) {
  if (arg != 0 || i < 0 || i >= game::tuneCount()) return nullptr;
  return game::tuneInfo(i).name;
}
const char* completeDist(int arg, int i) { return (arg == 0 && i == 0) ? "auto" : nullptr; }

// An on/off argument: true with *on set, or false after replying the error.
bool argOnOff(const char* a, const char* what, bool* on) {
  if (same(a, "on") || same(a, "1")) { *on = true; return true; }
  if (same(a, "off") || same(a, "0")) { *on = false; return true; }
  error("%s: expected on or off.", what);
  return false;
}

// =============================================================================
//  the commands
// =============================================================================

constexpr int GIVE_MAX = game::STACK_MAX;

void cmdGive(const Args& a) {
  const int idx = itemFind(a[0]);
  char b[24];
  if (idx < 0) { error("give: no item called \"%s\". Tab lists them.", shown(a[0], b, sizeof b)); return; }
  int32_t n = 1;
  if (a.n > 1 && !argInt(a[1], "count", 1, GIVE_MAX, &n)) return;
  game::State* s = run();
  if (!s) return;
  const uint8_t id = kItems[idx].id;
  const char* nm = kItems[idx].name;
  if (game::isSpecial(id) && game::onBar(*s, game::specialKind(id))) {
    reply("The %s is already on your bar.", nm);
    return;
  }
  const int got = game::giveItem(*s, id, (int)n);
  if (got <= 0) { error("give: no room on the bar for %s.", nm); return; }
  if (got < n) reply("Gave %d %s, all the bar takes.", got, nm);
  else reply("Gave %d %s.", got, nm);
}

void cmdTime(const Args& a) {
  float hour;
  if (same(a[0], "dawn")) hour = 6.0f;
  else if (same(a[0], "day")) hour = 12.0f;
  else if (same(a[0], "dusk")) hour = 16.5f;     // halfway down the sunset
  else if (same(a[0], "night")) hour = 0.0f;
  else if (parseFloat(a[0], 0.0f, 24.0f, &hour) != Num::Ok) {
    error("time: expected day, night, dawn, dusk or an hour 0 to 24.");
    return;
  }
  game::State* s = run();
  if (!s) return;
  setHour(*s, hour);
  const int mins = (int)(hourOf(*s) * 60.0f + 0.5f) % (24 * 60);
  reply("Time %d:%02d, %s.", mins / 60, mins % 60, s->phase == game::PH_DAY ? "day" : "night");
}

void cmdTp(const Args& a) {
  // World cells: 0 to 95 on Small, the whole map on a bigger world.
  const int top = world::worldCells() - 1;
  int32_t x, y;
  if (!argInt(a[0], "x", 0, top, &x)) return;
  if (!argInt(a[1], "y", 0, top, &y)) return;
  game::State* s = run();
  if (!s) return;
  if (!game::teleportWorld(*s, (float)x + 0.5f, (float)y + 0.5f)) {
    error("tp: nowhere to stand near %ld, %ld.", (long)x, (long)y);
    return;
  }
  reply("Teleported to %d, %d.", (int)world::worldPX(s->cam.px), (int)world::worldPY(s->cam.py));
}

void cmdSpawn(const Args& a) {
  const int kind = mobFind(a[0]);
  if (kind < 0) { error("spawn: expected mirewalker, puffcap or birchling."); return; }
  int32_t n = 1;
  if (a.n > 1 && !argInt(a[1], "count", 1, game::MAX_MOBS, &n)) return;
  game::State* s = run();
  if (!s) return;
  const int made = game::spawnMob(*s, (uint8_t)kind, (int)n);
  if (made <= 0) { error("spawn: no room for another mob here."); return; }
  reply("Spawned %d %s%s.", made, kMobShown[kind], made == 1 ? "" : "s");
}

void cmdKill(const Args&) {
  game::State* s = run();
  if (!s) return;
  const int n = game::killMobs(*s);
  if (n == 0) reply("No mobs to remove.");
  else reply("Removed %d mob%s.", n, n == 1 ? "" : "s");
}

void cmdHeal(const Args&) {
  game::State* s = run();
  if (!s) return;
  if (s->dead) { error("heal: you are dead. Start a new world."); return; }
  game::healFull(*s);
  reply("Health %d of %d.", (int)s->hp, (int)s->maxHp);
}

void cmdGod(const Args& a) {
  game::State* s = run();
  if (!s) return;
  bool on = !s->god;
  if (a.n > 0 && !argOnOff(a[0], "god", &on)) return;
  game::setGodMode(*s, on);
  reply("%s", s->god ? "God mode on: nothing hurts you." : "God mode off.");
}

void cmdPoints(const Args& a) {
  int32_t p;
  if (!argInt(a[0], "points", 0, 999999999, &p)) return;
  game::State* s = run();
  if (!s) return;
  game::setPoints(*s, (uint32_t)p);
  reply("Points %lu.", (unsigned long)s->points);
}

// A world size by name, or -1.
int sizeFind(const char* a) {
  for (int i = 0; i < world::WS_COUNT; ++i)
    if (same(a, world::sizeName((world::WorldSize)i))) return i;
  return -1;
}

const char* completeSize(int arg, int i) {
  if (arg != 0 && arg != 1) return nullptr;
  if (i < 0 || i >= world::WS_COUNT) return nullptr;
  static const char* const kSizes[] = { "small", "medium", "large", "globe" };
  return kSizes[i];
}

void cmdNewWorld(const Args& a) {
  game::State* s = run();
  if (!s) return;
  // The size: named after the seed or alone; otherwise this world's again.
  int size = world::worldSize();
  int nSeed = a.n;
  if (a.n > 0) {
    const int found = sizeFind(a[a.n - 1]);
    if (found >= 0) { size = found; --nSeed; }
    else if (a.n == 2) {
      error("newworld: the size is small, medium, large or globe.");
      return;
    }
  }
  if (nSeed > 1) { error("newworld: the size is small, medium, large or globe."); return; }
  uint32_t seed = 0;
  if (nSeed > 0) {
    // Any seed the game can print: a whole number 0 to 4294967295.
    const char* p = a[0];
    uint64_t v = 0;
    bool ok = *p != 0;
    for (; *p && ok; ++p) {
      ok = *p >= '0' && *p <= '9';
      v = v * 10 + (uint64_t)(*p - '0');
      if (v > 0xFFFFFFFFull) ok = false;
    }
    if (!ok) { error("newworld: the seed is a whole number 0 to 4294967295."); return; }
    seed = (uint32_t)v;
  } else {
    // A seed nobody chose: the run's dice, stirred.
    uint32_t x = s->rng ^ (s->seed * 2654435761u) ^ 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    seed = x;
  }
  world::setNextSize((world::WorldSize)size);
  if (s_newWorld) s_newWorld(seed);
  else game::newRun(*s, seed);
  if (size == world::WS_SMALL) reply("New world, seed %lu.", (unsigned long)seed);
  else reply("New world, seed %lu, %s, %d cells.", (unsigned long)seed,
             world::sizeName((world::WorldSize)size), world::sizeCells((world::WorldSize)size));
}

void cmdKeepWalk(const Args& a) {
  game::State* s = run();
  if (!s) return;
  bool on = !s->keepWalk;
  if (a.n > 0 && !argOnOff(a[0], "keepwalk", &on)) return;
  if (on) {
    if (s->dead) { error("keepwalk: you are dead. Start a new world."); return; }
    game::keepWalkStart(*s);
    reply("Keepwalk on: any movement key stops it.");
  } else {
    game::keepWalkStop(*s);
    reply("Keepwalk off.");
  }
}

void cmdSeed(const Args&) {
  game::State* s = run();
  if (!s) return;
  reply("Seed %lu.", (unsigned long)s->seed);
}

void cmdTunables(const Args&) {
  const int n = game::tuneCount();
  if (n <= 0) { info("No tunables in this build."); return; }
  char line[LINE_CHARS + 1];
  int L = 0;
  for (int i = 0; i < n; ++i) {
    const char* nm = game::tuneInfo(i).name;
    const int ln = (int)strlen(nm);
    if (L && L + 2 + ln > LINE_CHARS) { line[L] = 0; info("%s", line); L = 0; }
    if (L) { line[L++] = ' '; line[L++] = ' '; }
    for (int k = 0; k < ln && L < LINE_CHARS; ++k) line[L++] = nm[k];
  }
  line[L] = 0;
  if (L) info("%s", line);
  info("get <name> shows one; set <name> <value> changes it.");
}

const game::TuneInfo* tunableArg(const char* name, const char* cmd) {
  const game::TuneInfo* t = game::findTune(name);
  if (!t) {
    char b[24];
    error("%s: no tunable called \"%s\". Try tunables.", cmd, shown(name, b, sizeof b));
  }
  return t;
}

void showTunable(const game::TuneInfo& t) {
  char b0[24], b1[24], b2[24];
  reply("%s = %s (%s to %s)", t.name, fmtFloat(b0, sizeof b0, *t.value),
        fmtFloat(b1, sizeof b1, t.min), fmtFloat(b2, sizeof b2, t.max));
  if (t.help && *t.help) info("%s", t.help);
}

void cmdGet(const Args& a) {
  const game::TuneInfo* t = tunableArg(a[0], "get");
  if (t) showTunable(*t);
}

void cmdSet(const Args& a) {
  const game::TuneInfo* t = tunableArg(a[0], "set");
  if (!t) return;
  float v;
  if (!argFloat(a[1], t->name, t->min, t->max, &v)) return;
  if (!game::setTune(t->name, v)) { error("set: %s refused that value.", t->name); return; }
  char b[24];
  reply("%s = %s", t->name, fmtFloat(b, sizeof b, *t->value));
}

void cmdDist(const Args& a) {
  const bool isAuto = same(a[0], "auto");
  float d = 0.0f;
  if (!isAuto && !argFloat(a[0], "cells", 2.0f, raycast::MAX_DIST_CAP, &d)) return;
  if (!s_render.setMaxDist || !s_render.maxDist) { error("dist: not in this build."); return; }
  if (isAuto) {
    if (s_render.setDistOverride) s_render.setDistOverride(false);
    reply("Draw distance automatic.");
    return;
  }
  if (s_render.setDistOverride) s_render.setDistOverride(true);
  s_render.setMaxDist(d);
  char b[24];
  reply("Draw distance %s cells, fixed.", fmtFloat(b, sizeof b, s_render.maxDist(), 1));
}

void cmdFps(const Args&) {
  uint32_t period = 0, draw = 0, wire = 0;
  char b[24];
  if (s_render.frameTiming && s_render.frameTiming(&period, &draw, &wire) && period > 0) {
    fmtFloat(b, sizeof b, 1e6f / (float)period, 1);
    reply("%s fps: draw %lu ms, wire %lu ms.", b, (unsigned long)((draw + 500) / 1000),
          (unsigned long)((wire + 500) / 1000));
    return;
  }
  const int x10 = tickFpsX10();
  if (x10 <= 0) { info("No frame rate yet: give it half a second."); return; }
  reply("%d.%d fps.", x10 / 10, x10 % 10);
}

void cmdDiag(const Args& a) {
  bool on = !(s_render.diagnostics && s_render.diagnostics());
  if (a.n > 0 && !argOnOff(a[0], "diag", &on)) return;
  if (!s_render.setDiagnostics || !s_render.diagnostics) {
    error("diag: the diagnostics plate is not in this build.");
    return;
  }
  s_render.setDiagnostics(on);
  reply("Diagnostics %s.", s_render.diagnostics() ? "on" : "off");
}

void cmdQuest(const Args&) {
  game::State* s = run();
  if (!s) return;
  const char* t = game::questText(*s);
  if (!game::questActive(*s) || !t || !*t) { reply("No quest right now."); return; }
  game::refreshQuest(*s);   // the count and "Done" from the same inventory read
  reply("%s: %s, %u of %u%s", game::villagerName(s->questGiver), t, (unsigned)s->questHave,
        (unsigned)s->questNeed, game::questComplete(*s) ? ". Done: go back to them." : ".");
}

// The world option for jobs: the written missions (off, the default) or the
// old random chains. It applies from the next new world.
void cmdJobs(const Args& a) {
  bool on = game::randomJobsDefault();
  if (a.n > 0 && !argOnOff(a[0], "randomjobs", &on)) return;
  game::setRandomJobs(on);
  reply("Random jobs %s from the next new world.", on ? "on" : "off");
}

#define CMD(var, name, help, lo, hi, desc, fn, comp) \
  const Command var = {name, help, lo, hi, desc, fn, comp}

CMD(kGive,     "give",     "<item> [count]", 1, 2, "Put items on your bar.", cmdGive, completeItem);
CMD(kTime,     "time",     "<day|night|dawn|dusk|0-24>", 1, 1, "Set the time of day.", cmdTime, completeTime);
CMD(kTp,       "tp",       "<x> <y>", 2, 2, "Stand at a map cell.", cmdTp, nullptr);
CMD(kSpawn,    "spawn",    "<mob> [count]", 1, 2, "Spawn mobs near you.", cmdSpawn, completeMob);
CMD(kKill,     "kill",     "", 0, 0, "Remove every mob.", cmdKill, nullptr);
CMD(kHeal,     "heal",     "", 0, 0, "Fill your health.", cmdHeal, nullptr);
CMD(kGod,      "god",      "[on|off]", 0, 1, "Nothing hurts you.", cmdGod, completeOnOff);
CMD(kPoints,   "points",   "<n>", 1, 1, "Set your points.", cmdPoints, nullptr);
CMD(kNewWorld, "newworld", "[seed] [size]", 0, 2, "Start a new world.", cmdNewWorld, completeSize);
CMD(kKeepWalk, "keepwalk", "[on|off]", 0, 1, "Walk on by yourself.", cmdKeepWalk, completeOnOff);
CMD(kSeed,     "seed",     "", 0, 0, "Show this world's seed.", cmdSeed, nullptr);
CMD(kSet,      "set",      "<tunable> <value>", 2, 2, "Change a tunable.", cmdSet, completeTunable);
CMD(kGet,      "get",      "<tunable>", 1, 1, "Show a tunable.", cmdGet, completeTunable);
CMD(kTunables, "tunables", "", 0, 0, "List the tunables.", cmdTunables, nullptr);
CMD(kDist,     "dist",     "<cells>|auto", 1, 1, "Fix the draw distance; auto hands it back.", cmdDist, completeDist);
CMD(kFps,      "fps",      "", 0, 0, "Show the frame rate.", cmdFps, nullptr);
CMD(kDiag,     "diag",     "[on|off]", 0, 1, "Show the diagnostics plate.", cmdDiag, completeOnOff);
CMD(kQuest,    "quest",    "", 0, 0, "Show the current quest.", cmdQuest, nullptr);
CMD(kJobs,     "randomjobs", "[on|off]", 0, 1, "Random jobs, not the mission list.", cmdJobs, completeOnOff);
#undef CMD

const Command* const kAll[] = {
  &kGive, &kTime, &kTp, &kSpawn, &kKill, &kHeal, &kGod, &kPoints, &kNewWorld, &kSeed,
  &kSet, &kGet, &kTunables, &kDist, &kFps, &kDiag, &kQuest, &kKeepWalk, &kJobs,
};

}  // namespace

void setGame(game::State* s) { s_game = s; }
game::State* currentGame() { return s_game; }
void setNewWorldHook(void (*fn)(uint32_t seed)) { s_newWorld = fn; }
void setRenderHooks(const RenderHooks& h) { s_render = h; }

void bindGameCommands() {
  for (const Command* c : kAll) add(c);
}

}  // namespace console
