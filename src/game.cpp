// =============================================================================
//  game.cpp — clock, items, pathing, combat
//
//  Mobs steer by a BFS flow field rebuilt a few times a second rather than by
//  per-mob pathfinding. That is not an optimisation, it is the design: the
//  player spends the night rearranging the map, and a flow field is correct
//  the instant a wall goes up or a creeper blows a hole in one. Per-mob paths
//  would have to be invalidated by hand on every block change, and the whole
//  game is block changes.
//
//  The numbers and tables -- speeds, the mob table, tools, recipes -- are in
//  src/content/. This file is how they are used.
// =============================================================================
#include "game.h"
#include "world.h"

#include "content/crafting.h"
#include "content/tuning.h"
#include "content/shop.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace game {

static uint32_t s_aiTick = 0;

// ---- runtime tunables -----------------------------------------------------------
// The values the console can change while a run is going. Each starts at the
// constant it replaced, so nothing plays differently until someone sets one.
// One table holds the value, its range and its help line, and the readers
// below take the range from it, so the two cannot drift apart.
enum TuneId : uint8_t {
  T_WALK, T_TURN, T_JUMP, T_GRAVITY, T_MINE, T_SPAWN, T_MOBCAP, T_MOBDMG,
  T_DAY, T_NIGHT, T_REACH, T_APPLE, T_COUNT
};
static const float kTuneDef[T_COUNT] = {
  MOVE_SPEED, TURN_SPEED, JUMP_VEL, DROP_GRAVITY,
  1.0f,                              // mining effort multiplier
  75.0f / (float)TICK_HZ,            // seconds between night spawns: 75 ticks
  (float)MOB_CAP, 1.0f,
  (float)(DAY_TICKS / TICK_HZ), (float)(NIGHT_TICKS / TICK_HZ),
  REACH,
  0.125f,                            // a leaf's apple chance
};
static float g_tv[T_COUNT] = {
  MOVE_SPEED, TURN_SPEED, JUMP_VEL, DROP_GRAVITY, 1.0f, 75.0f / (float)TICK_HZ,
  (float)MOB_CAP, 1.0f, (float)(DAY_TICKS / TICK_HZ), (float)(NIGHT_TICKS / TICK_HZ),
  REACH, 0.125f,
};
static TuneInfo g_tunes[T_COUNT] = {
  { "walk",    &g_tv[T_WALK],    0.5f,  8.0f,    "Walk speed, cells a second" },
  { "turn",    &g_tv[T_TURN],    0.5f,  8.0f,    "Turn speed, radians a second" },
  { "jump",    &g_tv[T_JUMP],    0.0f,  12.0f,   "Jump speed; the default arc stays under one block" },
  { "gravity", &g_tv[T_GRAVITY], 5.0f,  80.0f,   "Gravity for jumps and drops" },
  { "mine",    &g_tv[T_MINE],    0.1f,  20.0f,   "Mining speed, times normal" },
  { "spawn",   &g_tv[T_SPAWN],   0.1f,  30.0f,   "Seconds between night spawns" },
  { "mobcap",  &g_tv[T_MOBCAP],  0.0f,  16.0f,   "Mobs the night holds at once" },
  { "mobdmg",  &g_tv[T_MOBDMG],  0.0f,  5.0f,    "Mob damage, times normal" },
  { "day",     &g_tv[T_DAY],     10.0f, 1800.0f, "Day length in seconds" },
  { "night",   &g_tv[T_NIGHT],   10.0f, 1800.0f, "Night length in seconds" },
  { "reach",   &g_tv[T_REACH],   1.0f,  8.0f,    "Mine and build reach, cells" },
  { "apple",   &g_tv[T_APPLE],   0.0f,  1.0f,    "Chance a leaf drops an apple" },
};

// NaN or infinite, by the bits. Not `v != v`: src/ builds with -ffast-math,
// which lets the compiler assume no NaN exists and delete that test.
static bool notFinite(float v) {
  uint32_t b;
  memcpy(&b, &v, sizeof b);
  return (b & 0x7F800000u) == 0x7F800000u;
}

// A tunable as the simulation may use it: inside its range, and its default if
// something wrote a NaN through the pointer.
static float tv(int i) {
  const TuneInfo& t = g_tunes[i];
  const float v = *t.value;
  if (notFinite(v)) return kTuneDef[i];
  return v < t.min ? t.min : (v > t.max ? t.max : v);
}
static float walkSpeed() { return tv(T_WALK); }
static float turnSpeed() { return tv(T_TURN); }
static float gravity()   { return tv(T_GRAVITY); }
// Clamped so the apex stays under one block whatever the two are set to: see
// JUMP_VEL for why a jump that reaches a whole block breaks the walls. At the
// defaults the cap is 7.03 and the jump 6.8, so the jump is untouched.
static float jumpSpeed() {
  const float v = tv(T_JUMP);
  const float cap = sqrtf(2.0f * gravity() * 0.95f);
  return v > cap ? cap : v;
}
static float mineMul()   { return tv(T_MINE); }
static uint16_t spawnPeriod() { return (uint16_t)(tv(T_SPAWN) * (float)TICK_HZ + 0.5f); }
static int mobCap()      { return (int)(tv(T_MOBCAP) + 0.5f); }
static float mobDmgMul() { return tv(T_MOBDMG); }
static float reach()     { return tv(T_REACH); }
static float appleChance() { return tv(T_APPLE); }
uint32_t dayTicks()   { return (uint32_t)(tv(T_DAY) * (float)TICK_HZ + 0.5f); }
uint32_t nightTicks() { return (uint32_t)(tv(T_NIGHT) * (float)TICK_HZ + 0.5f); }

int tuneCount() { return T_COUNT; }
const TuneInfo& tuneInfo(int i) { return g_tunes[(i >= 0 && i < T_COUNT) ? i : 0]; }
static bool sameWord(const char* a, const char* b) {
  for (;; ++a, ++b) {
    char x = *a, y = *b;
    if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
    if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
    if (x != y) return false;
    if (!x) return true;
  }
}
TuneInfo* findTune(const char* name) {
  if (!name) return nullptr;
  for (int i = 0; i < T_COUNT; ++i)
    if (sameWord(name, g_tunes[i].name)) return &g_tunes[i];
  return nullptr;
}
bool setTune(const char* name, float v) {
  TuneInfo* t = findTune(name);
  if (!t || notFinite(v)) return false;
  *t->value = v < t->min ? t->min : (v > t->max ? t->max : v);
  return true;
}
void tuneReset() {
  for (int i = 0; i < T_COUNT; ++i) g_tv[i] = kTuneDef[i];
}

const ToolInfo& toolInfo(uint8_t kind, uint8_t tier) {
  return kTool[kind < TK_COUNT ? kind : 0][tier < TT_COUNT ? tier : 0];
}

const RecipeInfo& recipeInfo(uint8_t r) { return kRecipe[r < R_COUNT ? r : 0]; }

// ---- items -------------------------------------------------------------------

// Every slot bare. A run opens with nothing in it, including slot 0.
static void resetSlots(State& s) {
  for (int i = 0; i < SLOT_N; ++i) { s.slot[i] = SLOT_EMPTY; s.dur[i] = 0; }
  for (int i = 0; i < GRID_N; ++i) s.grid[i] = CELL_EMPTY;
  s.sel = 0;
  s.gridSel = 0;
}

uint8_t heldItem(const State& s)  { return s.slot[s.sel % SLOT_N]; }
bool    heldIsTool(const State& s){ return isTool(heldItem(s)); }

uint8_t heldBlock(const State& s) {
  const uint8_t it = heldItem(s);
  return it < world::B_ITEMS ? it : (uint8_t)world::B_ITEMS;
}

uint16_t heldCount(const State& s) {
  const uint8_t b = heldBlock(s);
  return b < world::B_ITEMS ? s.inv[b] : (uint16_t)0;
}

void selectSlot(State& s, int index) {
  if (index >= 0 && index < SLOT_N) s.sel = (uint8_t)index;
}

// True if the bar has anywhere to put this material.
//
// This is the whole of what "inventory full" means here. Stacks are unbounded,
// so a material that already has a slot always fits; what runs out is slots,
// and sixteen materials against nine of them means running out is ordinary.
bool canAccept(const State& s, uint8_t mat) {
  if (mat >= world::B_ITEMS) return false;
  for (int i = 0; i < SLOT_N; ++i) if (s.slot[i] == mat) return true;
  for (int i = 0; i < SLOT_N; ++i) if (s.slot[i] == SLOT_EMPTY) return true;
  return false;
}

// Puts `n` of a material into the inventory. Returns how many it took, which
// is all of them or none: stacks do not have a cap, so the only question is
// whether the material has a slot at all.
//
// What will not fit is spilled on the floor, where it is a thing you can look
// at and decide about. Taking it unconditionally into inv[] with no slot to show
// it is invisible: you mine masonry with a full bar, the game says nothing, and
// you own a material you cannot see, select or place.
//
// A stack stops at STACK_MAX: the count is sixteen bits and used to wrap. What
// is past the top is reported as not taken, so a caller spills it.
static int stackAdd(uint16_t& count, int n) {
  const int room = (int)STACK_MAX - (int)count;
  const int take = n < room ? n : (room > 0 ? room : 0);
  count = (uint16_t)(count + take);
  return take;
}

static int giveMat(State& s, uint8_t mat, int n) {
  if (mat >= world::B_ITEMS || n <= 0) return 0;
  for (int i = 0; i < SLOT_N; ++i)
    if (s.slot[i] == mat) return stackAdd(s.inv[mat], n);
  for (int i = 0; i < SLOT_N; ++i)
    if (s.slot[i] == SLOT_EMPTY) {
      s.slot[i] = mat;
      return stackAdd(s.inv[mat], n);
    }
  return 0;
}

// The same for a good: its own slot or a free one, and a count beside it.
static int giveGood(State& s, uint8_t kind, int n) {
  if (kind >= GD_COUNT || n <= 0) return 0;
  const uint8_t id = (uint8_t)(GOOD_BASE + kind);
  for (int i = 0; i < SLOT_N; ++i)
    if (s.slot[i] == id) return stackAdd(s.goods[kind], n);
  for (int i = 0; i < SLOT_N; ++i)
    if (s.slot[i] == SLOT_EMPTY) {
      s.slot[i] = id;
      return stackAdd(s.goods[kind], n);
    }
  return 0;
}

static void takeGood(State& s, uint8_t kind, int n) {
  if (kind >= GD_COUNT) return;
  s.goods[kind] = (uint16_t)(s.goods[kind] > n ? s.goods[kind] - n : 0);
  if (s.goods[kind]) return;
  for (int i = 0; i < SLOT_N; ++i)
    if (s.slot[i] == (uint8_t)(GOOD_BASE + kind)) { s.slot[i] = SLOT_EMPTY; break; }
}

// Spends from the inventory, and hands the slot back when the last one goes.
// An emptied slot has to clear rather than sit there at zero: a bar full of
// materials you no longer own is a bar with no room for the ones you do.
//
// No re-let pass, and nothing for one to do: stock and slot are the same fact --
// inv[m] is non-zero exactly when m has a slot -- so an emptied slot is empty.
static void takeItem(State& s, uint8_t mat, int n) {
  if (mat >= world::B_ITEMS) return;
  s.inv[mat] = (uint16_t)(s.inv[mat] > n ? s.inv[mat] - n : 0);
  if (s.inv[mat]) return;
  for (int i = 0; i < SLOT_N; ++i)
    if (s.slot[i] == mat) { s.slot[i] = SLOT_EMPTY; break; }
}

// Puts a freshly made tool on the bar at full durability. False when the bar
// is full, which is what makes canCraft refuse a tool recipe there.
static bool giveTool(State& s, uint8_t item) {
  for (int i = 0; i < SLOT_N; ++i) {
    if (s.slot[i] != SLOT_EMPTY) continue;
    s.slot[i] = item;
    s.dur[i] = toolInfo(toolKind(item), toolTier(item)).durability;
    return true;
  }
  return false;
}

// Spends one point of the selected tool. Returns EV_TOOL_BROKE on the point
// that finishes it, and leaves the slot empty.
static uint32_t wearTool(State& s) {
  const int i = s.sel % SLOT_N;
  if (!isTool(s.slot[i])) return 0;
  if (s.dur[i] > 1) { --s.dur[i]; return 0; }
  s.dur[i] = 0;
  s.slot[i] = SLOT_EMPTY;
  return EV_TOOL_BROKE;
}

// ---- dropped items ----------------------------------------------------------

// Defined with the rest of the effects, well below. Declared here because the
// only thing this section needs from it is one puff when lava takes an item.
static void spark(State& s, uint8_t kind, float x, float y, float z,
                  uint8_t mat, uint8_t mag);

int dropsAlive(const State& s) {
  int n = 0;
  for (int i = 0; i < MAX_DROPS; ++i) if (s.drops[i].alive) ++n;
  return n;
}

// Finds a slot in the drop array, recycling the most nearly expired one when
// every slot is taken. Dropping has to be something that always works: it is
// the only way out of a full bar, and a drop key that silently did nothing
// because sixteen other things were lying about would be the worst possible
// moment for it to fail.
static Drop& dropSlot(State& s) {
  int best = 0;
  uint16_t oldest = 0xFFFF;
  for (int i = 0; i < MAX_DROPS; ++i) {
    if (!s.drops[i].alive) return s.drops[i];
    if (s.drops[i].life < oldest) { oldest = s.drops[i].life; best = i; }
  }
  return s.drops[best];
}

// Puts an item on the floor at a point, with a velocity. Everything that
// spills goes through here: the drop key, a mined block with nowhere to go,
// and a craft result that would not fit.
static void spawnDrop(State& s, uint8_t item, uint16_t count, uint16_t dur,
                      float x, float y, float z,
                      float vx, float vy, float vz, uint8_t arm) {
  Drop& d = dropSlot(s);
  d = Drop{};
  d.x = x; d.y = y; d.z = z;
  d.vx = vx; d.vy = vy; d.vz = vz;
  d.life = (uint16_t)DROP_LIFE;
  d.dur = dur;
  d.item = item;
  d.count = count;
  d.arm = arm;
  d.alive = true;
  d.rest = false;
}

// A block that could not be carried, spilled where it was broken rather than
// thrown. No sideways velocity: it should land on the spot it came off, not
// skitter away down a slope the player then has to chase.
//
// One entity carrying the whole count, not one per block. Iron yields three,
// and three entities for one swing would churn through a sixteen-slot array in
// six blocks -- recycling, by design, throws the oldest away, so the cheapest
// way to make spilled items get lost is to spend three slots describing one
// pile of them.
static void spillAt(State& s, uint8_t mat, int n, float x, float y, float z) {
  if (n <= 0) return;
  spawnDrop(s, mat, (uint16_t)(n > (int)STACK_MAX ? (int)STACK_MAX : n), 0, x, y, z,
            0.0f, 0.0f, 0.0f, 0);
}

bool dropOne(State& s) {
  const int i = s.sel % SLOT_N;
  const uint8_t it = s.slot[i];
  if (it == SLOT_EMPTY) return false;

  // Thrown from the eye, along the look direction, with some loft on it. The
  // arc is what says the item left your hand rather than falling through the
  // floor at your feet.
  const float x = s.cam.px + s.cam.dx * 0.35f;
  const float y = s.cam.py + s.cam.dy * 0.35f;
  const float z = s.cam.z - 0.25f;
  const float vx = s.cam.dx * DROP_TOSS / (float)TICK_HZ;
  const float vy = s.cam.dy * DROP_TOSS / (float)TICK_HZ;
  const float vz = DROP_LOFT / (float)TICK_HZ;

  if (isTool(it)) {
    spawnDrop(s, it, 1, s.dur[i], x, y, z, vx, vy, vz, (uint8_t)DROP_ARM);
    s.slot[i] = SLOT_EMPTY;
    s.dur[i] = 0;
    return true;
  }

  if (isGood(it)) {
    if (s.goods[goodKind(it)] == 0) return false;
    spawnDrop(s, it, 1, 0, x, y, z, vx, vy, vz, (uint8_t)DROP_ARM);
    takeGood(s, goodKind(it), 1);
    return true;
  }

  if (it >= world::B_ITEMS || s.inv[it] == 0) return false;
  spawnDrop(s, it, 1, 0, x, y, z, vx, vy, vz, (uint8_t)DROP_ARM);
  takeItem(s, it, 1);
  return true;
}

// Falls, settles, expires, and gets collected. One pass over sixteen entries,
// which is nothing next to the mob loop it sits beside.
static uint32_t updateDrops(State& s) {
  uint32_t ev = 0;
  const float G = gravity() / (float)TICK_HZ / (float)TICK_HZ;

  for (int i = 0; i < MAX_DROPS; ++i) {
    Drop& d = s.drops[i];
    if (!d.alive) continue;
    if (d.arm) --d.arm;
    if (--d.life == 0) { d.alive = false; continue; }

    if (!d.rest) {
      d.vz -= G;
      if (d.vz < -DROP_VZ_MAX) d.vz = -DROP_VZ_MAX;
      if (d.vz > DROP_VZ_MAX) d.vz = DROP_VZ_MAX;
      // Horizontal first, and refused as a whole if the destination cell is
      // solid. An item that has hit a wall should stop against it, not slide
      // along inside it looking for a way through.
      const float nx = d.x + d.vx, ny = d.y + d.vy;
      if (!world::solidAt((int)nx, (int)ny, (int)d.z)) { d.x = world::wrapPX(nx); d.y = world::wrapPY(ny); }
      else { d.vx = 0.0f; d.vy = 0.0f; }

      d.z += d.vz;
      const int iz = (int)d.z;
      if (d.z < 1.0f || world::solidAt((int)d.x, (int)d.y, iz)) {
        // Sat down on whatever it entered. Resting ON that cell means the top
        // of it, which is one above -- the same convention feetZ uses.
        d.z = (float)(iz + 1);
        d.vx = d.vy = d.vz = 0.0f;
        d.rest = true;
      }
    }

    // Lava eats it. A pool at the bottom of a quarry is already a hazard and a
    // light; this makes it somewhere you can lose things too, which is what
    // stops it being scenery you bridge over without looking.
    if (world::isHazard(world::blockAt((int)d.x, (int)d.y, (int)d.z - 1))) {
      d.alive = false;
      spark(s, SP_BREAK, d.x, d.y, d.z, d.item < world::B_ITEMS ? d.item : 0, 90);
      continue;
    }

    if (d.arm) continue;

    const float dx = world::deltaX(s.cam.px, d.x), dy = world::deltaY(s.cam.py, d.y);
    const float dz = d.z - (s.cam.z - 0.6f);
    if (dx * dx + dy * dy + dz * dz > DROP_REACH * DROP_REACH) continue;

    // Collected -- unless there is still nowhere to put it, in which case it
    // stays exactly where it is and you walk over it again. Refusing quietly is
    // the right answer: the item is visible, so the player can already see that
    // something is not happening and why.
    // A heart is spent on contact rather than carried: no slot, no count,
    // nothing to select. This has to come before both branches below, because
    // giveItem's own bounds test would refuse an id this far past B_COUNT and
    // the heart would simply lie there until it expired.
    if (d.item == ITEM_HEART) {
      // Refused at full health, and left exactly where it lies -- the same rule
      // a full bar follows for a material it cannot take, and for the same
      // reason: the item is visible, so the player can already see that nothing
      // happened. It also makes a heart something you can leave banked for a
      // minute and a half and come back for, which is worth more than two
      // hearts of overheal that go nowhere.
      if (s.hp >= s.maxHp) continue;
      s.hp = (int16_t)(s.hp + HEART_HEAL);
      if (s.hp > s.maxHp) s.hp = s.maxHp;
      d.alive = false;
      spark(s, SP_HEART, d.x, d.y, d.z, 0, 140);
      ev |= EV_PICKUP | EV_HEAL;
    } else if (isTool(d.item)) {
      for (int k = 0; k < SLOT_N; ++k) {
        if (s.slot[k] != SLOT_EMPTY) continue;
        s.slot[k] = d.item;
        s.dur[k] = d.dur;
        d.alive = false;
        ev |= EV_PICKUP;
        break;
      }
    } else {
      // A stack near STACK_MAX takes only part of a pile. What it took is
      // gone from the pile; the rest stays on the floor, not deleted.
      const int took = isGood(d.item) ? giveGood(s, goodKind(d.item), d.count)
                                      : giveMat(s, d.item, d.count);
      if (took > 0) {
        ev |= EV_PICKUP;
        if (took >= (int)d.count) d.alive = false;
        else d.count = (uint16_t)(d.count - took);
      }
    }
  }
  return ev;
}

uint32_t totalBlocks(const State& s) {
  uint32_t n = 0;
  for (uint8_t m = 0; m < world::B_ITEMS; ++m) n += s.inv[m];
  return n;
}

// Sorts four cells so two multisets can be compared elementwise. CELL_EMPTY is
// 255 and therefore sorts last on its own, which is what lets a two-cell recipe
// and a three-cell one be told apart without counting anything.
static void sortCells(uint8_t out[GRID_N], const uint8_t in[GRID_N]) {
  for (int i = 0; i < GRID_N; ++i) out[i] = in[i];
  for (int i = 1; i < GRID_N; ++i) {           // insertion sort, four elements
    const uint8_t v = out[i];
    int j = i - 1;
    while (j >= 0 && out[j] > v) { out[j + 1] = out[j]; --j; }
    out[j + 1] = v;
  }
}

// Shifts a pattern up and left until it touches both edges of the grid, which
// is what makes matching translatable: the same two cells stacked in the right
// column come out identical to the same two cells stacked in the left one, and
// the player only has to get the SHAPE right rather than the corner as well.
//
// A 2x2 makes this cheap enough to write out. The column offset is 1 only when
// nothing is in the left column, and the row offset is 1 only when nothing is
// in the top row; both are at most one, because a pattern that is empty in both
// halves of an axis is empty altogether.
static void normalise(uint8_t out[GRID_N], const uint8_t grid[GRID_N]) {
  const bool anyLeft = grid[0] != CELL_EMPTY || grid[2] != CELL_EMPTY;
  const bool anyTop  = grid[0] != CELL_EMPTY || grid[1] != CELL_EMPTY;
  const bool anyAt   = anyLeft || grid[1] != CELL_EMPTY || grid[3] != CELL_EMPTY;
  const int dc = (anyAt && !anyLeft) ? 1 : 0;
  const int dr = (anyAt && !anyTop)  ? 1 : 0;
  for (int r = 0; r < 2; ++r)
    for (int c = 0; c < 2; ++c) {
      const int sr = r + dr, sc = c + dc;
      out[r * 2 + c] = (sr < 2 && sc < 2) ? grid[sr * 2 + sc] : CELL_EMPTY;
    }
}

uint8_t matchGrid(const uint8_t grid[GRID_N]) {
  uint8_t a[GRID_N];
  normalise(a, grid);
  bool any = false;
  for (int i = 0; i < GRID_N; ++i) any = any || (a[i] != CELL_EMPTY);
  if (!any) return R_NONE;                     // nothing laid out at all
  for (uint8_t r = 0; r < R_COUNT; ++r) {
    // kRecipe rows are stored normalised, so this is a straight compare.
    bool same = true;
    for (int i = 0; i < GRID_N && same; ++i) same = (a[i] == kRecipe[r].cells[i]);
    if (same) return r;
  }
  return R_NONE;
}

// The old shapeless match, kept for exactly one job: saying WRONG SHAPE instead
// of NO RECIPE. Being told you have the right materials in the wrong
// arrangement is the whole answer to the objection that shaped recipes give a
// player with no pointer four ways to be silently wrong.
uint8_t matchLoose(const uint8_t grid[GRID_N]) {
  uint8_t a[GRID_N];
  sortCells(a, grid);
  if (a[0] == CELL_EMPTY) return R_NONE;
  for (uint8_t r = 0; r < R_COUNT; ++r) {
    uint8_t b[GRID_N];
    sortCells(b, kRecipe[r].cells);
    bool same = true;
    for (int i = 0; i < GRID_N && same; ++i) same = (a[i] == b[i]);
    if (same) return r;
  }
  return R_NONE;
}

// How many of `mat` a set of four cells asks for.
static int cellCount(const uint8_t cells[GRID_N], uint8_t mat) {
  int n = 0;
  for (int i = 0; i < GRID_N; ++i) if (cells[i] == mat) ++n;
  return n;
}

// True if inv[] covers every material in `cells`. Counted per distinct
// material rather than per cell, because takeItem clamps at zero silently --
// spending three planks one at a time when you own one leaves you owning none
// and holding a pickaxe you did not pay for.
static bool coversCells(const State& s, const uint8_t cells[GRID_N]) {
  for (int i = 0; i < GRID_N; ++i) {
    const uint8_t m = cells[i];
    if (m == CELL_EMPTY) continue;
    if (m >= world::B_ITEMS) return false;
    if (s.inv[m] < cellCount(cells, m)) return false;
  }
  return true;
}

// True if the bar has room for a tool, or the recipe does not make one.
static bool hasRoomFor(const State& s, const RecipeInfo& r) {
  if (!isTool(r.outItem)) return true;
  for (int i = 0; i < SLOT_N; ++i) if (s.slot[i] == SLOT_EMPTY) return true;
  return false;
}

bool canCraft(const State& s, uint8_t recipe) {
  if (recipe >= R_COUNT) return false;
  const RecipeInfo& r = kRecipe[recipe];
  return coversCells(s, r.cells) && hasRoomFor(s, r);
}

bool canAffordGrid(const State& s) {
  const uint8_t r = matchGrid(s.grid);
  if (r == R_NONE) return false;
  return coversCells(s, s.grid) && hasRoomFor(s, kRecipe[r]);
}

// Grants a recipe's result. Split out so craft() and craftGrid() cannot drift
// on what "the output" means -- there are three kinds of it now.
static bool grantResult(State& s, const RecipeInfo& r) {
  if (isTool(r.outItem)) {
    if (!giveTool(s, r.outItem)) return false;
  } else if (r.outItem < world::B_ITEMS) {
    // Usually there is room, because spending the inputs has just freed the
    // slot they were sitting in. When there is not -- crafting from materials
    // you still have plenty of -- the result lands at your feet rather than
    // being quietly binned. Crafting must never destroy what it just made.
    const int took = giveMat(s, r.outItem, r.outQty);
    if (took < r.outQty)
      spillAt(s, r.outItem, r.outQty - took, s.cam.px, s.cam.py, s.cam.z - 0.4f);
  }
  if (r.heal) {
    s.hp = (int16_t)(s.hp + r.heal);
    if (s.hp > s.maxHp) s.hp = s.maxHp;
  }
  return true;
}

bool craft(State& s, uint8_t recipe) {
  if (!canCraft(s, recipe)) return false;
  const RecipeInfo& r = kRecipe[recipe];
  // Safe to spend first: canCraft has already established both that the
  // inventory covers the cells and that a tool result has a slot waiting, so
  // grantResult below cannot be the thing that fails.
  for (int i = 0; i < GRID_N; ++i)
    if (r.cells[i] != CELL_EMPTY) takeItem(s, r.cells[i], 1);
  return grantResult(s, r);
}

bool craftGrid(State& s) {
  const uint8_t r = matchGrid(s.grid);
  if (r == R_NONE) return false;
  if (!coversCells(s, s.grid) || !hasRoomFor(s, kRecipe[r])) return false;
  for (int i = 0; i < GRID_N; ++i)
    if (s.grid[i] != CELL_EMPTY) takeItem(s, s.grid[i], 1);
  const bool ok = grantResult(s, kRecipe[r]);
  for (int i = 0; i < GRID_N; ++i) s.grid[i] = CELL_EMPTY;
  return ok;
}

bool fillGrid(State& s, uint8_t recipe) {
  if (!canCraft(s, recipe)) return false;
  for (int i = 0; i < GRID_N; ++i) s.grid[i] = kRecipe[recipe].cells[i];
  s.gridSel = 0;
  return true;
}

// Where each arrow goes from each stop. Written out rather than computed,
// because the card is not a rectangle -- it is a 2x2 grid with a result slot
// beside it and a book row under it:
//
//     [0][1]   [OUT]
//     [2][3]
//     [  RECIPES  ]
//
// Every cell of the table lands somewhere real, so no arrow is ever a no-op.
// A dead key on a card reads as the card being broken.
static const uint8_t kGridNav[GRID_FOCUS_N][4] = {
  //            left  right   up   down
  /* 0     */ {    4,     1,    5,     2 },
  /* 1     */ {    0,     4,    5,     3 },
  /* 2     */ {    4,     3,    0,     5 },
  /* 3     */ {    2,     4,    1,     5 },
  /* OUT   */ {    1,     0,    5,     5 },
  /* BOOK  */ {    4,     4,    2,     0 },
};

void gridMove(State& s, int dx, int dy) {
  if (s.gridSel >= GRID_FOCUS_N) s.gridSel = 0;
  int dir = -1;
  if (dx < 0) dir = 0;
  else if (dx > 0) dir = 1;
  else if (dy < 0) dir = 2;
  else if (dy > 0) dir = 3;
  if (dir < 0) return;
  s.gridSel = kGridNav[s.gridSel][dir];
}

// Cycles one cell through the materials the player actually holds, plus empty.
// Only what is held: a grid that can name a material you have none of is a grid
// that spends most of its keypresses on things you cannot make.
bool gridSetFromSlot(State& s, uint8_t slot) {
  if (!gridOnCell(s)) return false;
  if (slot < 1 || slot > SLOT_N) return false;
  const uint8_t held = s.slot[slot - 1];
  if (held == SLOT_EMPTY || held >= world::B_ITEMS) return false;  // empty, or a tool
  if (s.inv[held] == 0) return false;
  s.grid[s.gridSel] = held;
  return true;
}

void gridCycle(State& s, int delta) {
  // Only a cell holds a material. On the result slot or the book row there is
  // nothing to cycle, and quietly editing cell 0 from the far side of the card
  // is the sort of thing a modulo would have done here.
  if (!gridOnCell(s)) return;
  uint8_t opts[world::B_ITEMS + 1];
  int n = 0;
  opts[n++] = CELL_EMPTY;
  for (uint8_t m = 0; m < world::B_ITEMS; ++m) if (s.inv[m]) opts[n++] = m;

  const uint8_t cur = s.grid[s.gridSel];
  int at = 0;
  for (int i = 0; i < n; ++i) if (opts[i] == cur) { at = i; break; }
  at = (at + delta % n + n) % n;
  s.grid[s.gridSel] = opts[at];
}

// ---- pathing ----------------------------------------------------------------

// 255 means unreachable. Rebuilt from the player's cell; mobs simply walk
// downhill. The queue is a plain ring of cell indices — 8 KB of static, which
// is cheaper than the branchy alternatives and never allocates mid-frame.
// The pathing field. One entry per cell: the high byte is the step distance
// from the player (255 = never reached), the low byte is the surface height
// that distance was measured at.
//
// One surface per cell, not one per run. The surface a cell is FIRST reached at
// is by construction the one on the shortest route, so a second slot could only
// describe a longer way to the same place. It gives up cells where a
// ground-level route and a bridge-deck route are both useful — there the mobs
// take the ground and mill about — and it buys fitting in memory: four surfaces
// a cell with an exactly-sized queue is 108 KB, which this board has not got.
static uint16_t g_flow[world::W * world::H];

// A ring, not one slot per cell. A breadth-first sweep of a 96x96 grid never
// has more than a couple of frontier rings pending at once — a few hundred
// cells — so an exactly-sized queue was eighteen kilobytes standing idle.
// Overflow drops the cell, which reads as unreachable: the pathing degrades
// rather than corrupting, and the field is rebuilt three times a second
// anyway. Shrink this first if RAM runs short.
constexpr int FLOW_QUEUE = 2048;
static uint16_t g_queue[FLOW_QUEUE];

constexpr uint16_t FLOW_NONE = 0xFFFF;
static inline uint16_t flowPack(int d, int z) {
  return (uint16_t)(((d & 0xFF) << 8) | (z & 0xFF));
}
static inline uint8_t flowDist(uint16_t v) { return (uint8_t)(v >> 8); }
static inline uint8_t flowSurf(uint16_t v) { return (uint8_t)(v & 0xFF); }

static void rebuildFlow(int sx, int sy, int sz) {
  memset(g_flow, 0xFF, sizeof(g_flow));
  if ((unsigned)sx >= (unsigned)world::W || (unsigned)sy >= (unsigned)world::H) return;

  int head = 0, count = 0;
  const uint16_t start = (uint16_t)(sy * world::W + sx);
  g_flow[start] = flowPack(0, sz);
  g_queue[count++] = start;

  // The source cell is seeded whatever its height — a creeper can leave the
  // player standing in a crater, and the mobs should still converge on them.
  while (count > 0) {
    const uint16_t idx = g_queue[head];
    head = (head + 1) % FLOW_QUEUE;
    --count;
    // Divide, not shift: world::W is 96 and not a power of two. It is a
    // constant, so the compiler turns both of these into a multiply and a
    // shift anyway.
    const int x = idx % world::W;
    const int y = idx / world::W;
    const uint8_t d = flowDist(g_flow[idx]);
    const int     z = (int)flowSurf(g_flow[idx]);
    if (d >= 254) continue;

    static const int kDx[4] = { 1, -1, 0, 0 };
    static const int kDy[4] = { 0, 0, 1, -1 };
    for (int i = 0; i < 4; ++i) {
      // The world wraps, so the sweep does too.
      const int nx = world::wrapX(x + kDx[i]), ny = world::wrapY(y + kDy[i]);
      const uint16_t n = (uint16_t)(ny * world::W + nx);
      if (g_flow[n] != FLOW_NONE) continue;

      // Where a body standing here would come to rest over there.
      const uint8_t nz = world::surfaceUnder(nx, ny, z);
      if (nz == world::NO_SURFACE) continue;

      // The sweep runs outward from the player, but a mob travels the other
      // way along it — from n back into this cell — so the step has to be
      // legal in that direction too. Get this backwards and mobs walk up
      // cliffs. Asking it as "and could it get back?" is also what keeps a
      // two-high wall unclimbable from both sides, which is what the whole
      // wall-yourself-in loop rests on.
      if (world::surfaceUnder(x, y, (int)nz) != (uint8_t)z) continue;

      g_flow[n] = flowPack(d + 1, nz);
      if (count < FLOW_QUEUE) {
        g_queue[(head + count) % FLOW_QUEUE] = n;
        ++count;
      }
    }
  }
}

static inline uint8_t flowAt(int x, int y) {
  x = world::wrapX(x); y = world::wrapY(y);
  return flowDist(g_flow[y * world::W + x]);
}

// The height the field expects a body to be at in this cell, so a mob that
// steps into it lands where the route was measured.
// Ticks since the field was last rebuilt. FLOW_PERIOD apart, except when an
// edit to the world forces it early.
static int s_flowAge = 0;

static inline uint8_t flowZAt(int x, int y) {
  x = world::wrapX(x); y = world::wrapY(y);
  const uint16_t v = g_flow[y * world::W + x];
  return v == FLOW_NONE ? world::NO_SURFACE : flowSurf(v);
}

// ---- helpers ----------------------------------------------------------------

static inline uint32_t nextRand(State& s) {
  s.rng ^= s.rng << 13; s.rng ^= s.rng >> 17; s.rng ^= s.rng << 5;
  return s.rng;
}

// Height-aware: the segment is sampled in three dimensions, so a skeleton
// cannot shoot over a one-block lip it is standing behind, nor through a
// six-block outcrop it happens to be level with.
static bool lineOfSight(float x0, float y0, float z0, float x1, float y1, float z1) {
  const float dx = world::deltaX(x0, x1), dy = world::deltaY(y0, y1), dz = z1 - z0;
  const int steps = (int)(sqrtf(dx * dx + dy * dy) * 4.0f) + 1;
  for (int i = 1; i < steps; ++i) {
    const float t = (float)i / (float)steps;
    const int cx = (int)floorf(x0 + dx * t), cy = (int)floorf(y0 + dy * t);
    const float z = z0 + dz * t;
    // Solid anywhere the line passes through, ground or overhead alike --
    // without the second part a skeleton shoots clean through a bridge deck it
    // is standing under. One bit test now says both.
    if (z < 0.0f) return false;
    const world::Cell c = world::cellAt(cx, cy);
    const int zi = (int)z;
    if (zi >= world::MAX_H) continue;
    if ((c.solid >> zi) & 1u) return false;
  }
  return true;
}

// The rest of a body in the air. fits() is the walk model: it asks whether a
// body could STAND in each cell from fromH, and a walker's head is wherever
// that answer puts it. A body in flight or mid-jump is not standing. It is at
// footZ, and every block from just above its lowest cell to the top of its
// head is in the way, over every cell the body overlaps. Without this a flying
// player passed through roofs, tree crowns and the upper half of any wall, and
// ended up inside them (the owner's report, 12-02).
static bool headClear(float footZ, float px, float py, float r) {
  const int z0 = (int)floorf(footZ) + 1;
  int z1 = (int)floorf(footZ + (float)world::HEADROOM - 0.001f);
  if (z1 >= world::MAX_H) z1 = world::MAX_H - 1;
  if (z0 > z1) return true;
  const int x0 = (int)floorf(px - r), x1 = (int)floorf(px + r);
  const int y0 = (int)floorf(py - r), y1 = (int)floorf(py + r);
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x)
      for (int z = z0; z <= z1; ++z)
        if (world::solidAt(x, y, z)) return false;
  return true;
}

// airZ below zero is a body on the ground: the walk model alone.
static inline bool roomFor(int fromH, float airZ, float px, float py, float r) {
  return world::fits(fromH, px, py, r) && (airZ < 0.0f || headClear(airZ, px, py, r));
}

// How far a wedged body looks for open space, in cells.
constexpr int UNWEDGE_REACH = 3;

// Per-axis so a body slides along a wall instead of sticking to it. Sticking
// is fatal here — the player backing into a corner during a wave must not stop.
//
// fromH is the height the body is currently standing on: a one-block rise is
// walked up without noticing, anything taller stops it. That is the whole
// vertical movement model, and it is why a two-high wall is worth building.
// airZ is the foot height of a body in the air, or -1 on the ground.
//
// Returns false only when the body is wedged and no open space was found
// within UNWEDGE_REACH; the caller decides what that means for its body.
static bool slideRaw(float& px, float& py, float vx, float vy, float r, int fromH,
                     float airZ) {
  // Already overlapping something it should not be. This happens when the
  // ground under a body changes — it walks up a step and the cell beyond is
  // suddenly two higher, or a creeper drops the floor out from under it — and
  // once it does, every move is refused and the body is wedged there for the
  // rest of the night. Ease back toward the middle of the cell it is actually
  // standing in when that is somewhere it may be.
  if (!roomFor(fromH, airZ, px, py, r)) {
    const float mx = floorf(px) + 0.5f, my = floorf(py) + 0.5f;
    if (roomFor(fromH, airZ, mx, my, r)) {
      px += (mx - px) * 0.25f;
      py += (my - py) * 0.25f;
      return true;
    }
    // The middle of its own cell is no better: the body is inside the block,
    // not grazing it. Easing toward that middle forever is how it stayed
    // stuck in a wall. Step out to the nearest cell middle that has room, ring
    // by ring, so the nearest way out wins.
    const int cx = (int)floorf(px), cy = (int)floorf(py);
    for (int d = 1; d <= UNWEDGE_REACH; ++d) {
      float bestD = 1e9f, bx = 0.0f, by = 0.0f;
      for (int oy = -d; oy <= d; ++oy)
        for (int ox = -d; ox <= d; ++ox) {
          if (ox > -d && ox < d && oy > -d && oy < d) continue;   // the ring only
          const float tx = (float)(cx + ox) + 0.5f, ty = (float)(cy + oy) + 0.5f;
          if (!roomFor(fromH, airZ, tx, ty, r)) continue;
          const float dd = (tx - px) * (tx - px) + (ty - py) * (ty - py);
          if (dd < bestD) { bestD = dd; bx = tx; by = ty; }
        }
      if (bestD < 1e8f) { px = bx; py = by; return true; }
    }
    return false;
  }
  if (vx != 0.0f && roomFor(fromH, airZ, px + vx, py, r)) px += vx;
  if (vy != 0.0f && roomFor(fromH, airZ, px, py + vy, r)) py += vy;
  return true;
}

// The world wraps, so every body that slides comes back into [0, W) x [0, H).
static bool slide(float& px, float& py, float vx, float vy, float r, int fromH,
                  float airZ = -1.0f) {
  const bool ok = slideRaw(px, py, vx, vy, r, fromH, airZ);
  px = world::wrapPX(px); py = world::wrapPY(py);
  return ok;
}

// True if any cell the body overlaps is solid at height z. The head tests
// below once looked at the centre cell alone, so a body rising beside an
// overhang put its head into it.
static bool overBody(float px, float py, float r, int z) {
  if (z >= world::MAX_H) return false;
  const int x0 = (int)floorf(px - r), x1 = (int)floorf(px + r);
  const int y0 = (int)floorf(py - r), y1 = (int)floorf(py + r);
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x)
      if (world::solidAt(x, y, z)) return true;
  return false;
}

// The top of the solid in a column, or 0 for an empty one: where a body that
// has nowhere else to go is put.
static int columnTop(int x, int y) {
  for (int z = world::MAX_H - 1; z >= 0; --z)
    if (world::solidAt(x, y, z)) return z + 1;
  return 0;
}

// ---- lifecycle --------------------------------------------------------------

static void placeVillagers(State& s);   // game_mod.inl
// The job mode new runs take (game::setRandomJobs, in game_life.inl).
static bool s_randomJobs = false;

static void rideReset();
void begin(State& s, uint32_t seed, world::GenProgress progress, void* ctx) {
  s = State{};
  rideReset();
  s.randomJobs = s_randomJobs;
  resetSlots(s);
  s.rng = seed ? seed : 1u;
  s.seed = seed;
  s.lootRng = (seed ^ 0xA5F1E5u) | 1u;
  // The line-of-sight stagger counts from the run, not from the program: a
  // second run on the same seed used to inherit the first one's phase, so it
  // played differently from the first.
  s_aiTick = 0;
  // The building kit sits in the last three slots from the start, out of the
  // way of the first blocks he mines, which fill from slot 0: the creation gun
  // on 8, the eraser gun on 9 and the shop spawner on 0.
  s.slot[SLOT_N - 3] = specialId(SI_CREATOR);
  s.slot[SLOT_N - 2] = specialId(SI_ERASER);
  s.slot[SLOT_N - 1] = specialId(SI_SHOP);
  s.owned[SI_SHOP] = true;
  s.owned[SI_CREATOR] = true;
  s.owned[SI_ERASER] = true;
  s.gunMat = world::B_STONE;
  world::generate(seed, progress, ctx);

  // In the village yard, or on the pad at the middle of the map when this
  // world found nowhere to build one.
  int vx = world::W / 2, vy = world::H / 2;
  if (world::villageAt(vx, vy)) { s.vilX = (int16_t)vx; s.vilY = (int16_t)vy; }
  s.cam.px = (float)vx + 0.5f;
  s.cam.py = (float)vy + 0.5f;
  s.feetZ  = world::groundAt(s.cam.px, s.cam.py);
  s.footZ  = (float)s.feetZ;       // grounded, and agreeing before the first tick
  s.cam.z  = (float)s.feetZ + raycast::EYE;
  s.eyeZ   = s.cam.z;              // start settled, not falling into the world
  s.eyeVel = 0.0f;
  s.angle  = 0.0f;
  raycast::setAngle(s.cam, s.angle);
  s.pitch  = (float)raycast::HORIZON;
  raycast::setPitch(s.cam, raycast::HORIZON);

  placeVillagers(s);

  rebuildFlow((int)s.cam.px, (int)s.cam.py, (int)s.feetZ);
  s_flowAge = 0;
}

float daylight(const State& s) {
  if (s.phase != PH_DAY) return 0.0f;
  const float t = (float)s.phaseTick / (float)dayTicks();
  if (t < 0.12f) return t / 0.12f;             // sunrise
  // Past the end only for the tick a console shortened the day: never below 0.
  if (t >= 1.0f) return 0.0f;
  if (t > 0.75f) return (1.0f - t) / 0.25f;    // sunset — the panic window
  return 1.0f;
}

uint32_t score(const State& s) {
  // Surviving is worth most. The two metals are weighted above a plain block
  // rather than counting as one apiece, which keeps a run's score comparable
  // with the ones already in NVS.
  //
  // Diamond is weighted at twenty-five. It drops one to iron's three, sits in
  // the bottom three layers at half a percent, and costs three thousand effort
  // a block, so five apiece would have made a seam worth less than the stone
  // dug through to reach it.
  return (uint32_t)s.night * 100u
       + (uint32_t)s.inv[world::B_DIAMOND] * 25u
       + (uint32_t)s.inv[world::B_IRON] * 5u
       + (uint32_t)s.inv[world::B_COAL] * 5u
       + totalBlocks(s);
}

// ---- spawning ---------------------------------------------------------------

// SEALED_TRIGGER, how long unreachable counts as sealed, is in game.h.

// Is anything actually able to walk to the player right now? The flow field
// already knows: it is a BFS from the player over cells a body can enter, so a
// mob standing on an unreachable cell has been walled out.
static void updateSealed(State& s) {
  int alive = 0, reachable = 0;
  for (int i = 0; i < MAX_MOBS; ++i) {
    if (!s.mobs[i].alive) continue;
    ++alive;
    if (flowAt((int)s.mobs[i].x, (int)s.mobs[i].y) != 0xFF) ++reachable;
  }
  if (alive > 0 && reachable == 0) {
    if (s.sealedTicks < 0xFFF0) ++s.sealedTicks;
  } else if (s.sealedTicks) {
    --s.sealedTicks;
  }
}

static uint8_t pickKind(State& s) {
  // Walled in: send the one thing that can do something about it. This is the
  // answer to turtling rather than giving every mob a pickaxe — a zombie that
  // chews through walls is just a slower zombie, whereas a creeper arriving
  // because you sealed yourself in is a consequence you can see coming and
  // choose to fight instead.
  if (s.sealedTicks > SEALED_TRIGGER) return MOB_CREEPER;

  // A flat mix from the first night, with no ramp on the night counter: what
  // makes a later night harder is that you are further from home and deeper in
  // a hole, not a difficulty dial.
  //
  // Weighted toward the zombie. A creeper's mistake compounds -- it takes the
  // floor with it, and the crater is still there at dawn -- and a skeleton at
  // seven cells is pressure a player often has no answer to. The zombie is the
  // one you can read and back away from, so it is the one you mostly meet.
  const uint32_t r = nextRand(s) % 100u;
  if (r < 60) return MOB_ZOMBIE;
  if (r < 82) return MOB_SKELETON;
  return MOB_CREEPER;
}

static bool spawnNightMob(State& s) {
  int slot = -1;
  for (int i = 0; i < MAX_MOBS; ++i) if (!s.mobs[i].alive) { slot = i; break; }
  if (slot < 0) return false;

  // A sealed-in player makes every cell on the map unreachable — the flow
  // field is a BFS out of their own cell and it cannot leave the box. Holding
  // the usual reachability rule there means the siege can never be spawned at
  // all, which is precisely the case it exists for. So when the walls are up,
  // drop the requirement and put it near the wall instead of across the map:
  // it has nowhere to path to anyway, it only has to arrive and go off.
  const bool siege = s.sealedTicks > SEALED_TRIGGER;
  const float minDist = siege ? 4.5f : MIN_SPAWN_DIST;

  // Spawn onto reachable ground, far enough away that the player hears it
  // coming rather than finding it already on top of them.
  for (int tries = 0; tries < 64; ++tries) {
    const int x = (int)(nextRand(s) % (uint32_t)world::W);
    const int y = (int)(nextRand(s) % (uint32_t)world::H);
    if (world::isBedrock(x, y)) continue;
    // Somewhere a body can actually stand. The siege path skips the flow-field
    // check, so without this it can drop a creeper into the gap under a bridge
    // too shallow to stand in.
    if (!world::standable(x, y)) continue;
    // Nothing spawns on lit ground. This is the whole point of a torch, and
    // the reason building has a use beyond walls.
    if (world::light(x, y) > 0) continue;
    if (!siege && flowAt(x, y) == 0xFF) continue;
    const float fx = (float)x + 0.5f, fy = (float)y + 0.5f;
    const float dx = fx - s.cam.px, dy = fy - s.cam.py;
    const float d2 = dx * dx + dy * dy;
    if (d2 < minDist * minDist) continue;
    if (siege && d2 > 12.0f * 12.0f) continue;   // near the wall, not across the map

    Mob& m = s.mobs[slot];
    m.alive = true;
    m.kind  = pickKind(s);
    m.hp    = kMob[m.kind].hp;
    m.x = fx; m.y = fy;
    // Spawned onto the terrain, never onto a player's roof. A wave that can
    // appear on top of what you built is not a wave you can wall out.
    m.z = world::groundAt(fx, fy);
    m.timer = 0;
    m.windup = 0;
    m.burn = 0;
    m.idle = 0;
    m.bestDist = 1e9f;
    m.los = false;
    m.flowHold = 0;
    // Fixed at spawn so a mob circles one way consistently. Picking per tick
    // would make it jitter on the spot instead of orbiting.
    m.side = (uint8_t)(nextRand(s) & 1u);
    // Staggered at spawn rather than started at zero, or a night's worth of
    // mobs would all moan on the same tick for the whole night.
    m.press = 0;
    m.voice = (uint16_t)(TICK_HZ + nextRand(s) % (uint32_t)(5 * TICK_HZ));

    // Not a fresh Mob{} -- this slot held a corpse a moment ago, and every
    // field not named here is whatever that corpse left behind.
    //
    // MS_ALERT, not MS_HUNT and not MS_WANDER. Spawned hunting, nothing has
    // changed; spawned wandering, the night never arrives, because eleven cells
    // at WANDER_SPEED is not a wave. ALERT is the shape that is actually true:
    // it knows roughly where you are, it is walking there, and if you have
    // moved by the time it gets there it will have to start looking.
    m.state = MS_ALERT;
    m.memX  = (uint8_t)s.cam.px;
    m.memY  = (uint8_t)s.cam.py;
    m.attn  = 0;
    m.repos = 0;
    m.seen  = 0;
    m.hx = m.hy = 0;      // never moved; the renderer draws it front-on
    // Was missing here before any of this: a recycled slot inherited the last
    // occupant's stride and started mid-step.
    m.walk  = 0.0f;
    return true;
  }
  return false;
}

// ---- mobs -------------------------------------------------------------------

// Feet-to-feet height difference between a body and the player, and the true
// separation including it.
//
// Steering stays two-dimensional — pathing is a grid — but anything that reaches
// out and touches the player has to measure in three. Flat, a zombie at the foot
// of a five-block pillar is "1.2 cells away" from the player on top of it and
// hits them through the rock.
// Feet are read from the grid, not inferred from the eye. The eye is eased
// toward the ground rather than pinned to it, so subtracting EYE from it would
// make reach wobble by a fraction of a block for a few ticks after every step.
static inline float feetDz(const State& s, const Mob& m) {
  return (float)s.feetZ - (float)m.z;
}
static inline float reachOf(const State& s, const Mob& m, float flat) {
  const float dz = feetDz(s, m);
  return sqrtf(flat * flat + dz * dz);
}

// Where something happened, for the renderer to throw particles at. Dropped
// silently when full: a lost puff of dust is not worth a branch in the sim.
static void spark(State& s, uint8_t kind, float x, float y, float z,
                  uint8_t mat, uint8_t mag) {
  if (s.sparkN >= MAX_SPARKS) return;
  Spark& sp = s.sparks[s.sparkN++];
  sp.x = x; sp.y = y; sp.z = z;
  sp.kind = kind; sp.mat = mat; sp.mag = mag;
}

static void kick(State& s, uint8_t amount) {
  if (amount > s.shake) s.shake = amount;
}

// Damage from a mob. Swallowed while the player is still reeling from the last
// one -- nothing else paces two mobs landing blows a tick apart, and without it
// they take two hearts with no window to answer in.
static uint32_t hurtPlayer(State& s, int16_t amount) {
  if (s.iframes || s.god) return 0;
  // The console's multiplier. Exact at its default of 1: a whole number of
  // hearts times one, plus a half, truncates back to itself.
  amount = (int16_t)((float)amount * mobDmgMul() + 0.5f);
  if (amount <= 0) return 0;
  s.hp -= amount;
  s.hurtFlash = HURT_TICKS;
  s.iframes = IFRAME_TICKS;
  kick(s, 10);
  if (s.hp <= 0) { s.hp = 0; s.dead = true; return EV_HURT | EV_DIED; }
  return EV_HURT;
}

// Lava, and anything else the player is standing in rather than being hit by.
// It deliberately bypasses the i-frame window: standing in lava is a choice
// being made again every tick, and its own burn timer already paces it.
static uint32_t burnPlayer(State& s, int16_t amount) {
  if (s.god) return 0;
  s.hp -= amount;
  s.hurtFlash = HURT_TICKS;
  if (s.hp <= 0) { s.hp = 0; s.dead = true; return EV_HURT | EV_DIED; }
  return EV_HURT;
}

static uint32_t detonate(State& s, Mob& m) {
  world::explode((int)m.x, (int)m.y, CREEPER_BLAST);
  uint32_t ev = EV_EXPLODE;
  spark(s, SP_BLAST, m.x, m.y, (float)m.z + 0.6f, 0, 255);
  kick(s, 22);
  const float dx = world::deltaX(m.x, s.cam.px), dy = world::deltaY(m.y, s.cam.py);
  // Three-dimensional, so standing on top of a pillar is real cover from a
  // blast at its foot rather than merely looking like it.
  const float dzf = feetDz(s, m);
  const float d = sqrtf(dx * dx + dy * dy + dzf * dzf);
  if (d < (float)CREEPER_BLAST + 1.0f) {
    // Falls off with distance, so backing away from a lit creeper is a real
    // and readable choice rather than a coin flip.
    const float f = 1.0f - d / ((float)CREEPER_BLAST + 1.0f);
    const int16_t dmg = (int16_t)(kMob[MOB_CREEPER].damage * f + 0.5f);
    if (dmg > 0) ev |= hurtPlayer(s, dmg);
  }
  m.alive = false;
  return ev;
}

// How hard this mob is pushed away from its neighbours. Without it a wave
// collapses into a single stack walking the same line, which looks like one
// mob with a depth bug and lets the player kill six things with one swing.
static void separation(const State& s, int self, float& sx, float& sy) {
  const Mob& me = s.mobs[self];
  for (int i = 0; i < MAX_MOBS; ++i) {
    if (i == self) continue;
    const Mob& o = s.mobs[i];
    if (!o.alive) continue;
    const float dx = me.x - o.x, dy = me.y - o.y;
    const float d2 = dx * dx + dy * dy;
    if (d2 > SEPARATION_R * SEPARATION_R || d2 < 1e-5f) continue;
    const float d = sqrtf(d2);
    const float w = (SEPARATION_R - d) / SEPARATION_R;
    sx += dx / d * w;
    sy += dy / d * w;
  }
}

// Loosed from the mob's chest toward the player's eye. Aimed where the player
// is, not where they will be — leading the shot would make it undodgeable,
// which is the thing being fixed.
static uint32_t fireArrow(State& s, const Mob& m) {
  int slot = -1;
  for (int i = 0; i < MAX_ARROWS; ++i)
    if (!s.arrows[i].alive) { slot = i; break; }
  if (slot < 0) return 0;

  const float mz = (float)m.z + 1.0f;
  float dx = world::deltaX(m.x, s.cam.px), dy = world::deltaY(m.y, s.cam.py), dz = s.cam.z - mz;
  const float d = sqrtf(dx * dx + dy * dy + dz * dz);
  if (d < 0.001f) return 0;
  const float k = ARROW_SPEED / (float)TICK_HZ / d;

  Arrow& a = s.arrows[slot];
  a.x = m.x; a.y = m.y; a.z = mz;
  a.vx = dx * k; a.vy = dy * k; a.vz = dz * k;
  a.life = ARROW_LIFE;
  a.alive = true;
  return EV_ARROW_FIRE;
}

// One step per tick, stopping at the player or at anything solid. Terrain is
// tested against the column it is passing over, so an arrow is absorbed by a
// wall you put between yourself and the archer — which is the other answer to
// a skeleton, and the one that makes building matter at range.
static uint32_t updateArrows(State& s) {
  uint32_t ev = 0;
  for (int i = 0; i < MAX_ARROWS; ++i) {
    Arrow& a = s.arrows[i];
    if (!a.alive) continue;
    if (--a.life == 0) { a.alive = false; continue; }

    a.x = world::wrapPX(a.x + a.vx); a.y = world::wrapPY(a.y + a.vy); a.z += a.vz;

    const float dx = world::deltaX(s.cam.px, a.x), dy = world::deltaY(s.cam.py, a.y), dz = a.z - s.cam.z;
    if (dx * dx + dy * dy + dz * dz < (PLAYER_RADIUS + 0.22f) * (PLAYER_RADIUS + 0.22f)) {
      a.alive = false;
      spark(s, SP_ARROW, a.x, a.y, a.z, 0, 140);
      ev |= EV_ARROW_HIT | hurtPlayer(s, kMob[MOB_SKELETON].damage);
      continue;
    }

    const int cx = (int)a.x, cy = (int)a.y;
    const world::Cell c = world::cellAt(cx, cy);
    const int az = (int)a.z;
    const bool hit = a.z < 0.0f
                  || (az < world::MAX_H && ((c.solid >> az) & 1u));
    if (hit) {
      a.alive = false;
      spark(s, SP_ARROW, a.x, a.y, a.z, 0, 80);
      ev |= EV_ARROW_HIT;
    }
  }
  return ev;
}

// A place to go that is not the player.
//
// Deliberately NOT the flow field. That field is a BFS out of the player's own
// cell, so descending it is by definition walking at the player; using it here
// would make wandering a slower beeline and nothing else. Four tries at a
// standable cell within WANDER_RADIUS, and if none of them is -- a mob at the
// bottom of a crater, say -- it stands where it is for the leg, which is a
// perfectly reasonable thing for a mob in a hole to do.
//
// Draws from State::rng, so a wandering night replays identically on the host --
// and so it shifts every downstream random in a seeded run.
static void pickWander(State& s, Mob& m) {
  m.state = MS_WANDER;
  m.repos = (uint8_t)WANDER_LEG;
  for (int t = 0; t < 4; ++t) {
    const int span = 2 * WANDER_RADIUS + 1;
    const int tx = (int)m.x + (int)(nextRand(s) % (uint32_t)span) - WANDER_RADIUS;
    const int ty = (int)m.y + (int)(nextRand(s) % (uint32_t)span) - WANDER_RADIUS;
    if ((unsigned)tx >= (unsigned)world::W) continue;
    if ((unsigned)ty >= (unsigned)world::H) continue;
    if (world::isBedrock(tx, ty) || !world::standable(tx, ty)) continue;
    m.memX = (uint8_t)tx; m.memY = (uint8_t)ty;
    return;
  }
  m.memX = (uint8_t)m.x; m.memY = (uint8_t)m.y;
}

static uint32_t updateMob(State& s, int idx) {
  Mob& m = s.mobs[idx];
  uint32_t ev = 0;
  const MobInfo& mi = kMob[m.kind];
  const float dx = world::deltaX(m.x, s.cam.px), dy = world::deltaY(m.y, s.cam.py);
  const float dist = sqrtf(dx * dx + dy * dy);
  const float invD = (dist > 0.001f) ? 1.0f / dist : 0.0f;

  const float reach = reachOf(s, m, dist);

  if (m.timer) --m.timer;

  // Lava burns whatever is standing in it, mob or player -- which is what makes
  // a pool something to back a wave into rather than a hazard to walk around.
  // What it is standing ON, not what the ground column happens to be topped
  // with. See the player's copy of this below for the bug that distinction
  // fixes; a mob chasing you across your own bridge had exactly the same one.
  if (world::isHazard(world::blockAt((int)m.x, (int)m.y, (int)m.z - 1))) {
    if (m.burn == 0) {
      m.burn = BURN_PERIOD;
      if (--m.hp <= 0) {
        m.alive = false;
        s.sfxDiedKind = m.kind;
        return ev | EV_MOB_DIED;
      }
    }
  }
  if (m.burn) --m.burn;

  // Line of sight is refreshed on a stagger rather than every tick: it costs a
  // walk along the segment, and with a full wave that is the one piece of mob
  // work that would actually show up in the frame time.
  if (((s_aiTick + (uint32_t)idx) % LOS_PERIOD) == 0) {
    const float mz = (float)m.z + 0.9f;
    m.los = lineOfSight(m.x, m.y, mz, s.cam.px, s.cam.py, s.cam.z);
  }

  // Whether the player is looking back. (dx, dy) runs from the mob to the
  // player, so the eye-to-mob direction is its negation.
  //
  // Every tick, unlike the line of sight above. That stagger is there because
  // lineOfSight walks a segment and was the one piece of mob work that showed
  // up in the frame time; this is two multiplies. It also has to be fresh: the
  // player can spin a long way in six ticks, and a mob that commits to a blow
  // on the tick it spawns would otherwise read a `seen` left behind by whatever
  // last occupied the slot -- which is exactly how the first version of this
  // came out identical whichever way the camera was pointed.
  //
  // Yaw only, deliberately. Pitch on this projection is a vertical shear, so
  // folding it in would mean looking at the floor marked everything unseen -- a
  // one-key exploit on a board that has pitch keys. What this measures is which
  // way the player is FACING, which is the thing they have to choose to point.
  {
    const float look = (-dx * invD) * s.cam.dx + (-dy * invD) * s.cam.dy;
    m.seen = (uint8_t)(m.los && dist < SEEN_DIST && look > SEEN_COS);
  }

  // -- what it thinks is going on ----------------------------------------------
  //
  // Everything below is the machinery for a mob to be WRONG about where the
  // player is, which is what makes a night something you can hide from rather
  // than a countdown.
  const bool siege = s.sealedTicks > SEALED_TRIGGER;
  {
    if (m.los) m.attn = 0;
    else if (m.attn < 0xFFF0) ++m.attn;
    if (m.repos) --m.repos;

    // A sealed-in player has opted out of all of this. The siege is the answer
    // to turtling (see pickKind), and a creeper that wandered off to look at
    // the scenery is not an answer to anything: it cannot see the player by
    // construction, so every rule below that keys off sight would send it away
    // from the wall it was sent to break. test_walling_in_summons_creepers is
    // the guard on this line, and it is why the line is first.
    if (siege) {
      m.state = MS_HUNT;
    } else if (m.windup) {
      // Committed. Whatever it was thinking, it is hitting you.
    } else if (m.state == MS_HUNT) {
      if (m.attn > mi.aggroHold) {
        m.state = MS_ALERT;
        m.memX = (uint8_t)s.cam.px;      // where you were, not where you are
        m.memY = (uint8_t)s.cam.py;
      } else if (m.repos == 0 && mi.balkOdds &&
                 (nextRand(s) % (100u * (uint32_t)TICK_HZ)) < mi.balkOdds) {
        // The shamble. balkOdds is per cent per SECOND, so the roll is against
        // 100 * TICK_HZ -- written any other way a 25 reads as 25-in-100 every
        // tick, which is fifteen hesitations a second and a mob that never
        // arrives.
        m.state = MS_REPOSITION;
        m.repos = mi.hesitate;
      }
    } else if (m.state == MS_REPOSITION) {
      if (m.repos == 0) m.state = MS_HUNT;
    } else {
      // Heard, or seen. Noise is the interesting one: it is the only way to be
      // noticed that the player controls, and it is why mining at night costs
      // something now.
      const bool heard  = s.noise && dist < HEAR_DIST;
      const bool spotted = (m.los && dist < mi.sight) || dist < AGGRO_NEAR;
      if (spotted || heard) {
        m.state = MS_HUNT;
        m.attn  = 0;
        if (!spotted) {                  // heard but not seen: go and look
          m.memX = (uint8_t)s.cam.px;
          m.memY = (uint8_t)s.cam.py;
        }
      } else if (m.state == MS_ALERT) {
        const float ax = world::deltaX(m.x, ((float)m.memX + 0.5f));
        const float ay = world::deltaY(m.y, ((float)m.memY + 0.5f));
        // Arrived where it thought you were, and you are not there. From here
        // it has nothing to go on, so it looks around instead of continuing to
        // walk at a player it cannot see -- which is the entire point.
        if (ax * ax + ay * ay < ALERT_ARRIVE * ALERT_ARRIVE) pickWander(s, m);
      } else if (m.repos == 0) {
        pickWander(s, m);                // leg finished, or the target reached
      }
    }
  }

  // -- committed blows ---------------------------------------------------------
  // A blow that lands the instant a mob is in range is unreadable and feels
  // unfair. Every attack is announced, holds the mob still while it commits,
  // and can be walked out of — or, for the skeleton, broken by stepping behind
  // something. That is most of what makes them feel deliberate.
  if (m.windup) {
    if (--m.windup == 0) {
      if (m.kind == MOB_SKELETON) {
        // It looses an arrow rather than dealing damage where it stands. The
        // hitscan version took a heart off you from seven cells away with
        // nothing drawn in between: no way to read it, and no way to answer it.
        // A shot that takes half a second to arrive can be stepped out of, and
        // that is what makes a skeleton a fight rather than a tax on standing
        // in the open.
        if (m.los) ev |= fireArrow(s, m);
      } else {
        const bool stillThere = reachOf(s, m, dist) <= mi.range + PLAYER_RADIUS;
        if (stillThere) ev |= hurtPlayer(s, mi.damage);
      }
      m.timer = m.seen ? mi.cooldown
                       : (uint16_t)(mi.cooldown * UNSEEN_COOL_MUL + 0.5f);
    }
    return ev;                      // committed: no steering this tick
  }

  // Only a mob that has actually found you attacks. A wandering creeper that
  // fused on proximity would make wandering the most dangerous state in the
  // game, and an ALERT mob is by definition one that does not know where you
  // are -- walking into it should be your mistake to make, not its ambush.
  const bool engaged = (m.state == MS_HUNT);

  bool lunging = false;
  if (m.kind == MOB_CREEPER && engaged) {
    // How long it has been near the player without managing to arrive. In the
    // open this never matters: a creeper crosses the gap from PRESS_REACH to
    // its own range in under a second, so it fuses on range as it always did.
    if (reach < CREEPER_PRESS_REACH) ++m.press; else m.press = 0;

    if (m.timer && m.hp > 0) {
      lunging = true;               // fuse lit: it commits and closes fast
      if (m.timer == 1) return detonate(s, m);
    } else if (reach < mi.range || m.press > CREEPER_PRESS_TICKS) {
      // Deliberately not gated on line of sight. A creeper pressed against the
      // far side of a wall you built is exactly the situation its fuse exists
      // for: it cannot see you, it detonates anyway, and the wall goes with it.
      //
      // The press clause is what makes that true rather than merely intended.
      // On range alone the answer to a wall could be jammed by the crowd it
      // summoned: mobs hold each other off at SEPARATION_R, so seventeen
      // creepers stacked against one wall all sat at 2.1 to 2.7 cells with the
      // fuse needing 1.9, and none of them ever went off. Something that has
      // got within three and a half cells of you and then stopped getting
      // closer has found what it came for, whether that is your wall or the
      // back of another creeper.
      m.timer = mi.cooldown;
      ev |= EV_HISS;
    }
  } else if (engaged && !m.timer && reach < mi.range &&
             (m.kind != MOB_SKELETON || m.los)) {
    if (!m.seen && (nextRand(s) % 100u) < UNSEEN_BALK_PCT) {
      // Thought about it and did not. No event, because nothing happened.
      //
      // Written to `timer`, which for a zombie and a skeleton is the attack
      // cooldown. It is NOT reachable for a creeper -- the branch above owns
      // that kind -- and it must never become reachable, because a creeper's
      // timer is its fuse and "hesitating" one would light it.
      m.timer = UNSEEN_BALK_TICKS;
    } else {
      // Slower to swing when you are not looking. Not forbidden from swinging:
      // a hard veto would make facing a wall the whole answer to a night, and
      // it would disarm every siege creeper besides, since one on the far side
      // of your wall cannot be seen by construction.
      m.windup = m.seen ? mi.windup
                        : (uint16_t)(mi.windup * UNSEEN_WINDUP_MUL + 0.5f);
      // Announced whether or not it can be seen, and this line is load-bearing.
      // The telegraph is a SOUND before it is an animation -- it is the only
      // warning the player gets for something behind them -- so silencing it
      // for exactly the mobs they cannot see would take the warning away from
      // the one case that needs it. test_attacks_are_telegraphed is the guard,
      // and nothing in this file may write `windup` without raising this on the
      // same statement.
      ev |= EV_TELEGRAPH;
      if (m.windup) return ev;
    }
  }

  // -- steering ----------------------------------------------------------------
  float wantX = 0.0f, wantY = 0.0f;
  float speed = mi.speed;

  if (m.state == MS_WANDER) {
    const float tx = world::deltaX(m.x, ((float)m.memX + 0.5f));
    const float ty = world::deltaY(m.y, ((float)m.memY + 0.5f));
    const float tl = sqrtf(tx * tx + ty * ty);
    if (tl > WANDER_ARRIVE) { wantX = tx / tl; wantY = ty / tl; }
    else m.repos = 0;                      // arrived: a fresh leg next tick
    speed *= WANDER_SPEED;
  } else if (m.state == MS_REPOSITION) {
    // What a beat looks like, per kind. See ReposMode.
    if (mi.reposMode == RM_STRAFE) {
      const float turn = m.side ? 1.0f : -1.0f;
      wantX = -dy * invD * turn; wantY = dx * invD * turn;
    } else if (mi.reposMode == RM_BACK) {
      wantX = -dx * invD; wantY = -dy * invD;
    }
    // RM_STAND leaves want at zero: it simply stops, which is the shamble.
  } else {

  // With a clear line, walk straight at the player. The flow field is a grid,
  // so following it in the open produces a four-directional stagger; it earns
  // its keep only when there is something to walk around.
  //
  // flowHold is what stops that being a downgrade. Sight and passage are not
  // the same test — a mob can see the player clean over a two-block ridge it
  // has no way to climb — so walking into something drops it back onto the
  // grid for long enough to actually route around, rather than pressing into
  // the obstacle for the rest of the night.
  if (m.flowHold) --m.flowHold;
  if (m.los && !m.flowHold) {
    wantX = dx * invD; wantY = dy * invD;
  } else {
    // Descend the gradient of the whole 4-neighbourhood, not the single best
    // cell. Picking one neighbour and walking to its centre means an east step
    // targets the same y the body already has, so it locks to one axis and
    // crabs sideways forever; the gradient gives a real diagonal and moves in
    // both axes at once.
    const int cx = (int)m.x, cy = (int)m.y;
    const int here = (int)flowAt(cx, cy);
    // Unreachable neighbours are treated as steeply uphill rather than
    // skipped, so the gradient pushes away from them instead of ignoring them.
    auto fv = [here](int x, int y) {
      const uint8_t f = flowAt(x, y);
      return (float)(f == 0xFF ? here + 8 : (int)f);
    };
    const float gx = fv(cx + 1, cy) - fv(cx - 1, cy);
    const float gy = fv(cx, cy + 1) - fv(cx, cy - 1);
    const float gl = sqrtf(gx * gx + gy * gy);
    if (gl > 0.001f) {
      wantX = -gx / gl; wantY = -gy / gl;
    } else {
      // Flat field: walled off with nowhere downhill. Press straight at the
      // player so a creeper that gets here still detonates against the wall.
      wantX = dx * invD; wantY = dy * invD;
    }
  }
  // Going somewhere it half-remembers, not running you down.
  if (m.state == MS_ALERT) speed *= ALERT_SPEED;
  }

  // Backing off, not merely holding. The standoff push below eases outward
  // while still circling; kiting drives straight away and drops the tangential
  // term entirely, so a skeleton you have walked down actually regains its
  // range instead of orbiting you at knife distance. mi.kite is 0 for anything
  // that wants to be in your face.
  if (mi.kite > 0.0f && dist < mi.kite && m.state == MS_HUNT) {
    wantX = -dx * invD; wantY = -dy * invD;
  }

  // Inside its standoff a mob circles instead of closing, easing outward if it
  // has been crowded in. A ring of them ends up surrounding the player rather
  // than queueing up in front — the same behaviour that makes them hard to
  // fight one at a time.
  //
  // `standoff` has to stay BELOW `range` for anything that means to land a
  // blow: a mob holds at its standoff, so one set wider than its own reach
  // orbits forever and never attacks. That is why the two moved together when
  // the ring was pushed further out -- the GAP between them is the working
  // margin, and it is the thing to preserve when either is retuned.
  // Not while wandering: a mob that has not noticed you has no business
  // orbiting you, and the circle would drag every wanderer into your lap.
  const float standoff = lunging ? mi.standoff * 0.55f : mi.standoff;
  if (dist < standoff && m.state != MS_WANDER) {
    const float turn = m.side ? 1.0f : -1.0f;
    const float tanX = -dy * invD * turn, tanY = dx * invD * turn;
    const float push = (standoff - dist) / standoff;
    wantX = tanX * 0.85f - dx * invD * push * 0.9f;
    wantY = tanY * 0.85f - dy * invD * push * 0.9f;
  }

  float sepX = 0.0f, sepY = 0.0f;
  separation(s, idx, sepX, sepY);
  wantX += sepX * 1.15f;
  wantY += sepY * 1.15f;

  const float wl = sqrtf(wantX * wantX + wantY * wantY);
  if (wl > 0.001f) { wantX /= wl; wantY /= wl; }

  if (lunging) speed *= CREEPER_LUNGE;
  const float v = speed / (float)TICK_HZ;

  const float wasX = m.x, wasY = m.y;
  slide(m.x, m.y, wantX * v, wantY * v, MOB_RADIUS, (int)m.z);
  // Where the body ended up standing. A mob can now be somewhere the terrain
  // alone does not describe — on a bridge, on a roof, on a floor the player
  // built — so its height is carried rather than recomputed.
  {
    const uint8_t sfc = world::surfaceUnder((int)m.x, (int)m.y, (int)m.z);
    m.z = (sfc == world::NO_SURFACE) ? world::groundAt(m.x, m.y) : sfc;
  }
  // How far it has actually walked, so its legs match its speed instead of a
  // timer. Kept on the mob rather than in the renderer because slots are
  // recycled, and a respawned mob would otherwise inherit a stale stride.
  m.walk += sqrtf((world::deltaX(wasX, m.x)) * (world::deltaX(wasX, m.x)) + (world::deltaY(wasY, m.y)) * (world::deltaY(wasY, m.y)));

  // Which way it is facing, for the renderer to pick a view with.
  {
    float tx = world::deltaX(wasX, m.x), ty = world::deltaY(wasY, m.y);
    // A committed blow, or a lit fuse, faces the player outright. Something
    // winding up at you is looking at you, and it is standing still besides, so
    // there is nothing else for the heading to follow.
    if (m.windup || (m.kind == MOB_CREEPER && m.timer)) { tx = dx; ty = dy; }
    const float tl = sqrtf(tx * tx + ty * ty);
    if (tl > 1e-4f) {
      const float nx = (float)m.hx * (1.0f - FACE_SMOOTH)
                     + tx / tl * 127.0f * FACE_SMOOTH;
      const float ny = (float)m.hy * (1.0f - FACE_SMOOTH)
                     + ty / tl * 127.0f * FACE_SMOOTH;
      // Re-normalised back out to the byte range. Smoothing two vectors that
      // disagree shortens the result, and repeated over a night it would shrink
      // to nothing and take all the resolution out of the facing test with it.
      const float nl = sqrtf(nx * nx + ny * ny);
      if (nl > 1e-4f) {
        m.hx = (int8_t)(nx / nl * 127.0f);
        m.hy = (int8_t)(ny / nl * 127.0f);
      }
    }
  }

  // Made no real headway: something is in the way that steering cannot see.
  const float mx = world::deltaX(wasX, m.x), my = world::deltaY(wasY, m.y);
  if (mx * mx + my * my < (v * 0.3f) * (v * 0.3f)) m.flowHold = FLOW_HOLD;

  // A mob in a pocket the flow field cannot reach out of — behind a ridge it
  // cannot climb, say — works at the barrier forever. It never arrives, but it
  // holds one of the night's slots, so the wave that actually reaches the
  // player is quietly smaller than the one the director budgeted for. Give up
  // and hand the slot back so a replacement can be sent somewhere useful.
  //
  // Measured as progress, not as movement: a mob boxed in still shuffles
  // around inside its cell every tick, so "did it move" never accumulates.
  // What matters is whether it has got any closer than it ever has before.
  //
  // Distance-gated, because a mob working at a wall the player has just sealed
  // themselves behind is doing exactly what it should be doing.
  const float post = sqrtf((world::deltaX(m.x, s.cam.px)) * (world::deltaX(m.x, s.cam.px))
                         + (world::deltaY(m.y, s.cam.py)) * (world::deltaY(m.y, s.cam.py)));
  //
  // Only while it is actually trying to arrive. A wandering mob makes no
  // progress toward the player BY DESIGN, so counting its idleness would
  // despawn every wanderer fifteen seconds after it spawned and turn the night
  // into a churn of spawn and give-up.
  if (m.state != MS_HUNT && m.state != MS_ALERT) {
    m.idle = 0;
  } else if (post < m.bestDist - 0.5f) {
    m.bestDist = post;
    m.idle = 0;
  } else if (post > STUCK_DIST && ++m.idle > STUCK_TICKS) {
    // It gave its budget slot back too, when there was a budget. Under a cap
    // there is nothing to hand back: dying drops the live count, and the
    // spawner notices on its next tick.
    m.alive = false;
  }
  return ev;
}

// ---- player -----------------------------------------------------------------

// True if a body of radius r centred at (bx, by), standing with its feet at
// bz, occupies the block (x, y, z). A body is a column HEADROOM tall, so this
// is the test that stops a player sealing themselves inside their own build.
static bool bodyOccupies(float bx, float by, int bz, float r,
                         int x, int y, int z, int tall = world::HEADROOM) {
  if (z < bz || z >= bz + tall) return false;
  // The body measured into the cell's own frame, so a body at x 0.1 still
  // overlaps cell 95 across the seam.
  bx = (float)x + 0.5f + world::deltaX((float)x + 0.5f, bx);
  by = (float)y + 0.5f + world::deltaY((float)y + 0.5f, by);
  // Nearest point of the cell to the body's centre, which is the cheap way to
  // ask "does this disc overlap this square" without a per-corner test.
  const float cx = bx < (float)x ? (float)x : (bx > (float)x + 1.0f ? (float)x + 1.0f : bx);
  const float cy = by < (float)y ? (float)y : (by > (float)y + 1.0f ? (float)y + 1.0f : by);
  const float dx = bx - cx, dy = by - cy;
  return dx * dx + dy * dy < r * r;
}

// Puts a block against the face the crosshair is on.
//
// The target is always hit + normal, so a placed block always touches
// something solid by construction — which is why place-against-face is the
// primitive here and place-at-cell is not. It is also why there is no separate
// "is it supported" rule to get wrong.
// True if a block at (tx, ty, tz) would sit inside the player, a mob or a
// villager. In flight the feet are rarely on a whole block, so the player's body
// can reach into a third cell and is tested that tall.
static bool cellTaken(const State& s, int tx, int ty, int tz) {
  // The shop room's pad stays clear: a block on it would leave the portal
  // landing him inside it and the pad unable to send him home.
  {
    const world::ShopRoom& r = world::shopRoom();
    int px, py;
    if (r.on && world::shopCell(world::SHOP_PAD_R, world::SHOP_PAD_C, px, py) &&
        tx == px && ty == py && tz >= (int)r.floorZ && tz < (int)r.topZ - 3)
      return true;
  }
  const bool part = s.flying && s.footZ > floorf(s.footZ);
  if (bodyOccupies(s.cam.px, s.cam.py, (int)s.feetZ, s.bodyR, tx, ty, tz,
                   world::HEADROOM + (part ? 1 : 0)))
    return true;
  for (int i = 0; i < MAX_MOBS; ++i) {
    const Mob& m = s.mobs[i];
    if (m.alive && bodyOccupies(m.x, m.y, (int)m.z, MOB_RADIUS, tx, ty, tz))
      return true;
  }
  for (int i = 0; i < VILLAGERS; ++i) {
    const Villager& v = s.villagers[i];
    if (v.alive && bodyOccupies(v.x, v.y, (int)v.z, VILLAGER_R, tx, ty, tz))
      return true;
  }
  return false;
}

static uint32_t placeAgainstFace(State& s, uint8_t held) {
  const int tx = (int)s.aimX + s.aimNX;
  const int ty = (int)s.aimY + s.aimNY;
  const int tz = (int)s.aimZ + s.aimNZ;

  if (tz < 0 || tz >= world::MAX_H)      return EV_CANT_PLACE;
  if (world::isBedrock(tx, ty))           return EV_CANT_PLACE;
  // Nothing gets built from mid-air. The body-volume test below is what stops
  // pillaring straight up out of a wave, and it measures from feetZ — which the
  // jump deliberately stops updating while the player is off the ground. At the
  // top of an arc the volume has risen with them and the cell they took off
  // over is no longer covered, so without this a jump-and-place would put that
  // pillar back. Refusing outright is also the honest rule to explain.
  // Flight is the exception: feetZ follows the body there, so the volume test
  // below measures from where the player really is.
  if (s.airborne && !s.flying)           return EV_CANT_PLACE;

  // Not inside the player, and not inside anything alive. This replaces an
  // older test that refused only the cell the player was standing in — which
  // was both too weak (it ignored the block over their head) and aimed at the
  // wrong thing: what it was really guarding against was pillaring straight up
  // out of a wave, and a body-sized volume guards that properly.
  if (cellTaken(s, tx, ty, tz))          return EV_CANT_PLACE;

  switch (world::place(tx, ty, tz, held)) {
    case world::PLACE_OK:      break;
    case world::PLACE_NO_ROOM: return EV_NO_ROOM;
    default:                   return EV_CANT_PLACE;
  }

  takeItem(s, held, 1);
  s.sfxDigMat = held;           // the place cue is material-classed too
  s.swingCooldown = BUILD_TICKS;
  s_flowAge = FLOW_PERIOD;      // the map changed; repath next tick
  return EV_PLACE;
}

// ---- the building guns ----------------------------------------------------------
//
// Building at range, for laying out a base from the air. Both are free: no
// stock is spent, nothing drops, and none of it counts toward points, quests
// or milestones, so they are a building kit and not a way through the game.

// A material the creation gun may lay. Lava and bedrock are the two that would
// make the gun a weapon or a wall that cannot come down again.
static bool gunLays(uint8_t m) {
  return m < world::B_ITEMS && m != world::B_LAVA && m != world::B_BEDROCK && m != world::B_GLOW;
}

void stepHeld(State& s, int delta) {
  if (delta == 0) return;
  if (heldItem(s) == specialId(SI_CREATOR)) {
    int m = s.gunMat;
    for (int k = 0; k < world::B_ITEMS; ++k) {
      m = (m + (delta > 0 ? 1 : world::B_ITEMS - 1)) % world::B_ITEMS;
      if (gunLays((uint8_t)m)) break;
    }
    s.gunMat = (uint8_t)m;
    return;
  }
  const int n = ((int)s.sel + (delta > 0 ? 1 : SLOT_N - 1)) % SLOT_N;
  s.sel = (uint8_t)n;
}

static void gunPattern(State& s, int tx, int ty, int tz);   // game_juice.inl

static uint32_t gunFire(State& s, uint8_t kind) {
  raycast::Hit hit;
  if (!raycast::pick(s.cam, GUN_REACH, hit) || world::isBedrock(hit.x, hit.y))
    return 0;
  // The beam ends on the face it struck.
  s.beamKind  = kind;
  s.beamTicks = BEAM_TICKS;
  s.beamX = (float)hit.x + 0.5f + 0.5f * (float)hit.nx;
  s.beamY = (float)hit.y + 0.5f + 0.5f * (float)hit.ny;
  s.beamZ = (float)hit.z + 0.5f + 0.5f * (float)hit.nz;

  if (kind == SI_CREATOR) {
    const int tx = hit.x + hit.nx, ty = hit.y + hit.ny, tz = hit.z + hit.nz;
    if (tz < 0 || tz >= world::MAX_H || world::isBedrock(tx, ty)) return EV_CANT_PLACE;
    if (cellTaken(s, tx, ty, tz)) return EV_CANT_PLACE;
    switch (world::place(tx, ty, tz, s.gunMat)) {
      case world::PLACE_OK:      break;
      case world::PLACE_NO_ROOM: return EV_NO_ROOM;
      default:                   return EV_CANT_PLACE;
    }
    s.sfxDigMat = s.gunMat;
    s_flowAge = FLOW_PERIOD;
    if (s.gunMode != GM_SINGLE) gunPattern(s, tx, ty, tz);   // line or wall
    return EV_PLACE;
  }

  uint8_t m = 0, b = 0;
  if (world::mine(hit.x, hit.y, hit.z, 1 << 20, m, b) != world::MINE_BROKE)
    return EV_CANT_PLACE;          // lava and bedrock stay
  if (s.aimValid && s.aimX == hit.x && s.aimY == hit.y && s.aimZ == hit.z)
    s.aimValid = false;
  spark(s, SP_BREAK, (float)hit.x + 0.5f, (float)hit.y + 0.5f,
        (float)hit.z + 0.5f, m, 160);
  s.sfxDigMat = m;
  s_flowAge = FLOW_PERIOD;
  return EV_BLOCK_BROKE;
}

// The build key with the creation gun in hand takes the block it is aimed at,
// so a wall can be matched without cycling through the list.
static void gunTakeMat(State& s) {
  raycast::Hit hit;
  if (!raycast::pick(s.cam, GUN_REACH, hit)) return;
  const uint8_t m = world::blockAt(hit.x, hit.y, hit.z);
  if (gunLays(m)) s.gunMat = m;
}

// game_life.inl, below: the village, quests, goods, milestones, the console.
static uint32_t villagerStep(State& s);
static void reachMilestone(State& s, uint8_t m);
static uint32_t noteMined(State& s, uint8_t mat);
// game_juice.inl, below: the v4 toys (juices, plunger, bubbles, balls,
// waystones, the map compass, hats, the pet rock, the gun modes).
static uint32_t juiceUse(State& s, uint8_t kind);
static uint32_t juiceBuild(State& s, uint8_t kind);
static uint32_t juiceStep(State& s);
static float juiceWalkMul(const State& s);
static float juiceJumpMul(const State& s);

#include "game_mod.inl"
#include "game_life.inl"
#include "game_fell.inl"
#include "game_window.inl"
#include "game_keepwalk.inl"
#include "game_ride.inl"
#include "game_juice.inl"
#include "game_shop.inl"

static uint32_t playerAct(State& s) {
  uint32_t ev = 0;

  // Doing anything at all is loud. Every way the player acts on the world --
  // swinging, mining, building -- comes through here, so this is the one place
  // that has to say so, and it is what lets a mob notice a player it cannot
  // see. Set rather than accumulated: what matters is how recently you made a
  // noise, not how many you made.
  s.noise = NOISE_TICKS;

  // A mob in the swing arc takes priority over the block behind it — otherwise
  // ACT would mine a wall while a zombie chews on you.
  if (!s.swingCooldown) {
    int target = -1;
    float bestD = MELEE_REACH;
    for (int i = 0; i < MAX_MOBS; ++i) {
      Mob& m = s.mobs[i];
      if (!m.alive) continue;
      const float dx = world::deltaX(s.cam.px, m.x), dy = world::deltaY(s.cam.py, m.y);
      const float flat = sqrtf(dx * dx + dy * dy);
      // Same rule in both directions: if a mob cannot reach up a cliff to hit
      // the player, the player cannot reach down one to hit it either.
      const float d = reachOf(s, m, flat);
      if (d > bestD || flat < 0.001f) continue;
      if ((dx / flat) * s.cam.dx + (dy / flat) * s.cam.dy < MELEE_DOT) continue;
      bestD = d; target = i;
    }
    if (target >= 0) {
      s.swingCooldown = SWING_TICKS;
      Mob& m = s.mobs[target];
      // What is in the hand decides the blow. A pickaxe is a fist with a
      // handle here -- it swings for the same one heart bare hands do, which
      // is what makes carrying a sword through a night worth a slot.
      const uint8_t held = heldItem(s);
      const bool sword = isTool(held) && toolKind(held) == TK_SWORD;
      m.hp = (int16_t)(m.hp - (sword ? toolInfo(TK_SWORD, toolTier(held)).damage
                                     : HAND_DAMAGE));
      // Wear on the blow that LANDED, not on the swing. A whiff costs nothing;
      // see the miss branch below, which never reaches this.
      if (sword) ev |= wearTool(s);
      m.hitFlash = HIT_FLASH;
      // Hit, and now it knows exactly where you are. Nothing else in the state
      // machine outranks being struck.
      m.state = MS_HUNT;
      m.attn  = 0;
      m.repos = 0;
      kick(s, 5);
      // Full magnitude: the count in render::emit() is scaled by this, and
      // at 120 a hit spent less than half the particles it was written for.
      spark(s, SP_HIT, m.x, m.y, (float)m.z + 0.95f, 0, 255);
      s.sfxHitKind = m.kind;
      ev |= EV_SWING | EV_MOB_HIT;

      // Shove it back along the swing. Without this a hit has no consequence
      // you can see — the mob keeps standing exactly where it was and combat
      // is just two health bars ticking down. Knockback also buys the player a
      // moment, which is what makes backing out of a crowd possible at all.
      const float kx = world::deltaX(s.cam.px, m.x), ky = world::deltaY(s.cam.py, m.y);
      const float kl = sqrtf(kx * kx + ky * ky);
      if (kl > 0.001f) {
        slide(m.x, m.y, kx / kl * KNOCKBACK, ky / kl * KNOCKBACK,
              MOB_RADIUS, (int)m.z);
        m.windup = 0;              // interrupted mid-swing
      }
      if (m.hp <= 0) {
        ++s.mobsDefeated;
        // A creeper killed mid-fuse still goes off. Disarming one is a reward
        // for hitting it early, not for hitting it at all.
        if (m.kind == MOB_CREEPER && m.timer) ev |= detonate(s, m);
        else {
          m.alive = false;
          spark(s, SP_DEATH, m.x, m.y, (float)m.z + 0.8f, 0, 255);
          s.sfxDiedKind = m.kind;
          ev |= EV_MOB_DIED;
          // Cut down before the fuse caught, and that is what it pays for. This
          // is the only way to get health back after dark -- PATCH wants leaves
          // and wood, which is an errand for the daylight -- and it is
          // deliberately payment for reading a creeper early rather than for
          // killing one at all. One that detonates leaves a crater and nothing
          // else; see the branch above.
          //
          // `m.timer` is what tells the two apart, and it can be trusted to
          // because nothing in the program writes a creeper's timer except the
          // fuse. That is an invariant worth keeping rather than a coincidence.
          //
          // Not on the lava path either (see updateMob): a heart is payment for
          // a read, not for a corpse, and lava eats drops anyway.
          if (m.kind == MOB_CREEPER)
            spawnDrop(s, ITEM_HEART, 1, 0, m.x, m.y, (float)m.z + 0.8f,
                      0.0f, 0.0f, HEART_LOFT / (float)TICK_HZ, HEART_ARM);
        }
      }
      return ev;
    }
  }

  // Nothing in the arc and nothing under the crosshair: the swing still happens.
  // Returning silently leaves the one input the player presses most often doing
  // nothing at all when it misses — no motion, no sound, no animation.
  //
  // Rate-limited by the animation rather than by the swing cooldown: an
  // eighteen-tick lockout for hitting air would make combat sluggish the moment
  // a mob stepped into range mid-swing. This fires once per swing, about four
  // a second, and never blocks a real one.
  if (!s.aimValid) {
    ev |= EV_SWINGING;                 // keeps the tool animating, see tick()
    if (s.toolPhase == WHIFF_FRAME) ev |= EV_WHIFF;
    return ev;
  }

  uint8_t dropM = 0, dropB = 0;

  // What is in your hand decides how fast this goes. Bare hands and a fistful
  // of dirt are the same thing — Minecraft's rule, and the one that makes the
  // hotbar a choice rather than a label: keeping the pickaxe selected costs you
  // the ability to place, and placing costs you the ability to dig quickly.
  const uint8_t held = heldItem(s);
  int effort = HAND_EFFORT;
  // Any tool answers from the table, not just a pickaxe. A sword's entry is
  // already HAND_EFFORT, so this changes nothing today -- it means the table
  // stays the single place a tool's digging speed is written down, instead of
  // half of it living in the condition here.
  if (isTool(held)) effort = toolInfo(toolKind(held), toolTier(held)).effort;
  if (isSpecial(held) && specialMines(specialKind(held))) effort = SPECIAL_EFFORT;
  effort = (int)((float)effort * mineMul());   // the console's; exact at 1
  if (effort < 1) effort = 1;          // never zero, or a slot would be a wall

  // Named before the swing lands, so the dig cue knows what it is chipping at
  // even on the ticks that break nothing.
  s.sfxDigMat = world::blockAt(s.aimX, s.aimY, s.aimZ);

  // The block the crosshair is on, not the top of the column it belongs to --
  // or aiming at the foot of a six-high wall takes the block off its top.
  switch (world::mine(s.aimX, s.aimY, s.aimZ, effort, dropM, dropB)) {
    case world::MINE_BROKE: {
      // Grass gives dirt, as it does in Minecraft. It is also one material
      // fewer competing for the eight slots the bar has for thirteen.
      // The realms' rock gives what it is nearest to: basalt gives stone,
      // ice gives snow (world::dropOf); nothing that cannot be held is given.
      const uint8_t yield = (dropM == world::B_GRASS) ? (uint8_t)world::B_DIRT
                                                      : world::dropOf(dropM);
      // What the bar cannot take is spilled on the spot rather than vanishing
      // into a count with no slot to show it. Mining a material you have no
      // room for is now a visible event with a thing you can go and pick up,
      // which is the whole point of the change.
      const int took = yield < world::B_ITEMS ? giveMat(s, yield, dropB) : (int)dropB;
      if (took < dropB)
        spillAt(s, yield, dropB - took, (float)s.aimX + 0.5f,
                (float)s.aimY + 0.5f, (float)s.aimZ + 0.5f);
      // A pickaxe is spent per block broken, not per tick of effort: a tough
      // block and a soft one cost it the same, which is what makes a better
      // tier worth more than its speed.
      if (isTool(held) && toolKind(held) == TK_PICK) ev |= wearTool(s);
      // Shards take the colour of what came off, so digging coal out of a
      // stone face looks different from digging the face itself.
      spark(s, SP_BREAK, (float)s.aimX + 0.5f, (float)s.aimY + 0.5f,
            (float)s.aimZ + 0.5f, dropM, 200);
      s_flowAge = FLOW_PERIOD;      // the map changed; repath next tick
      s.points += 1;                // the mod's rule: a point a block
      ev |= EV_BLOCK_BROKE;
      ev |= noteMined(s, yield < world::B_ITEMS ? yield : (uint8_t)world::B_STONE);
      // Now and then a leaf has an apple in it. Its own dice, so mining a
      // tree does not reshuffle when the night's mobs arrive.
      if (dropM == world::B_LEAVES && lootRoll(s) < appleChance()) {
        if (!giveGood(s, GD_APPLE, 1))
          spawnDrop(s, ITEM_APPLE, 1, 0, (float)s.aimX + 0.5f, (float)s.aimY + 0.5f,
                    (float)s.aimZ + 0.5f, 0.0f, 0.0f, 0.0f, 0);
      }
      // Cut through a trunk and the tree above comes down (game_fell.inl).
      if (dropM == world::B_WOOD) ev |= fellTree(s, s.aimX, s.aimY, s.aimZ);
      if (isSpecial(held))
        ev |= modOnBreak(s, specialKind(held), s.aimX, s.aimY, s.aimZ);
      break;
    }
    default:
      ev |= EV_MINE_STEP;
      break;
  }
  return ev;
}

// ---- tick -------------------------------------------------------------------

uint32_t tick(State& s, const Input& inHeld) {
  if (s.dead) return 0;

  // Keepwalk drives the keys while it is on; any movement key of his ends it.
  Input in = inHeld;
  keepWalkInput(s, in);
  const float walkFromX = s.cam.px, walkFromY = s.cam.py;

  uint32_t ev = 0;
  if (s.swingCooldown) --s.swingCooldown;
  if (s.hurtFlash)     --s.hurtFlash;
  if (s.iframes)       --s.iframes;
  if (s.noise)         --s.noise;
  if (s.shake)         --s.shake;
  for (int i = 0; i < MAX_MOBS; ++i)
    if (s.mobs[i].hitFlash) --s.mobs[i].hitFlash;

  // -- look and move
  const float turn = turnSpeed() / (float)TICK_HZ;
  if (in.left)  s.angle -= turn;
  if (in.right) s.angle += turn;
  raycast::setAngle(s.cam, s.angle);

  // Pitch is a horizon offset, not a rotation — see raycast::Camera. One key
  // puts it back at rest; holding both look keys does the same, so a board with
  // no third key to spare can still recentre.
  {
    const float step = PITCH_SPEED * raycast::VIEW_SCALE / (float)TICK_HZ;
    float h = s.pitch;
    if (in.lookCentre || (in.lookUp && in.lookDown)) {
      h = (float)raycast::HORIZON;
    } else if (in.lookUp) {
      h += step;
    } else if (in.lookDown) {
      h -= step;
    }
    // ...and otherwise it stays where it was put. See PITCH_SPEED.
    const float lo = (float)(raycast::HORIZON - raycast::PITCH_DOWN);
    const float hi = (float)(raycast::HORIZON + raycast::PITCH_UP);
    s.pitch = h < lo ? lo : (h > hi ? hi : h);
    raycast::setPitch(s.cam, (int)(s.pitch + 0.5f));
  }

  // -- take-off
  //
  // The latch, not an edge from the HAL: one Input covers up to MAX_CATCHUP
  // ticks, so testing in.jump alone would launch the player once per tick. See
  // Input::jump. Refusing while already airborne is what makes this a jump and
  // not a flight control.
  // -- flight, on the press of its key
  //
  // On, the body holds its height: no gravity, the jump key climbs and the
  // down key sinks. Off, it is an ordinary body in the air again and falls.
  rideStep(s, in);
  if (in.jump && !s.jumpHeld && s.airborne && !s.flying && onChicken()) rideFlap(s);
  if (in.fly && !s.flyHeld && g_ride.on == RIDE_NONE) {
    s.flying = !s.flying;
    if (s.flying) {
      if (!s.airborne) s.footZ = (float)s.feetZ;
      s.airborne = true;
      s.airDX = s.airDY = 0.0f;
    }
    s.jumpVel = 0.0f;
  }
  s.flyHeld = in.fly;
  if (s.flying) s.airborne = true;   // a teleport may have set it down

  if (in.jump && !s.jumpHeld && !s.airborne) {
    s.airborne = true;
    s.footZ    = (float)s.feetZ;
    s.jumpVel  = jumpSpeed() * juiceJumpMul(s) * (onChicken() ? RIDE_JUMP : 1.0f) / (float)TICK_HZ;
    // Fixed here and never re-read: the arc carries forward on its own, which
    // is the whole point of one key meaning up AND forward.
    s.airDX    = s.cam.dx * JUMP_FWD / (float)TICK_HZ;
    s.airDY    = s.cam.dy * JUMP_FWD / (float)TICK_HZ;
    ev |= EV_JUMP;
  }
  s.jumpHeld = in.jump;

  // The height every movement test is measured from. On the ground that is
  // feetZ; in the air it is the arc, which is what lets a jump clear a ledge
  // the walker would have been stopped by.
  const int fromH = s.airborne ? (int)floorf(s.footZ) : (int)s.feetZ;

  float fwd = 0.0f;
  if (in.fwd)  fwd += 1.0f;
  if (in.back) fwd -= STRAFE_SCALE;
  // Steering in mid-air is damped rather than removed. Removed entirely, a jump
  // that started a hair off line could not be saved and read as the game taking
  // the controls away; at full strength the arc is not an arc at all.
  // Flight steers at full strength and faster than walking; shift runs on the
  // ground and in the air alike.
  const float ctl = s.flying ? FLY_SPEED : ((s.airborne && !onChicken()) ? AIR_CONTROL : 1.0f);
  // Water is waded, at a little over half the pace.
  const float wade = (!s.flying && !s.airborne &&
                      world::isWater(world::blockAt((int)s.cam.px, (int)s.cam.py, (int)s.feetZ - 1)))
                         ? (inBoat() ? BOAT_RUN : 0.55f) : 1.0f;
  const float run = (in.ultra ? RUN_MUL * ULTRA_MUL : (in.run ? RUN_MUL : 1.0f)) * wade *
                    (onChicken() ? RIDE_RUN : 1.0f);
  float mx = 0.0f, my = 0.0f;
  // Flight goes where the view points: forward with the view raised climbs,
  // with it lowered sinks, and backing up does the reverse. The slope is the
  // view's, measured from its resting place, so the view at rest flies level.
  // The speed is shared between across and up, not added to.
  float flyZ = 0.0f;
  if (fwd != 0.0f) {
    float v = fwd * ctl * run * walkSpeed() * juiceWalkMul(s) / (float)TICK_HZ;
    if (s.flying) {
      const float slope = (s.pitch - (float)raycast::HORIZON) / raycast::PROJ;
      const float k = 1.0f / sqrtf(1.0f + slope * slope);
      flyZ = v * slope * k;
      v *= k;
    }
    mx += s.cam.dx * v;
    my += s.cam.dy * v;
  }
  if (s.airborne && !s.flying) { mx += s.airDX; my += s.airDY; }
  // Every tick, standing still included: a body found wedged gets itself out
  // without needing a key pressed first. A move longer than MOVE_STEP is made
  // in equal parts, each tested, so ultra speed stops at a wall as a walk does.
  bool free = true;
  {
    const float ax = fabsf(mx), ay = fabsf(my);
    int parts = (int)ceilf((ax > ay ? ax : ay) / MOVE_STEP);
    if (parts < 1) parts = 1;
    for (int i = 0; i < parts && free; ++i)
      free = slide(s.cam.px, s.cam.py, mx / (float)parts, my / (float)parts, s.bodyR,
                   fromH, s.airborne ? s.footZ : -1.0f);
  }
  if (!free) {
    // Wedged, with no open space within reach: up and out onto the top of
    // the column it is in, as the grounded branch below does for a pillar
    // that grew around the body.
    const int top = columnTop((int)floorf(s.cam.px), (int)floorf(s.cam.py));
    if (top <= world::MAX_H - world::HEADROOM) {
      s.footZ   = (float)top;
      s.feetZ   = (uint8_t)top;
      s.jumpVel = 0.0f;
      if (!s.flying) s.airborne = false;
    }
  }

  // The eye chases the ground under it instead of being pinned to it. A step up
  // is already automatic — world::STEP_UP lets a body walk onto a one-block
  // rise without asking — but assigning the new height outright moved the view
  // a whole world unit between two frames, and what the player saw was a jump
  // cut, not a step. The spring below is that same automatic step with the
  // motion put back into it.
  //
  // A body in mid-air is the one case where the ground under it is NOT where it
  // is, so the reassignment below is gated rather than sitting beside the arc.
  if (s.flying) {
    // No gravity: the keys and the view set the climb outright, so letting
    // go of everything holds the height.
    const float climb = FLY_CLIMB * run / (float)TICK_HZ;
    s.jumpVel = (in.jump ? climb : (in.down ? -climb : 0.0f)) + flyZ;
    s.footZ  += s.jumpVel;
    if (s.footZ > FLY_TOP) s.footZ = FLY_TOP;

    const int cx = (int)s.cam.px, cy = (int)s.cam.py;
    if (s.jumpVel > 0.0f) {
      // The same head test as the jump below.
      const float head = s.footZ + (float)world::HEADROOM;
      const int   hz   = (int)floorf(head);
      if (hz < world::MAX_H && overBody(s.cam.px, s.cam.py, s.bodyR, hz))
        s.footZ = (float)hz - (float)world::HEADROOM;
    }
    // Resting on whatever is under the body, as the jump does on landing.
    // Flight stays on, so the down key on the ground does nothing and the jump
    // key lifts straight off again.
    uint8_t sfc = world::surfaceUnder(cx, cy, fromH);
    if (sfc == world::NO_SURFACE) sfc = world::groundAt(s.cam.px, s.cam.py);
    if (s.footZ <= (float)sfc) {
      s.footZ = (float)sfc;
      s.jumpVel = 0.0f;
    }
    // feetZ follows the body in flight, so building and the body test that
    // guards it measure from where the player is, not where they took off.
    s.feetZ = (uint8_t)floorf(s.footZ);
    s.eyeVel = 0.0f;
    s.eyeZ  = s.footZ + raycast::EYE;
    s.cam.z = s.eyeZ;
  } else if (s.airborne) {
    // Same integrator, same gravity, same units as a dropped item — see the
    // DROP_GRAVITY block in stepDrops(). There is one gravity in this world.
    const float G = gravity() / (float)TICK_HZ / (float)TICK_HZ *
                    ((onChicken() && s.jumpVel < 0.0f) ? RIDE_GLIDE : 1.0f);
    s.jumpVel -= G;
    s.footZ   += s.jumpVel;
    if (s.footZ > FLY_TOP) { s.footZ = FLY_TOP; s.jumpVel = 0.0f; }

    const int cx = (int)s.cam.px, cy = (int)s.cam.py;
    if (s.jumpVel > 0.0f) {
      // Bonking a ceiling is a test on the cell the HEAD is entering, not the
      // one the feet are in: the body spans [footZ, footZ + HEADROOM), and with
      // a fractional height those are different cells. Getting this wrong is
      // how a player rises through a floor by a fraction of a block.
      const float head = s.footZ + (float)world::HEADROOM;
      const int   hz   = (int)floorf(head);
      if (hz < world::MAX_H && overBody(s.cam.px, s.cam.py, s.bodyR, hz)) {
        s.footZ   = (float)hz - (float)world::HEADROOM;
        s.jumpVel = 0.0f;
      }
      // Note what this does for someone who has walled themselves in: a block
      // directly over the head means footZ cannot exceed where it started, so
      // they do not leave the ground at all. Jumping is not a way out of a box.
    } else {
      // Asked from fromH, the height this tick's move was allowed from, not
      // from where the fall has just taken the feet. The arc may carry the
      // body over a cell one block higher (a step, which slide() allowed from
      // fromH); asked from the lower height that cell has no surface at all,
      // its top block is in the way, and the body used to fall through it
      // and on through the floor of the world, forever (the soak test found
      // it, seed 9001).
      uint8_t sfc = world::surfaceUnder(cx, cy, fromH);
      // Still nowhere: the world moved under the arc (a blast). The terrain,
      // as the grounded branch below does, rather than falling for good.
      if (sfc == world::NO_SURFACE) sfc = world::groundAt(s.cam.px, s.cam.py);
      if (s.footZ <= (float)sfc) {
        s.footZ    = (float)sfc;
        s.feetZ    = sfc;
        s.airborne = false;
        // Hand the impact to the spring rather than stopping dead. eyeZ is
        // about to sit exactly on its target, so d is zero and the only thing
        // left moving is this velocity — the view dips and recovers, and a
        // landing crouch falls out of machinery that already exists.
        s.eyeVel   = s.jumpVel;
        s.jumpVel  = 0.0f;
        ev |= EV_LAND;
      }
    }

    // No spring while airborne. The arc is real physics and is already smooth;
    // easing the eye toward it would only lag it behind the body.
    s.eyeZ  = s.footZ + raycast::EYE;
    s.cam.z = s.eyeZ;
  } else {
    // Where the feet are is a fact about the world and is resolved first; the
    // eye then chases it. Keeping the two separate is what lets a bridge deck
    // be walked onto — the surface can jump a block while the view does not.
    const uint8_t sfc = world::surfaceUnder((int)s.cam.px, (int)s.cam.py,
                                            (int)s.feetZ);
    // Nothing within a step means the world moved rather than the body: a
    // column grew under the player, or a blast dropped the floor away. Snapping
    // to the terrain is what un-wedges them — left at a stale height they stand
    // inside the pillar that just rose around them, and every later step-up
    // test is measured from a height they are not at.
    s.feetZ = (sfc == world::NO_SURFACE)
                ? world::groundAt(s.cam.px, s.cam.py)
                : sfc;
    // Walking off a ledge stays here, on the instant reassignment it has always
    // had. `airborne` is set by the jump key and by nothing else: this is a
    // jump, not a fall-physics rewrite, and stepping off a cliff should read
    // exactly as it did before.
    s.footZ = (float)s.feetZ;
    const float target = (float)s.feetZ + raycast::EYE;
    const float d = target - s.eyeZ;
    if (d * d < EYE_SNAP * EYE_SNAP && s.eyeVel * s.eyeVel < EYE_SNAP * EYE_SNAP) {
      s.eyeZ = target;
      s.eyeVel = 0.0f;
    } else {
      s.eyeVel = (s.eyeVel + d * EYE_PULL) * EYE_DAMP;
      s.eyeZ += s.eyeVel;
    }
    s.cam.z = s.eyeZ;
  }

  // -- a big world's window follows him, and keepwalk counts the step
  keepWalkAfter(s, walkFromX, walkFromY);
  windowStep(s);
  // Big and Tiny juice move the eye; eased in game_juice.inl, applied here so
  // the crosshair and the picture agree.
  s.cam.z = s.eyeZ + s.eyeExtra;

  // -- what the crosshair is on
  raycast::Hit hit;
  const bool got = raycast::pick(s.cam, reach(), hit);
  if (got && !world::isBedrock(hit.x, hit.y)) {
    if (s.aimValid && (hit.x != s.aimX || hit.y != s.aimY || hit.z != s.aimZ))
      world::resetDamage(s.aimX, s.aimY, s.aimZ);
    s.aimValid = true;
    s.aimX = hit.x; s.aimY = hit.y; s.aimZ = hit.z;
    s.aimNX = hit.nx; s.aimNY = hit.ny; s.aimNZ = hit.nz;
    s.aimOnTop = (hit.face == raycast::F_TOP);
  } else {
    if (s.aimValid) world::resetDamage(s.aimX, s.aimY, s.aimZ);
    s.aimValid = false;
  }

  // -- act / build
  // A shop item that is not a pickaxe works on the press, once: the spawner,
  // the rod, the throws. Holding the key does not repeat it.
  // A stand in the secret shop takes both keys: a press buys, and nothing
  // held at it mines or builds (game_shop.inl).
  const int stand = aimedStand(s);
  s.standAim = (int8_t)stand;
  if (stand >= 0 && ((in.act && !s.actHeld) || (in.build && !s.buildHeld)))
    ev |= shopBuyAt(s, stand);
  const bool actIn = in.act && stand < 0, buildIn = in.build && stand < 0;
  const bool actEdge = actIn && !s.actHeld;
  const bool buildEdge = buildIn && !s.buildHeld;
  s.actHeld = in.act;
  s.buildHeld = in.build;
  const uint8_t heldNow = heldItem(s);
  // The frame mines by hand like an empty one; its build key hangs it.
  const bool frameHeld = heldNow == specialId(SI_FRAME);
  // The two guns fire while the act key is held, a shot every GUN_TICKS.
  const bool gunHeld = heldNow == specialId(SI_CREATOR) ||
                       heldNow == specialId(SI_ERASER);
  if (s.gunCool) --s.gunCool;
  if (s.beamTicks) --s.beamTicks;
  const bool tapItem = isSpecial(heldNow) && !specialMines(specialKind(heldNow))
                       && !frameHeld && !gunHeld;
  if (gunHeld) {
    if (actIn && s.gunCool == 0) {
      ev |= gunFire(s, specialKind(heldNow));
      s.gunCool = GUN_TICKS;
    }
    if (buildEdge && heldNow == specialId(SI_CREATOR)) gunTakeMat(s);
  }
  if (frameHeld && buildEdge) ev |= placeFrame(s);
  // A good mines by hand like an empty one; its build key uses it, once a press.
  if (isGood(heldNow) && buildEdge) ev |= useGood(s, goodKind(heldNow));
  if (gunHeld) {
    // Fired above. The hand's own dig is not running, so nothing is chipped.
    if (s.aimValid) world::resetDamage(s.aimX, s.aimY, s.aimZ);
  } else if (tapItem) {
    if (actEdge || (buildEdge && specialKind(heldNow) == SI_SHOP))
      ev |= modUse(s, specialKind(heldNow));
    else if (buildEdge)
      ev |= juiceBuild(s, specialKind(heldNow));   // the map compass picks
  } else if (actIn) {
    ev |= playerAct(s);
  } else if (s.aimValid) {
    world::resetDamage(s.aimX, s.aimY, s.aimZ);
  }

  if (s.swingCooldown == 0 && buildIn && !isSpecial(heldNow) && !isGood(heldNow)) {
    // A pickaxe and an empty hand both build nothing. That refusal IS the item
    // system from the player's side: the bar is not decoration, and the answer
    // to "why did nothing happen" is visible at the bottom of the screen.
    const uint8_t held = heldBlock(s);
    if (held >= world::B_ITEMS || s.inv[held] == 0) {
      ev |= EV_NO_BLOCKS;
    } else if (s.aimValid) {
      // The block goes against the face that was hit, not on top of whatever
      // column the crosshair happened to land on. That is the whole difference
      // between building and growing a heightmap: aim at the side of a wall and
      // the block lands beside it, aim at its top and it lands on top.
      const int px = (int)s.aimX + s.aimNX, py = (int)s.aimY + s.aimNY;
      const uint32_t placed = placeAgainstFace(s, held);
      if (placed & EV_PLACE) {
        ++s.blocksPlaced;
        notePlaced(s, held, world::wrapX(px), world::wrapY(py));
      }
      ev |= placed;
    }
  }
  s.aimDamage = s.aimValid ? world::damage(s.aimX, s.aimY, s.aimZ) : 0;
  if (world::frameCount()) sweepFrames();

  // The pickaxe swings while it is doing something and drops to rest the
  // moment it is not, so the animation reads as work rather than as idle
  // fidgeting. It free-runs rather than being retriggered per hit, which is
  // what keeps a continuous mine looking like a steady rhythm.
  if (ev & (EV_MINE_STEP | EV_BLOCK_BROKE | EV_SWING | EV_MOB_HIT | EV_SWINGING))
    s.toolPhase = (uint8_t)((s.toolPhase + 1) % TOOL_ANIM);
  else
    s.toolPhase = 0;

  // -- what left the hand, and what is lying about
  // The drop key. Tapping it fires at once because the timer is zero whenever
  // the key is up; holding it pays DROP_PERIOD between each, which is what
  // turns "empty this slot" into one long press instead of sixty taps.
  if (!in.drop) {
    s.dropTimer = 0;
  } else if (s.dropTimer) {
    --s.dropTimer;
  } else if (heldNow == specialId(SI_CREATOR)) {
    // The creation gun is never dropped; the drop key steps its mode
    // instead (single, line, wall). Held, it steps once every half second.
    s.gunMode = (uint8_t)((s.gunMode + 1) % GM_COUNT);
    s.dropTimer = (uint8_t)(TICK_HZ / 2);
  } else {
    if (dropOne(s)) ev |= EV_DROP;
    s.dropTimer = (uint8_t)DROP_PERIOD;
  }

  ev |= updateDrops(s);
  ev |= modStep(s);
  ev |= juiceStep(s);
  ev |= shopStep(s, ev);

  // -- standing in the fire
  // Lava is unbreakable, so the only answers are to bridge over it or to get
  // off it. Damage on a timer rather than per tick, or a single misstep at six
  // hearts would be instantly fatal.
  // The block under the player's feet, which is not the same question as what
  // the ground column is topped with. topMat() only ever answers for the
  // terrain, so bridging over a lava pool — building a floor and standing on
  // it, which is the whole answer the game offers to lava — kept burning you
  // through your own bridge. feetZ is the surface actually being stood on, and
  // the block below it is what that surface is made of.
  // Only while standing: in a jump feetZ stays at take-off height, so the
  // cell below it is whatever the arc passes over. A landing on lava clears
  // airborne earlier in this tick and still burns at once.
  if (!s.airborne &&
      world::isHazard(world::blockAt((int)s.cam.px, (int)s.cam.py,
                                     (int)s.feetZ - 1))) {
    if (s.burn == 0) { s.burn = 24; ev |= burnPlayer(s, 1); }
  }
  if (s.burn) --s.burn;
  if (s.dead) return ev | EV_DIED;

  // -- pathing and mobs
  if (++s_flowAge >= FLOW_PERIOD) {
    s_flowAge = 0;
    rebuildFlow((int)s.cam.px, (int)s.cam.py, (int)s.feetZ);
  }
  // Counted every tick, not once per flow rebuild: the field is only rebuilt
  // three times a second, so counting there would make SEALED_TRIGGER twenty
  // times longer than it reads and the siege would never arrive inside a night.
  updateSealed(s);
  ++s_aiTick;
  for (int i = 0; i < MAX_MOBS; ++i)
    if (s.mobs[i].alive) ev |= updateMob(s, i);
  ev |= updateArrows(s);

  if (s.dead) return ev | EV_DIED;

  // -- clock
  ++s.phaseTick;
  if (s.phase == PH_DAY) {
    if (s.phaseTick >= dayTicks()) {
      s.phase = PH_NIGHT;
      s.phaseTick = 0;
      s.spawnTimer = 0;
      ev |= EV_DUSK;
    }
  } else {
    // The dark holds as many as it can and keeps topping itself up. This used
    // to be a budget handed out at dusk — 3 + 2 per night, paid out and then
    // exhausted — so a night was a countable quantity of monsters, and once you
    // had killed them all the rest of the night was empty. A cap has no such
    // shape: the pressure is constant while it is dark and it stops when the
    // sun comes up, which is the only thing that should end a night.
    int alive = 0, creepers = 0;
    for (int i = 0; i < MAX_MOBS; ++i) {
      if (!s.mobs[i].alive) continue;
      ++alive;
      if (s.mobs[i].kind == MOB_CREEPER) ++creepers;
    }

    // A sealed-in player has opted out of the ordinary cap: the director keeps
    // sending the one thing that can do something about a wall. Its own cap is
    // much lower, because what a siege needs is for a creeper to get to the
    // wall, and a queue of them behind it is the thing that stops one.
    //
    // SIEGE_CAP counts CREEPERS, not bodies, and that distinction is the whole
    // mechanic. Counting bodies deadlocked it: the mobs already out when the
    // last block goes down are mostly zombies, they walk to the new wall and
    // press against it, wall pressers are deliberately exempt from despawning
    // -- see the hopeless-mob sweep -- and five immortal zombies against a cap
    // of four meant the director never spawned the one thing that could answer
    // the wall. The player could stand inside a box and watch a siege that
    // consisted entirely of mobs that cannot break it.
    //
    // It survived this long because it needed a night where five bodies were
    // still standing at the moment of sealing; it turned up the day the terrain
    // got easier to walk across and more of them arrived.
    const bool siege = s.sealedTicks > SEALED_TRIGGER;
    if (s.worldGone) {
      // Nothing left to come from.
    } else if (s.spawnTimer) {
      --s.spawnTimer;
    } else if (siege ? (creepers < SIEGE_CAP && alive < MAX_MOBS)
                     : (alive < mobCap())) {
      // A fixed cadence, not one that ramps with the night count. What paces a
      // night is how fast the player clears the cap, not a difficulty dial.
      s.spawnTimer = siege ? (uint16_t)(TICK_HZ / 2) : spawnPeriod();

      if (spawnNightMob(s)) {
        s.spawnFails = 0;
      } else if (++s.spawnFails >= 3) {
        // Nowhere to put one, three times running. The ordinary spawn rule
        // needs somewhere a mob could walk to the player FROM, and there are
        // two ways for that to stop existing: the player walls themselves in,
        // or — the one that actually bit — a night of creepers craters the
        // ground they are standing on and leaves them at the bottom of a pit
        // nothing can path into.
        //
        // updateSealed cannot see either case here, because it works by
        // watching live mobs fail to reach you and there are none left to
        // watch. Without this the night simply goes quiet for good: the
        // spawner refuses every position, nothing is alive to notice, and the
        // dark stops producing until dawn. Saying so out loud is what lets the
        // siege path — which puts a creeper near the wall and skips the
        // reachability test — take over, exactly as it does for a wall.
        // Comfortably past the trigger rather than one tick over it:
        // updateSealed decays this every tick that nothing alive is failing to
        // reach the player, and with nothing alive at all that is every tick.
        // Set to trigger+1 it falls back under before the next spawn attempt
        // comes round, and the siege never actually fires.
        s.sealedTicks = (uint16_t)(SEALED_TRIGGER + 2 * TICK_HZ);
        s.spawnFails = 0;
      }
    }

    if (s.phaseTick >= nightTicks()) ev |= dawnBreaks(s);   // they burn off
  }

  // -- mobs talking to themselves
  //
  // One a tick at most: a dozen zombies whose timers happen to land together
  // would otherwise stack a dozen moans into one frame, and the mixer has four
  // channels. Losing the others costs nothing — the point of the sound is that
  // something is out there, and one voice says that as well as six.
  for (int i = 0; i < MAX_MOBS; ++i) {
    Mob& m = s.mobs[i];
    if (!m.alive || m.voice == 0) continue;
    if (--m.voice) continue;
    m.voice = (uint16_t)(3 * TICK_HZ + nextRand(s) % (uint32_t)(7 * TICK_HZ));
    if (ev & EV_MOB_IDLE) continue;              // one voice a tick
    // The creeper says nothing. There is no creeper idle cue and there never
    // was -- sfx.cpp's kMobIdle quietly hands index 1 the ZOMBIE moan -- so
    // until now a creeper in the dark announced itself in another mob's voice,
    // which is worse than announcing itself not at all. Silence is also the
    // right characterisation: the hiss should be the first thing you ever hear
    // from one, and it should arrive far too late.
    if (m.kind == MOB_CREEPER) continue;
    // Only within earshot. A moan from a mob on the far side of the map is a
    // sound with no information in it.
    const float dx = world::deltaX(s.cam.px, m.x), dy = world::deltaY(s.cam.py, m.y);
    if (dx * dx + dy * dy > 18.0f * 18.0f) continue;
    s.sfxIdleKind = m.kind;
    ev |= EV_MOB_IDLE;
  }
  updateQuest(s);
  if (s.milestoneEv) { s.milestoneEv = false; ev |= EV_MILESTONE; }
  return ev;
}

}  // namespace game
