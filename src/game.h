// =============================================================================
//  game.h — the survival simulation
//
//  Free of Arduino/M5GFX (see test/test_game). Time enters as a tick count,
//  never as millis(), so a whole night can be simulated on the host in a loop.
//
//  The loop: mine by day, wall yourself in by night, survive. There is no wave
//  counter and no shop at dawn — the night simply holds as many mobs as the dark
//  will carry, and what you get out of a day is what is in your hands.
// =============================================================================
#pragma once

#include <stdint.h>
#include "raycast.h"
#include "world.h"

namespace game {

constexpr int TICK_HZ      = 60;
// Three minutes of light, two of dark. Long enough that a day is something you
// spend rather than something you race, and long enough that the sky is a fine
// enough clock on its own -- there is no phase meter to read.
constexpr int DAY_TICKS    = 180 * TICK_HZ;
constexpr int NIGHT_TICKS  = 120 * TICK_HZ;
constexpr int MAX_MOBS     = 24;

// How many mobs the dark holds at once. The dark keeps producing while there is
// room for more, and a night ends when the sun comes up rather than when a
// budget runs out. Below MAX_MOBS, because the array has to keep headroom for
// the siege path, which ignores this cap.
constexpr int MOB_CAP      = 8;
// How long the player has to be unreachable before the game answers with a
// siege. Short enough that turtling never feels safe, long enough that ducking
// behind a rock for a moment does not summon anything.
constexpr uint16_t SEALED_TRIGGER = 2 * TICK_HZ;
constexpr int TOOL_ANIM    = 16;   // frames in one pickaxe swing, ~0.27 s

// How long the player stays loud after doing something loud. Mining, building
// and swinging all set State::noise to this, and a mob within earshot of a
// noisy player comes to look -- which is what makes digging after dark a
// decision rather than free progress.
constexpr uint8_t NOISE_TICKS = 30;

enum Phase : uint8_t { PH_DAY, PH_NIGHT };

// What a mob is doing, as distinct from what it is.
//
// MS_HUNT is zero on purpose. Every posed mob in the host tests and in the
// serial dev commands is a zeroed Mob{}, and zero has to keep meaning "walk at
// the player" or a dozen combat tests go quiet without failing.
enum MobState : uint8_t {
  MS_HUNT = 0,     // has the player, and is closing
  MS_ALERT,        // heading for where they were; will not attack on the way
  MS_WANDER,       // no idea; drifting between places of its own choosing
  MS_REPOSITION,   // taking a beat -- see MobInfo's reposMode in game.cpp
  MS_STATE_COUNT
};

enum MobKind : uint8_t {
  MOB_ZOMBIE,     // melee, slow
  MOB_CREEPER,    // detonates and destroys blocks
  MOB_SKELETON,   // ranged, keeps its distance
  MOB_COUNT
};

// ---- items and the hotbar ---------------------------------------------------

// Ten slots along the bottom of the panel, one per number key 1..9 and 0, and
// what is in the selected one decides what the two action keys do.
//
// The first seven start empty. A run opens with nothing in your hands, and the
// first pickaxe is the first thing the day is for; the last three hold the
// building kit (the creation gun, the eraser gun and the shop spawner).
constexpr int SLOT_N = 10;

// What a slot can hold, as one byte. Three bands, and the order matters:
// materials occupy 0..B_COUNT-1, so every `it < world::B_ITEMS` test in the
// codebase still means exactly "is this a block" without being touched.
constexpr uint8_t TOOL_BASE  = 100;   // ..107, see toolId below
// A third band, above the tools and below SLOT_EMPTY: things that exist only on
// the floor. A pickup is never in a slot, never in inv[], has no count and
// nothing to select -- it is spent the instant it is walked over. That is what
// lets a health drop exist without the hotbar having to grow a concept, and it
// is why the band is named rather than the one id being a bare constant.
constexpr uint8_t PICKUP_BASE = 170;   // ..199 (150 until v4 job D grew the specials)
constexpr uint8_t ITEM_HEART  = PICKUP_BASE + 0;
// What a creeper leaves if it is cut down before its fuse catches. The same two
// hearts the PATCH recipe gives, deliberately: patching is a daytime errand
// that wants leaves and wood, and this is the same health bought a different
// way -- by reading a creeper early rather than by walking to a tree.
constexpr int16_t HEART_HEAL  = 2;
constexpr uint8_t SLOT_EMPTY = 201;

constexpr bool isPickup(uint8_t it) { return it >= PICKUP_BASE && it < 200; }

// A fifth band, just below the pickups: goods. Carried on the bar with a
// count, like a material, but never placed: the build key uses one instead.
// The count lives in State::goods[], and the same rule holds as for inv[]:
// goods[g] is non-zero exactly when one slot holds the good.
constexpr uint8_t GOOD_BASE = 160;   // ..169 (140 until v4 job D grew the specials)
enum Good : uint8_t {
  GD_APPLE,     // drops from leaves now and then; eaten, it heals APPLE_HEAL
  GD_BREAD,     // a quest reward; heals BREAD_HEAL
  GD_BED,       // a quest reward: sleep through a night, sets the respawn point
  GD_COMPASS,   // a quest reward: while carried the HUD can point home
  GD_COUNT
};
constexpr uint8_t ITEM_APPLE   = GOOD_BASE + GD_APPLE;     // 160
constexpr uint8_t ITEM_BREAD   = GOOD_BASE + GD_BREAD;     // 161
constexpr uint8_t ITEM_BED     = GOOD_BASE + GD_BED;       // 162
constexpr uint8_t ITEM_COMPASS = GOOD_BASE + GD_COMPASS;   // 163
constexpr bool isGood(uint8_t it) { return it >= GOOD_BASE && it < GOOD_BASE + GD_COUNT; }
constexpr uint8_t goodKind(uint8_t it) { return (uint8_t)(it - GOOD_BASE); }
constexpr int16_t APPLE_HEAL = 2;
constexpr int16_t BREAD_HEAL = 5;
// The most of one material or good a stack holds. Far past anything a run
// reaches by digging; it is what keeps a console give from wrapping a count.
constexpr uint16_t STACK_MAX = 9999;

// A fourth band, between the tools and the pickups: the mod's shop items.
// One of each, never worn out, never dropped, never an ingredient. Owned for
// the rest of the run once bought; the shop hands back one that left the bar.
constexpr uint8_t SPECIAL_BASE = 120;
enum Special : uint8_t {
  SI_SHOP,            // the shop spawner: places the portal to the shop
  SI_XL_PICK,         // his prices from here down, in his order
  SI_SUPER_PICK,
  SI_ROD_PICK,
  SI_TNT_PICK,
  SI_ULTRA_PICK,
  SI_MEGA_DYNAMITE,
  SI_METEOR,          // ours, between his and the last one
  SI_BLACK_HOLE,
  SI_WORLD_ENDER,     // his last item: every block gone
  SI_FRAME,           // the owner's extra: hangs a picture on a block face.
                      // Not sold: the page puts it on the bar once pictures
                      // are picked (grantFrame)
  SI_CREATOR,         // the creation gun: places gunMat at range, free
  SI_ERASER,          // the eraser gun: removes blocks at range, no drops
  // v4 toys (DESIGN-v4 section 6, game_juice.inl). Sold in the shop after the
  // world ender; none of them hurts anything.
  SI_JUICE_SPEED,     // juice bottles: a timed effect each (JUICE_TICKS)
  SI_JUICE_JUMP,
  SI_JUICE_GLOW,
  SI_JUICE_BIG,
  SI_JUICE_TINY,
  SI_JUICE_BOUNCY,    // poured on a block: that block bounces the player
  SI_PLUNGER,         // grappling plunger: pulls the player to the block hit
  SI_BUBBLE_WAND,     // slow bubble: pushes a mob away, lifts the player
  SI_BALL_CANNON,     // rubber ball: bounces, shoves mobs and the player
  SI_WAYSTONE,        // place, light, then warp between lit ones
  SI_MAP_COMPASS,     // points at a picked place: home, mark, bed, portal
  SI_HAT_BOX,         // wear a hat; more hats come with milestones
  SI_PET_ROCK,        // a rock with eyes that follows the player
  SI_COUNT
};
static_assert(SPECIAL_BASE + SI_COUNT <= GOOD_BASE, "specials run into goods");
// The shop's range: everything from the spawner to the world ender.
constexpr int SI_SOLD_END = SI_WORLD_ENDER + 1;
// What the shop sells: the first shelf (SI_XL_PICK..SI_WORLD_ENDER) and the
// v4 toys (SI_JUICE_SPEED..). SI_SOLD_END stays the end of the first shelf.
constexpr bool isSold(int kind) {
  return (kind >= SI_XL_PICK && kind < SI_SOLD_END) ||
         (kind >= SI_JUICE_SPEED && kind < SI_COUNT);
}
constexpr bool isJuice(int kind) { return kind >= SI_JUICE_SPEED && kind <= SI_JUICE_BOUNCY; }
constexpr uint8_t specialId(uint8_t kind) { return (uint8_t)(SPECIAL_BASE + kind); }
constexpr bool isSpecial(uint8_t it) {
  return it >= SPECIAL_BASE && it < SPECIAL_BASE + SI_COUNT;
}
constexpr uint8_t specialKind(uint8_t it) { return (uint8_t)(it - SPECIAL_BASE); }
// The four that mine like a pickaxe and do their trick on each block broken.
constexpr bool specialMines(uint8_t kind) {
  return kind == SI_XL_PICK || kind == SI_SUPER_PICK || kind == SI_TNT_PICK ||
         kind == SI_ULTRA_PICK;
}

struct SpecialInfo {
  const char* name;
  const char* line;     // what it does, one short line for the shop
  uint32_t    price;    // points
};

enum ToolKind : uint8_t { TK_PICK, TK_SWORD, TK_COUNT };
enum ToolTier : uint8_t { TT_WOOD, TT_STONE, TT_IRON, TT_DIAMOND, TT_COUNT };

constexpr uint8_t toolId(uint8_t kind, uint8_t tier) {
  return (uint8_t)(TOOL_BASE + kind * TT_COUNT + tier);
}
// How many tool ids the band holds. Named rather than written inline as
// TK_COUNT * TT_COUNT, because multiplying two different enum types together
// is deprecated in C++20 and the compiler is right to say so.
constexpr int TOOL_N = (int)TK_COUNT * (int)TT_COUNT;

constexpr bool isTool(uint8_t it) {
  return it >= TOOL_BASE && it < TOOL_BASE + TOOL_N;
}
constexpr uint8_t toolKind(uint8_t it) { return (uint8_t)((it - TOOL_BASE) / TT_COUNT); }
constexpr uint8_t toolTier(uint8_t it) { return (uint8_t)((it - TOOL_BASE) % TT_COUNT); }

// What a tool is worth in the two things a tool does. Mining is effort per
// tick against world::EFFORT_PER_TICK's 16; melee is hearts off a mob.
struct ToolInfo {
  const char* name;
  uint16_t durability;   // blocks broken, or blows landed, before it is gone
  uint8_t  effort;       // mining effort per tick
  int16_t  damage;       // melee damage
};
const ToolInfo& toolInfo(uint8_t kind, uint8_t tier);

// How much slower bare hands are than a wooden pickaxe. Minecraft's own ratio
// is about five for stone, and it is the number that gives the tool a reason to
// exist: without it "what is selected" is a label rather than a choice. It is
// also what paces the opening minute now that a run starts empty -- wood comes
// away in about four seconds by hand, stone in six.
constexpr int HAND_DIVISOR = 5;

// Bare hands, and anything held that is not a pickaxe. Named because three
// places need the same number and one of them is a test.
constexpr int HAND_EFFORT = world::EFFORT_PER_TICK / HAND_DIVISOR;
constexpr int16_t HAND_DAMAGE = 1;

// ---- crafting ---------------------------------------------------------------

// Fifteen recipes over a 2x2 grid. SHAPED: a recipe is an arrangement, not a
// multiset, and where a material sits is part of what it spells. A pickaxe is a
// wide head over a handle; a sword is a blade over a handle; a torch is coal
// over wood. The grid finally draws the recipe rather than just holding it.
//
// Matching is shaped but TRANSLATABLE: a pattern is shifted to the top-left
// before it is compared, so a two-cell vertical recipe works in either column
// and only the shape has to be right, not the corner it was built in. This is
// what the genre trains players to expect, and it removes three of the four
// ways to get a layout subtly right-but-rejected.
//
// The old design was shapeless, and the argument for it was that a player on a
// keyboard with no pointer would lay things out wrong and be told nothing. That
// argument is answered rather than ignored: matchLoose() below still does the
// old multiset compare, and the craft card says WRONG SHAPE -- not NO RECIPE --
// when the materials are right and the arrangement is not.
enum Recipe : uint8_t {
  R_PLANK, R_TORCH, R_TORCHES, R_BRICK, R_MASONRY, R_PATCH, R_SALVE,
  R_PICK_WOOD, R_PICK_STONE, R_PICK_IRON, R_PICK_DIAMOND,
  R_SWORD_WOOD, R_SWORD_STONE, R_SWORD_IRON, R_SWORD_DIAMOND,
  R_COUNT
};

constexpr int     GRID_N     = 4;     // 2x2

// The craft card's cursor visits more than the four cells: the result slot is
// where a craft is committed, and the recipe book is opened from a row under
// the grid. Making them focus stops rather than dedicated keys is what lets the
// whole card be driven by four arrows and ENTER.
constexpr uint8_t GRID_FOCUS_OUT  = 4;
constexpr uint8_t GRID_FOCUS_BOOK = 5;
constexpr uint8_t GRID_FOCUS_N    = 6;
constexpr uint8_t CELL_EMPTY = 255;   // a bare cell; not a material, not a tool
constexpr uint8_t R_NONE     = 255;   // matchGrid found nothing

// outItem is a world::Block, a tool id, or ITEM_NONE for a recipe whose whole
// result is the heal. One field rather than a block-or-tool pair because the
// three bands are already disjoint by construction -- see TOOL_BASE.
constexpr uint8_t ITEM_NONE = 254;

struct RecipeInfo {
  const char* name;
  // The pattern, read as  [0][1]
  //                       [2][3]
  // and stored already shifted to the top-left, so a recipe laid out by
  // fillGrid() is by construction a grid that matchGrid() recognises.
  uint8_t cells[GRID_N];   // materials or CELL_EMPTY; POSITION IS SIGNIFICANT
  uint8_t outItem;
  uint8_t outQty;
  uint8_t heal;            // hearts restored, for the ones that are not items
};
const RecipeInfo& recipeInfo(uint8_t r);

// Which recipe a grid spells, or R_NONE. Says nothing about whether the player
// can afford it -- the grid is an arrangement, and the cells are not spent
// until the craft commits. See canAfford.
uint8_t matchGrid(const uint8_t grid[GRID_N]);

// Which recipe the grid's MATERIALS spell, ignoring where they sit -- the old
// shapeless match, kept for one purpose: telling a player holding the right
// things in the wrong arrangement that that is what has happened. Returns
// R_NONE if the materials are wrong too, and is only meaningful when matchGrid
// has already returned R_NONE.
uint8_t matchLoose(const uint8_t grid[GRID_N]);

// Held-button state, filled by the HAL. Six flags is the whole playable input
// surface — see hal.h for how boards with fewer buttons reach it.
struct Input {
  bool left = false, right = false, fwd = false, back = false;
  bool act = false, build = false;
  // Held, not an edge: the repeat that empties a stack is paced by the
  // simulation (see DROP_PERIOD), so a board only has to say whether the key
  // is down. A board with no key to spare leaves it false and simply cannot
  // throw anything away, which costs it nothing else.
  bool drop = false;
  // Optional, and deliberately last: a board with only the six above leaves
  // these false and plays exactly as it always has, at the fixed tilt and on
  // the ground.
  bool lookUp = false, lookDown = false;
  // Puts the view back at its resting tilt in one press. A board with no key to
  // spare leaves it false and recentres by holding lookUp and lookDown together.
  bool lookCentre = false;
  // Held, not an edge -- for a reason worth stating, because "jump" reads like
  // an edge. app.cpp builds one Input per FRAME and feeds it to as many as
  // MAX_CATCHUP ticks, so an edge stored here would take off once per tick and
  // launch the player four times off one press. The rising edge is latched in
  // State::jumpHeld instead, which the simulation sees exactly once.
  bool jump = false;
  // Held. run is Shift: faster on foot and in the air. fly toggles flight on
  // its rising edge (latched in State::flyHeld, the same reason as jump). down
  // sinks while flying; jump rises.
  bool run = false, fly = false, down = false;
  // Ultra speed, which app.cpp turns on at two quick presses of the run key:
  // ULTRA_MUL times the running speed, on foot and in flight.
  bool ultra = false;
};

// One-shot things that happened during a tick. app.cpp turns these into
// sounds; game.cpp never touches the speaker.
//
// Widened from uint16_t once fourteen of its sixteen bits were spoken for. It
// is returned by value and stored nowhere, so the extra two bytes cost nothing
// and rationing bits was buying nothing.
enum Event : uint32_t {
  EV_MINE_STEP  = 1u << 0,
  EV_BLOCK_BROKE= 1u << 1,
  EV_PLACE      = 1u << 2,
  EV_NO_BLOCKS  = 1u << 3,
  EV_SWING      = 1u << 4,
  EV_MOB_HIT    = 1u << 5,
  EV_MOB_DIED   = 1u << 6,
  EV_HURT       = 1u << 7,
  EV_HISS       = 1u << 8,
  EV_EXPLODE    = 1u << 9,
  EV_DUSK       = 1u << 10,
  EV_DAWN       = 1u << 11,
  EV_DIED       = 1u << 12,
  EV_TELEGRAPH  = 1u << 13,   // a mob committed to a blow that has not landed yet
  // A mob made a noise for no reason. Minecraft's night is mostly this — the
  // moan that tells you something is out there before it is on top of you.
  EV_MOB_IDLE   = 1u << 20,
  // The arm is moving. Not a sound of its own — it is what keeps the pickaxe
  // animating through a swing that connects with nothing.
  EV_SWINGING   = 1u << 17,
  EV_WHIFF      = 1u << 14,   // the strike frame of a swing that found nothing
  EV_ARROW_FIRE = 1u << 15,
  EV_ARROW_HIT  = 1u << 16,
  // Aimed somewhere a block cannot go: off the map, inside a body, or — while
  // the world is still a heightmap — out in mid-air where nothing can hold it.
  EV_CANT_PLACE = 1u << 18,
  // The world has no run left to describe the hole a cut would leave, or the
  // block a build would need. A wall the player has honeycombed too finely.
  EV_NO_ROOM    = 1u << 19,
  // A tool spent its last point of durability and left the hand holding it.
  EV_TOOL_BROKE = 1u << 21,
  EV_DROP       = 1u << 22,   // something left the bar and is now on the floor
  EV_PICKUP     = 1u << 23,   // ...and something was walked over and taken back
  // Something on the floor put hearts back. Raised alongside EV_PICKUP, because
  // a heal IS a pickup -- whoever turns these into sound has to pick one, see
  // playEvents.
  EV_HEAL       = 1u << 24,
  EV_JUMP       = 1u << 25,   // feet left the ground
  EV_LAND       = 1u << 26,   // ...and found it again
  EV_PORTAL     = 1u << 27,   // walked into the shop portal
  EV_WORLD_GONE = 1u << 28,   // the world ender went off
  // A milestone was reached: takeMilestone() says which, for the toast.
  EV_MILESTONE  = 1u << 29,
  EV_EAT        = 1u << 30,   // food went down and hearts came back
  // A villager gave a quest or paid one out. The chat line says which.
  EV_QUEST      = 1u << 31,
};

// ---- milestones -------------------------------------------------------------
// Each is reached once a run. State::milestones holds the reached ones;
// State::milestoneFresh the ones no toast has shown yet (takeMilestone).
enum Milestone : uint8_t {
  ML_FIRST_WOOD,        // the first wood came off a tree
  ML_NIGHT_SURVIVED,    // the first dawn seen alive
  ML_MINED_100,         // a hundred blocks mined by hand or pickaxe
  ML_FIRST_QUEST,       // the first quest paid out
  ML_FIRST_BUY,         // the first thing bought in the shop
  ML_COUNT
};
const char* milestoneText(uint8_t m);

// ---- quests -------------------------------------------------------------------
enum QuestKind : uint8_t {
  QK_GATHER,    // have `need` of block `mat` on you when you come back; he takes them
  QK_MINE,      // mine `need` blocks after taking it
  QK_PLACE,     // place `need` blocks after taking it
  QK_DEFEAT,    // defeat `need` night monsters after taking it
  QK_SURVIVE,   // see `need` dawns alive after taking it
  // The mission list (content/missions.h, 2026-12-03):
  QK_GOTO,      // stand at a town place (world::TownPlace); pays on arrival
  QK_BRING,     // have `need` of item `mat` (any item id) when you come back
  QK_BUILD,     // place `need` blocks of `mat` (255: any), near a place if one is set
  QK_COUNT
};
constexpr int QUESTS_PER = 3;          // each villager's chain (random mode)
constexpr uint8_t QUEST_NONE = 255;
// Quest ids from here up are the written missions, in order: MISSION_Q0 + step.
// Below it, the random chain's ids (villager * QUESTS_PER + step).
constexpr uint8_t MISSION_Q0 = 100;
constexpr uint8_t BUILD_ANY = 255;     // QK_BUILD: any block counts
struct QuestInfo {
  uint8_t     kind;      // QuestKind
  uint8_t     mat;       // QK_GATHER: the block
  uint16_t    need;
  uint16_t    points;    // paid on turn-in
  uint8_t     item;      // reward: any item id, or ITEM_NONE
  uint8_t     itemN;
  uint8_t     offerLine; // the chat line that gives it
  const char* hud;       // short, for the HUD: "Gather wood"
};

// ---- effects ----------------------------------------------------------------

// A thing that happened *somewhere*. The event mask says what; this says where,
// how big, and what it was made of, which is everything a particle needs and
// none of which a bitmask can carry.
//
// Pushed by the simulation, drained by the renderer each frame. It lives here
// rather than in the renderer so game.cpp stays free of Arduino and the host
// tests can check that breaking a block emits exactly one burst at its centre.
enum SparkKind : uint8_t {
  SP_BREAK,    // a block came apart — mat says which
  SP_HIT,      // a blow landed on a mob
  SP_DEATH,    // a mob went down
  SP_BLAST,    // a creeper went off
  SP_ARROW,    // an arrow struck something
  SP_HEART,    // a heart was taken off the floor
  SP_TRAIL,    // a shop item's projectile or hook line; mat picks the look
  SP_COUNT
};

struct Spark {
  float   x, y, z;
  uint8_t kind;
  uint8_t mat;    // world::Block for SP_BREAK, so shards are the block's colour
  uint8_t mag;    // 0..255, how much of it
};

// Sixteen is more than a tick can plausibly produce. It is a ring the renderer
// empties every frame, and the frame may cover up to MAX_CATCHUP ticks, so it
// has to hold a few ticks' worth. Overflow is dropped rather than grown: a lost
// puff of dust is not worth a branch in the simulation.
constexpr int MAX_SPARKS = 16;

// ---- projectiles ------------------------------------------------------------

// A real projectile, not a hitscan. Seven cells is too far to take a heart off
// someone with nothing drawn in between: an arrow you can see coming and step
// out of is what turns a telegraph into a fight.
constexpr int   MAX_ARROWS  = 8;
constexpr float ARROW_SPEED = 9.0f;    // cells/second
constexpr int   ARROW_LIFE  = 3 * TICK_HZ;

// ---- the mod's blasts --------------------------------------------------------

// A blast waiting to go off: the second and later blasts of an item go off a
// few ticks apart, so they read as a chain rather than as one big crater.
constexpr int MAX_BLASTS = 24;
struct Blast {
  int16_t  x = 0, y = 0;
  uint8_t  r = 0;
  uint16_t delay = 0;
  bool     alive = false;
};

// Something thrown or fired by a shop item, on its way to a blast.
enum ShotKind : uint8_t { SH_TNT, SH_BEAM, SH_DYNAMITE, SH_METEOR };
// What SP_TRAIL's mat means: the colour family of the trail.
enum TrailLook : uint8_t { TR_FIRE, TR_BEAM, TR_HOOK, TR_HOLE,
                           TR_BUBBLE, TR_BALL, TR_SPARKLE };   // the v4 toys
constexpr int MAX_SHOTS = 16;
struct Shot {
  float    x = 0, y = 0, z = 0;
  float    vx = 0, vy = 0, vz = 0;
  uint16_t life = 0;
  uint8_t  kind = 0;
  uint8_t  r = 0;          // blast radius where it lands
  bool     alive = false;
};

struct Arrow {
  float   x, y, z;
  float   vx, vy, vz;
  uint16_t life;
  bool    alive;
};

// ---- dropped items ----------------------------------------------------------

// A thing on the floor. Thrown out of the bar by the drop key, or spilled by a
// mined block that had nowhere to go, and picked back up by walking over it.
//
// This is what makes the nine slots a real capacity rather than a display
// quirk. Before it, a material with no slot went into inv[] and simply stopped
// being mentioned -- held, uncountable and unplaceable, with nothing on screen
// to say so. Now the bar IS the inventory, and what will not fit lands at your
// feet where you can see it.
constexpr int MAX_DROPS = 16;

// A minute and a half. Long enough to go and empty a slot and come back, short
// enough that a morning's spillage is not still lying there at dusk.
constexpr int DROP_LIFE   = 90 * TICK_HZ;
// Ticks before a fresh drop can be collected. Without it the pickup test fires
// on the same tick the throw does and the item never leaves your hand.
constexpr int DROP_ARM    = 1 * TICK_HZ;
// Ticks between repeats while held, so about seven a second. The gap is
// actually this plus one -- the throw happens on the tick the timer reads zero
// and then the timer counts this many down -- which is worth knowing before
// retuning it, and not worth an off-by-one in the tap path to correct.
constexpr int DROP_PERIOD = 8;

constexpr float DROP_TOSS    = 3.6f;  // cells/second, thrown forward
constexpr float DROP_LOFT    = 2.4f;  // cells/second, thrown up
constexpr float DROP_GRAVITY = 26.0f; // cells/second/second

// ---- the jump ----------------------------------------------------------------
//
// One key, one arc, up and forward together: chording jump with the move key on
// a Cardputer is the thing this exists to avoid, so the forward carry is part
// of the jump rather than something the player has to add to it.
//
// JUMP_VEL is not a feel knob, and raising it breaks the world. The apex must
// stay BELOW ONE BLOCK, and the reason is arithmetic rather than taste:
// world::surfaceUnder() answers for a body at `fromZ` by looking as high as
// fromZ + STEP_UP, so fromZ 0 reaches a surface top of 1 and fromZ 1 reaches a
// top of 2. Everything airborne passes (int)floorf(footZ) as that fromZ. Let
// the apex reach 1.0 and floorf() returns 1 at the top of the arc, the +1 from
// the floor stacks with the +1 STEP_UP already allows, and the player steps off
// their own jump onto a two-high wall -- which world.h:"keeps a two-high wall
// unclimbable" says outright must not happen, and which is what stops walling
// yourself in from being solved by jumping out.
//
// At 6.8 the apex is 6.8*6.8/(2*26) = 0.89 of a block, floorf() never leaves
// the take-off level, and every surfaceUnder() and slide() call made during the
// arc sees precisely what walking sees. The jump grants no height a walk does
// not already grant. All of its value is the forward carry: 2*6.8/26 = 0.52s of
// airtime at 4.5 cells/s is about 2.3 cells, which clears a gap, a lava pit, or
// the edge you are trying to get off.
constexpr float JUMP_VEL     = 6.8f;  // cells/second, up -- see above before changing
constexpr float JUMP_FWD     = 4.5f;  // cells/second, along the facing direction
constexpr float AIR_CONTROL  = 0.35f; // how much of normal move input still steers
// Shift runs, on the ground and in flight alike. Ultra speed (Input::ultra) is
// ULTRA_MUL times the run. The run was 1.6 times the walk, now 2.1.
constexpr float RUN_MUL      = 2.1f;
constexpr float ULTRA_MUL    = 4.0f;
// The longest move the body makes in one test against the world, in cells. A
// faster move is made in several, so no speed carries it through a wall.
constexpr float MOVE_STEP    = 0.25f;
// Flight: the walk speed times FLY_SPEED along the view, FLY_CLIMB cells a
// second straight up or down on the jump and down keys, and the feet no higher
// than FLY_TOP: four times the old ceiling of 34, a little over the tallest
// build, so the world can be seen from well above it. Everything that tests a
// block at a height already answers "nothing" above the world's top, MAX_H.
// FLY_SPEED was 1.5 at the old walk of 3.1; the walk doubled and this halved,
// so flight is as fast as it was (4.65 cells a second).
constexpr float FLY_SPEED    = 0.75f;
constexpr float FLY_CLIMB    = 5.0f;
constexpr float FLY_TOP      = 136.0f;
// The building guns: their reach in cells, ticks between shots while the key is
// held (six a second), and how long the beam shows after each. The reach is a
// distance along the beam, four times the old 40, so the ground straight below
// is in reach from the flight ceiling. Across the ground the beam also stops at
// the edge of the 96-cell window a big world keeps loaded (raycast::pick), as
// nothing past it can be changed.
constexpr float GUN_REACH    = 160.0f;
constexpr int   GUN_TICKS    = TICK_HZ / 6;
constexpr int   BEAM_TICKS   = 6;
constexpr float DROP_REACH   = 1.10f; // how close you have to be to collect one
// Fastest a drop moves up or down in one tick. Below one cell, so the landing
// test, which looks only at the cell a step ends in, never skips a floor.
constexpr float DROP_VZ_MAX  = 0.9f;  // cells/tick

struct Drop {
  float    x, y, z;
  float    vx, vy, vz;
  uint16_t life;      // ticks left before it goes
  uint16_t dur;       // durability, when item is a tool
  uint8_t  item;      // a world::Block or a tool id -- the same byte a slot holds
  uint16_t count;     // always 1 for a tool; a whole stack for a spill
  uint8_t  arm;       // ticks until it can be picked up
  bool     alive;
  bool     rest;      // settled on a surface, no longer falling
};

struct Mob {
  float   x, y;
  // The surface it is standing on. Carried rather than derived from the terrain:
  // a cell can offer more than one place to stand, and a mob on a bridge deck
  // and a mob under it are in the same cell.
  uint8_t z;
  int16_t hp;
  uint8_t kind;
  uint16_t timer;    // attack cooldown, or the creeper's fuse
  uint16_t windup;   // ticks left in a committed blow, 0 when not swinging
  bool    alive;
  uint8_t burn;      // ticks until lava bites again, same rule as the player
  uint16_t idle;     // ticks since it last got meaningfully closer to the player
  float   bestDist;  // the closest it has ever managed to get
  bool    los;       // clear line to the player, refreshed on a stagger
  uint8_t flowHold;  // ticks left ignoring los and pathing on the grid instead
  uint8_t side;      // which way it circles at standoff; fixed at spawn
  uint8_t hitFlash;  // ticks left showing white, so a landed blow is visible
  // 1 when the player is looking at it with a clear line. Refreshed on the same
  // stagger as `los`, so the two can never disagree -- a mob the player can
  // plainly see but that the simulation believes is hidden would get the
  // forgiving treatment in the middle of the screen, which reads as the mob
  // being broken rather than as mercy.
  uint8_t seen;
  float   walk;      // distance travelled, for the walk cycle — see render/sprites.cpp
  uint16_t voice;    // ticks until it makes a noise of its own accord
  uint16_t press;    // ticks a creeper has spent close but unable to close

  // ---- what it thinks is going on (see updateMob) ---------------------------
  uint8_t  state;    // MobState. MS_HUNT is 0 deliberately -- see the enum.
  // Ticks since it last had eyes on the player. Counts UP, not down, so the
  // zero a freshly-constructed Mob carries reads as "seeing you right now" --
  // which is what every posed mob in the host tests wants, and is why none of
  // them had to learn this field exists.
  uint16_t attn;
  // The cell it is walking to: where the player was last seen while MS_ALERT,
  // a place of its own while MS_WANDER. Cells rather than floats -- the map is
  // 96x96, so a byte each is the whole address space at a quarter of the cost.
  uint8_t  memX, memY;
  // Ticks left in the current short intention: a hesitation, or one leg of a
  // wander. One field for two things that can never overlap, because they are
  // different states.
  uint8_t  repos;
  // Which way it is facing, as a pair of signed bytes at roughly unit length.
  // The renderer only ever takes a dot and a cross with this and both are
  // scale-free, so it never has to be a true unit vector -- which is what lets
  // it be two bytes instead of two floats. Zero means "has never moved", and
  // the renderer draws such a mob front-on.
  int8_t   hx, hy;
};

// The mob array is MAX_MOBS of these, and every byte of static RAM is a byte
// the frame tail (render/frame.cpp) cannot have. That makes this a number
// worth writing down rather than discovering in the frame rate.
//
// 56 bytes as it stands, so the array is 1344 -- it was 40 and 960 before mobs
// learned to have a state of mind. A little slack above that rather than a
// tripwire pinned to the exact figure, because padding is the compiler's to
// choose and the host and the device need not agree on it; the point is to
// catch a careless doubling, not to fail on a rearranged field.
static_assert(sizeof(Mob) <= 64, "Mob grew past its RAM budget");

// ---- the village ----------------------------------------------------------------
//
// A run starts in the village yard. The villagers wander it and say a line in
// the chat when the player comes close. They are not mobs: nothing fights
// them, they cannot be hurt, and they step aside rather than ever touch the
// player, which is his rule for everything in the mod.
constexpr int VILLAGERS = 4;
constexpr int CHAT_LINES = 3;                     // lines the chat box holds
constexpr int CHAT_SHOW = 7 * TICK_HZ;            // how long a line stays up
constexpr int CHAT_GAP = 3 * TICK_HZ;             // between any two lines
constexpr int CHAT_QUIET = 10 * TICK_HZ;          // before one villager speaks again
constexpr int GREET_AT = TICK_HZ;                 // the welcome, a second in
constexpr float CHAT_NEAR = 3.5f;                 // cells: close enough to talk
constexpr float VILLAGER_SPEED = 0.8f;            // cells a second, a stroll
constexpr float VILLAGER_LEASH = 5.0f;            // cells from the yard centre
constexpr float VILLAGER_R = 0.28f;
// Characters in a line. "NAME: " in front of it and the whole thing still fits
// the 240-pixel view in the 6-pixel font, with a margin each side.
constexpr int CHAT_MAX = 32;

// ---- v4 toys (game_juice.inl) -------------------------------------------------

constexpr int JUICE_N = 6;                       // SI_JUICE_SPEED..SI_JUICE_BOUNCY
constexpr uint16_t JUICE_TICKS = 30 * TICK_HZ;   // one drink lasts half a minute
constexpr int BOUNCY_N = 16;                     // bouncy blocks at once
constexpr int TOY_N = 8;                         // bubbles and balls in flight
constexpr int WAY_N = 8;                         // waystones in the world
constexpr int HAT_N = 6;                         // none, then five hats
enum ToyKind : uint8_t { TOY_BUBBLE, TOY_BALL };
enum CompassTarget : uint8_t { CT_HOME, CT_MARK, CT_BED, CT_PORTAL, CT_COUNT };
enum GunMode : uint8_t { GM_SINGLE, GM_LINE, GM_WALL, GM_COUNT };

struct Bouncy { int16_t x = 0, y = 0; uint8_t z = 0; bool on = false; };
struct Toy {
  float    x = 0, y = 0, z = 0, vx = 0, vy = 0, vz = 0;
  uint16_t life = 0;           // ticks left; 0 is gone
  uint8_t  kind = 0;           // ToyKind
  uint8_t  bounces = 0;
};
struct Waystone { int16_t x = 0, y = 0; uint8_t z = 0; bool on = false, lit = false; };

struct Villager {
  float    x, y;
  float    walk;       // distance walked, for the stride, as Mob::walk
  float    tx, ty;     // where this leg is going
  uint16_t leg;        // ticks left in this leg, walking or standing
  uint16_t quiet;      // ticks before it may speak again
  uint16_t talk;       // ticks left showing its bubble
  uint8_t  z;          // the surface it stands on
  uint8_t  name;       // index into the names, and its line of the chat
  int8_t   hx, hy;     // facing, as Mob's
  bool     alive;
  bool     walking;    // this leg moves; otherwise it stands
  uint8_t  topic;      // the next of his own topic lines, said in order
  uint8_t  look;       // VillagerLook: which art he wears
};
enum VillagerLook : uint8_t { LOOK_FARMER = 0, LOOK_COMPANY, LOOK_CEO };

struct ChatLine {
  uint8_t  who;        // a villager's name index, or WHO_GAME
  uint8_t  line;       // index into the lines
  uint16_t ticks;      // left on screen; 0 is an empty line
};

// A chat line from the game itself (the bed saying why it will not do), not
// from a villager. villagerName(WHO_GAME) is "Game".
constexpr uint8_t WHO_GAME = 254;
// Every line with its "NAME: " prefix fits in this many characters, so the
// chat clears the points at the top right.
constexpr int CHAT_COLS = 26;
// The greeter's intro: this many lines, in order, before anyone else talks.
constexpr int INTRO_LINES = 3;
// How near a villager has to be to warn you about the dark.
constexpr float WARN_NEAR = 8.0f;

const char* villagerName(uint8_t who);
const char* chatText(uint8_t line);
int chatLineCount();

struct State {
  raycast::Camera cam;
  float    angle = 0.0f;

  // Ten hearts, Minecraft's number. The bar is fixed, and a fixed bar of six
  // against mobs that hit for up to four is two mistakes from over.
  int16_t  hp = 10, maxHp = 10;
  uint16_t inv[world::B_ITEMS] = {0};   // how much of each material is held

  // What is in each hotbar slot: a tool id, SLOT_EMPTY, or a world::Block.
  //
  // For materials the counts live in inv[], and the two are the same fact:
  // inv[m] is non-zero exactly when m has a slot. The bar is a real capacity,
  // so a material with nowhere to go is spilled on the floor as a Drop rather
  // than swallowed into a count with nothing on the bar to show it. For a tool
  // the slot IS the tool, which is why crafting one needs a free slot.
  uint8_t  slot[SLOT_N];
  uint8_t  sel = 0;                     // which slot is selected, 0..SLOT_N-1

  // Durability left, per slot. Parallel to slot[] rather than a field on an
  // item struct, because a slot is one byte everywhere else in the program and
  // widening it would touch the hotbar, the renderer and every block test.
  // Meaningless -- and not read -- where slot[i] is not a tool.
  uint16_t dur[SLOT_N] = {0};

  // The 2x2 crafting grid and its cursor. Held in the simulation rather than
  // in the craft screen so the host tests can lay out a recipe and commit it
  // without a renderer, which is where every crafting test below lives.
  //
  // Filled with CELL_EMPTY by begin(), not by the initialiser above: CELL_EMPTY
  // is 255 and a zeroed grid would read as four cells of grass.
  uint8_t  grid[GRID_N];
  uint8_t  gridSel = 0;

  uint16_t burn = 0;                    // ticks until lava bites again
  uint16_t night = 1;

  uint8_t  phase = PH_DAY;
  uint32_t phaseTick = 0;

  Mob      mobs[MAX_MOBS];
  uint16_t sealedTicks = 0;    // how long no mob has been able to path to you
  uint16_t spawnTimer = 0;
  // Consecutive spawn attempts that found nowhere to put a mob. See the clock
  // in tick() for why the spawner has to be able to say "nowhere" out loud.
  uint8_t  spawnFails = 0;
  uint16_t swingCooldown = 0;
  uint16_t hurtFlash = 0;      // ticks of red vignette left

  // Ticks of lingering noise. Mining, building and swinging are loud, and a mob
  // within earshot of a loud player has a reason to come and look. Kept as a
  // decaying count rather than read off the tick's event mask because the mob
  // loop runs before the player acts and cannot see this tick's events at all.
  uint8_t  noise = 0;

  // Ticks of immunity to mob damage. Not to lava: standing in lava is a choice
  // the player keeps making every tick, and the burn timer already paces it.
  // Without this a crowd chain-stuns you with no answer, because nothing else
  // in the game limits how often two mobs can land blows on the same frame.
  uint16_t iframes = 0;

  // Camera kick, decaying. Applied to a copy of the camera when drawing, never
  // to the camera itself — shaking the real one would drag the aim ray with it
  // and make the run unreproducible on the host.
  uint8_t  shake = 0;

  Arrow    arrows[MAX_ARROWS];
  Drop     drops[MAX_DROPS];
  // Ticks until the drop key may fire again. Zero while the key is up, so the
  // next tap is instant and only a held key pays the repeat interval.
  uint8_t  dropTimer = 0;
  Spark    sparks[MAX_SPARKS];
  uint8_t  sparkN = 0;         // reset by whoever drains it, once a frame
  uint8_t  toolPhase = 0;      // frame of the pickaxe swing, 0 = at rest

  // What the crosshair is on this tick, for the HUD.
  bool     aimValid = false;
  bool     aimOnTop = false;   // came down on a column top rather than its side
  int16_t  aimX = 0, aimY = 0, aimZ = 0;
  // The outward normal of the face being pointed at. A block built against
  // that face goes at aim + this, which is the whole of Minecraft's placement
  // rule and the reason the hit has to carry a face at all.
  int8_t   aimNX = 0, aimNY = 0, aimNZ = 0;
  uint8_t  aimDamage = 0;

  // The surface the player is standing on. Not derivable from the cell any
  // more: a cell can offer several, and which one you are on depends on which
  // one you walked in at. This is what makes a floor you built somewhere you
  // can stand rather than scenery.
  uint8_t  feetZ = 0;

  // ---- the jump ----
  //
  // feetZ above is a whole block and is reassigned from the world every tick,
  // which is exactly what a body in mid-air must not have done to it. footZ is
  // the same height as a continuous value, and `airborne` is what gates that
  // reassignment. On the ground the two agree and none of this runs.
  float    footZ = 0.0f;
  // Cells per TICK, not per second -- the same units DROP integrates in.
  float    jumpVel = 0.0f;
  bool     airborne = false;
  // Fixed at take-off from the facing direction, and not re-read afterwards.
  // This is what makes one key mean "up and forward": the arc carries the
  // player whether or not they are also holding the move key, which on a
  // Cardputer they very often cannot be.
  float    airDX = 0.0f, airDY = 0.0f;
  // Rising-edge latch for Input::jump. See the comment on that field: the edge
  // cannot live in Input, so it lives here.
  bool     jumpHeld = false;
  // Flight: no gravity, jump rises and down sinks. airborne stays true while it
  // is on; turning it off leaves the body to fall. flyHeld latches Input::fly.
  bool     flying = false;
  bool     flyHeld = false;

  // Eye height, eased toward the ground the body is standing on rather than
  // snapped to it. The snap was a teleport: step up one block and the whole
  // view jumped a full world unit in a single frame, which reads as a glitch
  // rather than as a step. Easing it is what turns walking up a block into a
  // hop you can feel.
  float    eyeZ = 0.0f;
  float    eyeVel = 0.0f;

  // Where the view is pointed, as a horizon row. Kept here rather than only in
  // the camera because it is fractional while it drifts, and the camera's copy
  // is a whole pixel.
  float    pitch = (float)raycast::HORIZON;

  bool     dead = false;

  // What the sounds this tick were ABOUT. An event is a bit and a bit cannot
  // carry a subject, so the three cues that need one — which material is being
  // dug, which mob was hit, which mob spoke — leave it here. Written by tick(),
  // read by whoever turns events into sound, and meaningless without the
  // matching event bit.
  uint8_t  sfxDigMat = 0;      // with EV_MINE_STEP / EV_BLOCK_BROKE / EV_PLACE
  uint8_t  sfxHitKind = 0;     // with EV_MOB_HIT
  uint8_t  sfxDiedKind = 0;    // with EV_MOB_DIED
  uint8_t  sfxIdleKind = 0;    // with EV_MOB_IDLE

  uint32_t rng = 1;            // in-state, so a run is reproducible on the host

  // ---- the points mod ----
  //
  // Points: one for every block that leaves the world by the player's hand or
  // by anything he owns. Spent in the shop. The seed is kept so the restart
  // after the world is gone can rebuild the same world.
  uint32_t points = 0;
  uint32_t seed = 0;
  bool     owned[SI_COUNT] = {false};
  // Frames hung this run, counting ones since taken down: the next frame
  // shows picture frameSeq modulo however many the page holds.
  uint16_t frameSeq = 0;

  // The portal the shop spawner places. Armed again only once the player has
  // stepped out of its cell, so coming back from the shop does not walk
  // straight back in.
  bool     portalOn = false, portalArmed = false;
  int16_t  portalX = 0, portalY = 0;
  uint8_t  portalZ = 0;

  // The secret shop room (game_shop.inl). inShop: standing in it now.
  // back*: where the pad sends him, the place he came in from, and the way he
  // was facing then. lastOut*: his last spot outside the room's footprint,
  // which is the way back for someone who dug in. padArmed works like
  // portalArmed: the pad fires only after he has stepped off it.
  bool     inShop = false, padArmed = false;
  float    backX = 0.0f, backY = 0.0f, backAngle = 0.0f;
  uint8_t  backZ = 0;
  float    lastOutX = 0.0f, lastOutY = 0.0f, lastOutAngle = 0.0f;
  uint8_t  lastOutZ = 0;
  int8_t   standAim = -1;   // the stand under the crosshair, -1 for none
  // A press at a stand: 1 bought (or taken back), 2 refused. The app plays
  // the sound and clears it; every Event bit is already spoken for.
  uint8_t  buyFx = 0;

  // The rod pickaxe's hook, between the first tap and the second.
  bool     hooked = false;
  int16_t  hookX = 0, hookY = 0, hookZ = 0;

  uint16_t useCool = 0;        // ticks until a thrown item may go again
  bool     actHeld = false;    // press edges for the tap items
  bool     buildHeld = false;
  uint16_t stormTicks = 0;     // meteor storm still falling
  uint16_t holeTicks = 0;      // black hole still eating
  int16_t  holeX = 0, holeY = 0;
  Blast    blasts[MAX_BLASTS];
  Shot     shots[MAX_SHOTS];

  // Every block gone. The player stands on the bedrock course, drawn as a
  // flat grid, and the app shows the sign with the restart button.
  bool     worldGone = false;

  // The village: who is in it, and what they have said. chat[] is oldest
  // first and slides up as a line is added.
  Villager villagers[VILLAGERS];
  ChatLine chat[CHAT_LINES];
  uint16_t chatGap = 0;        // ticks before anyone may speak again
  uint16_t greetIn = 0;        // ticks until the next intro line
  int16_t  vilX = -1, vilY = -1;   // the yard centre; -1 when there is none
  uint32_t vrng = 1;           // the villagers' own dice, apart from the mobs'
  uint8_t  introStep = 0;      // intro lines said so far, 0..INTRO_LINES
  uint16_t warnedDusk = 0;     // the night number the dusk warning was for
  uint16_t warnedNight = 0;    // ...and the in-the-dark warning
  uint16_t hurtWarnCool = 0;   // ticks before "eat to heal" again

  // ---- quests (see questText) ----
  uint8_t  quest = QUEST_NONE; // the quest being done, or QUEST_NONE
  uint8_t  questGiver = 0;     // the villager who gave it
  uint16_t questHave = 0;      // progress, refreshed every tick
  uint16_t questNeed = 0;      // ...out of this
  uint32_t questBase = 0;      // the counter's value when it was taken
  uint8_t  questStep[VILLAGERS] = {0};   // next quest in each villager's chain
  uint16_t questsDone = 0;
  // The written mission list (the default) or the random chains above.
  bool     randomJobs = false;
  uint8_t  missionStep = 0;    // next mission, 0..missionCount()
  uint16_t missionTally = 0;   // QK_BUILD blocks counted, QK_GOTO 1 once there
  int16_t  goalX = -1, goalY = -1;   // QK_GOTO and QK_BUILD's place, resolved on offer
  uint8_t  goalZ = 0;

  // ---- counters: what the quests and milestones read ----
  uint32_t blocksMined = 0;    // by hand, pickaxe or shop pickaxe, not blasts
  uint32_t blocksPlaced = 0;
  uint32_t mobsDefeated = 0;   // night monsters put down by him or his items
  uint32_t nightsSurvived = 0; // dawns seen alive, slept through included

  // ---- goods, milestones, the bed ----
  uint16_t goods[GD_COUNT] = {0};   // count per good; see GOOD_BASE
  uint8_t  milestones = 0;     // bit per Milestone reached this run
  uint8_t  milestoneFresh = 0; // ...and not yet shown (takeMilestone)
  bool     milestoneEv = false;// raise EV_MILESTONE on the next tick
  uint32_t lootRng = 1;        // apples' own dice, so the mobs' stay as they were
  bool     hasBed = false;     // a bed set the respawn point
  float    bedX = 0.0f, bedY = 0.0f;

  // ---- the building guns ----
  uint8_t  gunMat = 1;         // what the creation gun places (a world::Block)
  uint8_t  gunCool = 0;        // ticks until the held gun fires again
  uint8_t  beamTicks = 0;      // the last shot's beam, drawn while non-zero
  uint8_t  beamKind = 0;       // SI_CREATOR or SI_ERASER
  float    beamX = 0.0f, beamY = 0.0f, beamZ = 0.0f;   // where it landed

  // ---- the console ----
  bool     god = false;        // no damage of any kind while set

  // ---- big worlds (world sizes above Small) ----
  // The bed in world cells, so it survives the window moving away from it.
  float    bedWX = 0.0f, bedWY = 0.0f;
  bool     editsWarned = false;   // the "too many edits" toast was shown
  uint8_t  kingdom = 0;           // the climate kingdom he stands in (world::Kingdom)

  // ---- keepwalk: the console's "keepwalk" walks him on by itself ----
  bool     keepWalk = false;
  uint8_t  kwTurns = 0;       // quarter turns away from the base heading
  uint8_t  kwStall = 0;       // ticks it has pushed and not got anywhere
  float    kwBase = 0.0f;     // the heading it was started on
  uint32_t kwTicks = 0;       // ticks since it started
  uint32_t kwCells = 0;       // whole cells walked since it started
  float    kwDist = 0.0f;     // ...and the part of the next one
  float    kwDX = 0.0f, kwDY = 0.0f;   // signed world travel since the start
  float    kwLastX = 0.0f, kwLastY = 0.0f;
  uint16_t kwLaps = 0;        // times the start came round on a wrapping world
  // ---- v4 toys (game_juice.inl) ----
  uint16_t juiceT[JUICE_N] = {0};   // ticks left per juice, SI_JUICE_SPEED..
  float    eyeExtra = 0.0f;    // Big and Tiny: added to the eye height
  float    bodyR = 0.26f;      // the player's radius now (PLAYER_RADIUS at rest)
  Bouncy   bouncy[BOUNCY_N];   // blocks poured with Bouncy juice
  uint8_t  bouncyNext = 0;     // the slot the next pour takes when full
  Toy      toys[TOY_N];        // bubbles and balls in flight
  bool     grappling = false;  // the plunger is pulling
  float    gX = 0.0f, gY = 0.0f, gZ = 0.0f;   // ...toward here (feet)
  uint16_t gTicks = 0;         // ...for at most this long
  uint8_t  gStuck = 0;         // ...ticks it has not moved
  Waystone ways[WAY_N];
  uint8_t  compassTarget = 0;  // a CompassTarget, for the map compass
  bool     markOn = false;     // a picked place to point at
  int16_t  markX = 0, markY = 0;
  uint8_t  hat = 0;            // the hat worn, 0 for none (see HAT_N)
  bool     petOut = false;     // the pet rock is out and following
  float    petX = 0.0f, petY = 0.0f, petZ = 0.0f, petWalk = 0.0f;
  uint8_t  gunMode = 0;        // creation gun: GM_SINGLE, GM_LINE, GM_WALL
};

// ---- the mounts (game_ride.inl): the saddled chicken and the boat ----
enum RideKind : uint8_t { RIDE_NONE, RIDE_CHICKEN, RIDE_BOAT };
enum RideSnd : uint8_t { RS_NEIGH = 1, RS_FLAP = 2, RS_SPLASH = 4 };
constexpr int FLAP_PERIOD = TICK_HZ / 2;          // one wing beat
constexpr int FLAP_GOOD   = FLAP_PERIOD * 2 / 5;  // ...and the part of it that lifts
struct Ride {
  uint8_t  on = RIDE_NONE;
  bool     placed = false;
  bool     chOut = false;      // the chicken stands in the world
  float    chX = 0.0f, chY = 0.0f, chZ = 0.0f;
  bool     boatOut = false;    // the boat lies where it was left
  float    boatX = 0.0f, boatY = 0.0f, boatZ = 0.0f;
  float    lastWX = 0.0f, lastWY = 0.0f, lastWZ = 0.0f;   // the boat's last water
  uint16_t flap = 0;           // where in the wing beat, 0..FLAP_PERIOD-1
  uint8_t  good = 0;           // ticks left showing a flap that lifted
  uint16_t hint = 0;           // ticks left showing how to get off
  bool     keyHeld = false;
  uint8_t  snd = 0;            // RideSnd bits for the app to play and clear
  bool     cloud = false;      // he has reached the cloud kingdom: the app takes it
};
Ride& ride();

// Keepwalk: on, off, and what the HUD line says ("Walk 1:05  312 cells  lap 1").
void keepWalkStart(State& s);
void keepWalkStop(State& s);
void keepWalkLine(const State& s, char* out, int n);

// Fresh run: generates the world, places the player, resets every counter.
// progress, when given, is handed to world::generate for a loading screen.
void begin(State& s, uint32_t seed, world::GenProgress progress = nullptr,
           void* ctx = nullptr);

// Advances one 1/TICK_HZ step. Returns an OR of Event bits.
uint32_t tick(State& s, const Input& in);

// Moves the selection along the bar, wrapping. Skips nothing: an empty slot is
// still selectable, because an empty hand is a thing you can choose to hold.
// With the creation gun in hand it steps the gun's block instead.
void stepHeld(State& s, int delta);

// Selects a slot outright, the way a number key does. Out-of-range is ignored.
void selectSlot(State& s, int index);

// What is in the selected slot: a tool id, SLOT_EMPTY, or a world::Block.
uint8_t heldItem(const State& s);
bool    heldIsTool(const State& s);


// The material the player would place right now, and how many are left. The
// material is world::B_ITEMS when the selection is not a block at all.
uint8_t heldBlock(const State& s);
uint16_t heldCount(const State& s);

// Throws one of whatever is selected onto the floor in front of the player.
// A tool goes whole, carrying its remaining durability with it. False when
// there is nothing in the hand or nowhere to put it.
bool dropOne(State& s);

// True if the bar could accept this material: either it already has a slot, or
// there is a free one for it to claim. What makes "full" mean something.
bool canAccept(const State& s, uint8_t mat);

// How many items are lying on the floor right now.
int dropsAlive(const State& s);

// Everything placeable, added up — for the HUD and the score.
uint32_t totalBlocks(const State& s);

// True if the inventory holds every cell of the recipe, and -- for a recipe
// whose result is a tool -- there is a free slot to put it in. A tool has no
// count in inv[], so unlike a material it cannot wait for a slot to free.
bool canCraft(const State& s, uint8_t recipe);

// True if the inventory covers what is actually laid out in the grid. Separate
// from canCraft because the grid can spell a recipe the player cannot pay for:
// every cell cycles through held materials independently, so one plank will
// happily fill three cells.
bool canAffordGrid(const State& s);

// Crafts whatever the grid currently spells, clearing it. False, and nothing
// spent, if the grid matches nothing or the player cannot afford it.
bool craftGrid(State& s);

// Lays a recipe's cells into the grid. False if unaffordable; the grid is left
// as it was rather than half-filled.
bool fillGrid(State& s, uint8_t recipe);

// Moves the grid cursor, wrapping, and cycles one cell through the materials
// currently held (and empty). The two things the craft card's keys do.
void gridMove(State& s, int dx, int dy);
void gridCycle(State& s, int delta);

// True while the cursor is on one of the four cells, rather than on the result
// slot or the book row. What ENTER means depends on it.
inline bool gridOnCell(const State& s) { return s.gridSel < GRID_N; }

// Puts the material in hotbar slot `slot` (1..SLOT_N) straight into the focused
// cell. Cycling a cell through everything you are carrying is fine for two
// materials and tedious for eight, and a shaped recipe is several cells of it;
// the number row already picks a hotbar slot everywhere else in the game, so
// this is the same gesture rather than a new one. False if the cursor is not on
// a cell, the slot is empty, or the slot holds a tool -- tools are not
// ingredients.
bool gridSetFromSlot(State& s, uint8_t slot);

// Consumes the inputs and grants the output. No-op if unaffordable.
bool craft(State& s, uint8_t recipe);

// 0 at dawn, 1 at dusk — drives the sky/fog lerp in render/shade.cpp.
float daylight(const State& s);

uint32_t score(const State& s);

// ---- the mod's shop ------------------------------------------------------------

const SpecialInfo& specialInfo(uint8_t kind);

// The shop sells everything but the spawner, in price order. Two shelves.
constexpr int SHOP_FIRST = SI_SOLD_END - SI_XL_PICK;   // the first shelf, 9
constexpr int SHOP_N = SHOP_FIRST + (SI_COUNT - SI_JUICE_SPEED);
inline uint8_t shopKind(int i) {
  return (uint8_t)(i < SHOP_FIRST ? SI_XL_PICK + i : SI_JUICE_SPEED + (i - SHOP_FIRST));
}

enum BuyResult : uint8_t {
  BUY_OK,        // paid for and on the bar
  BUY_TAKEN,     // owned already and off the bar: put back, free
  BUY_ON_BAR,    // owned and already on the bar
  BUY_POOR,      // not enough points
  BUY_NOT_SOLD,
};
// What buy() would answer, without doing it. For the shop's header.
BuyResult buyCheck(const State& s, uint8_t kind);
// Pays and puts the item on the bar. A full bar spills a block stack onto the
// floor to make room, then a plain tool, then swaps out a shop item (still
// owned, the shop gives it back free): a full bar never stops a purchase.
BuyResult buy(State& s, uint8_t kind);
// True when a shop item is on the bar.
bool onBar(const State& s, uint8_t kind);
// The picture frame onto the bar, if it is not there already. The page calls
// this once pictures are picked, and again at the start of every run while it
// holds any. Takes a slot the way buy() does.
void grantFrame(State& s);

// ---- quests -------------------------------------------------------------------

// q = villager * QUESTS_PER + step, or MISSION_Q0 + mission. Out of range
// answers quest 0.
const QuestInfo& questInfo(uint8_t q);
int questCount();          // the random chains' quests
int missionCount();        // the written missions
uint8_t missionGiver(int m);   // villager index who gives mission m
// The job mode for runs started from now on: false (the default) plays the
// written missions in order, true the old random chains. A world option.
void setRandomJobs(bool on);
bool randomJobsDefault();
inline bool questActive(const State& s) { return s.quest != QUEST_NONE; }
// True when the active quest is ready to hand in to its giver.
bool questComplete(const State& s);
// Short HUD text for the active quest ("Gather wood"), "" when there is none.
// The HUD adds s.questHave / s.questNeed and villagerName(s.questGiver).
// refreshQuest recounts questHave and questNeed from the inventory now (the
// tick does it every tick; the console calls it after changing things).
void refreshQuest(State& s);
const char* questText(const State& s);

// ---- goods and the HUD ----------------------------------------------------------

// How many of an item the player carries: a material's or a good's count, 1
// for a tool or a shop item on the bar, 0 otherwise.
uint16_t itemCount(const State& s, uint8_t item);
// True while a compass is carried: the HUD may then point home.
// The map compass from the shop counts too, and picks what it points at.
inline bool hasCompass(const State& s) {
  return s.goods[GD_COMPASS] > 0 || onBar(s, SI_MAP_COMPASS);
}
// What the compass points at now: a CompassTarget name ("Home", "Mark"...).
const char* compassTargetName(const State& s);
// The place the compass points at, in cells (the village yard by default).
void compassPoint(const State& s, float& x, float& y);

// ---- v4 toys (game_juice.inl) ---------------------------------------------------

// Ticks left on one juice (kind SI_JUICE_SPEED..SI_JUICE_TINY), 0 when off.
inline uint16_t juiceLeft(const State& s, uint8_t kind) {
  return isJuice(kind) ? s.juiceT[kind - SI_JUICE_SPEED] : 0;
}
// A hat's name for the HUD, "" for none.
const char* hatName(uint8_t hat);
// How many hats are unlocked: one to start, one more per milestone, up to 5.
int hatsUnlocked(const State& s);
// True when (x, y, z) is a block poured with Bouncy juice.
bool isBouncy(const State& s, int x, int y, int z);
// Name of a creation gun mode ("Line"...).
const char* gunModeName(uint8_t mode);
// Bearing to the village yard (or to the start, with no village) relative to
// where the player faces, in radians in (-pi, pi]. Positive is to the RIGHT:
// turning right (Input::right) raises State::angle, and a positive bearing is
// closed by turning right. Worked example: player at (10, 10) facing +x
// (angle 0), village at (10, 20): atan2(10, 0) - 0 = +pi/2, a quarter turn
// right, and facing angle pi/2 is (cos, sin) = (0, 1), toward +y. Correct.
float homeBearing(const State& s);
// Flat distance to the same place, in cells.
float homeDistance(const State& s);

// The lowest milestone not yet shown, cleared as it is taken; -1 if none.
int takeMilestone(State& s);

// After death: wake at the bed with full hearts, the night over. False, and
// nothing changed, when no bed was slept in this run or the player is alive.
bool respawn(State& s);

// ---- runtime tunables, for the mod console ------------------------------------

struct TuneInfo {
  const char* name;    // one lowercase word; findTune ignores case
  float*      value;
  float       min, max;
  const char* help;
};
int tuneCount();
const TuneInfo& tuneInfo(int i);              // out of range answers entry 0
TuneInfo* findTune(const char* name);         // nullptr when there is none
// Sets one, clamped to its range. False for an unknown name or a NaN.
bool setTune(const char* name, float v);
// Every tunable back to its default (today's constants).
void tuneReset();
// The day and night lengths in ticks, as the tunables set them now.
uint32_t dayTicks();
uint32_t nightTicks();

// ---- console commands: each safe for any input ------------------------------------

// Gives n of any item: a block, a tool, a shop item, a good. Returns how many
// went on the bar (tools need a free slot each; a shop item is one).
int giveItem(State& s, uint8_t item, int n);
// phase PH_DAY or PH_NIGHT, frac 0..1 of the way through it. Turning it to day
// sends the mobs off as dawn does, without counting a night survived.
void setTimeOfDay(State& s, int phase, float frac);
// Moves the player to the nearest open cell to (x, y), clamped inside the
// border. False, and nothing moved, for a NaN or no open cell nearby.
bool teleport(State& s, float x, float y);
// The same in world cells, for a big world, whose window is moved there first
// (on Small it is teleport). False as teleport.
bool teleportWorld(State& s, float wx, float wy);
// Up to n mobs of a kind on open dark-or-light ground 6 to 12 cells away.
// Returns how many came; never past MAX_MOBS.
int spawnMob(State& s, uint8_t kind, int n);
// Every mob and arrow gone. Returns how many mobs.
int killMobs(State& s);
// Hearts full and the burn put out. Does nothing for the dead.
void healFull(State& s);
void setGodMode(State& s, bool on);
void setPoints(State& s, uint32_t n);
// A fresh run on this seed: everything but the tunables starts over. The
// console newworld uses it and keeps the tunables, for modding; the app's own
// new runs (Play, Try again, New world, RESTART) call tuneReset first.
void newRun(State& s, uint32_t seed, world::GenProgress progress = nullptr,
            void* ctx = nullptr);

}  // namespace game
