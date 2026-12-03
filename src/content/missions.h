// =============================================================================
//  content/missions.h — the written mission list (v4, 2026-12-03)
//
//  One list, played in order, replaces the random quest chains (those stay as
//  a world option, off by default: game::setRandomJobs). The seed still shapes
//  the land; the missions are the same in every world.
//
//  Included by game_life.inl only (inside namespace game), after its ChatId enum: the offer lines are
//  chat lines like every other thing a villager says.
//
//  Givers are villager indices: in the city 0 Ken, 1 Yumi, 2 Taro, 3 the CEO;
//  in a plain village the same slots are Bram, Ola, Pip and Wren.
//
//  Deferred from the DESIGN-v4 draft of 18, each waiting on a feature not
//  built yet: the briefcase to the village outside the city (bigger worlds),
//  plant and water 4 crops (crops), dig to the secret shop room (the room),
//  buy the first juice (juice), light a waystone (waystones), walk round the
//  globe (the globe). Twelve are here; the cake at the party is apples, the
//  one food a player can always find (leaves).
// =============================================================================
#pragma once

// No namespace here: it is included inside game_life.inl, inside namespace game.

// Where a QK_GOTO counts as arrived, against the place's z.
enum MissionZ : uint8_t {
  MZ_ANY = 0,     // anywhere in the column
  MZ_ABOVE,       // feet at or above it: a roof
  MZ_BELOW,       // feet at most one above it: dug down to it
};

struct Mission {
  QuestInfo q;      // kind, mat (QK_BRING: item id; QK_BUILD: block or BUILD_ANY),
                    // need, points, reward, offer line, HUD text
  uint8_t   giver;  // villager index
  uint8_t   place;  // world::TownPlace for GOTO and BUILD, PL_NONE for none
  uint8_t   zMode;  // MissionZ, for GOTO
  uint8_t   reach;  // cells (square) round the place that count
};

static const Mission kMission[] = {
  // ---- Act 1: the new hire ----
  { { QK_GATHER, world::B_WOOD,    8, 10, ITEM_BREAD,                 2, CL_M_WOOD8,   "Gather wood"    }, 0, world::PL_NONE,       MZ_ANY,   0 },
  { { QK_BUILD,  world::B_PLANK,   4, 20, ITEM_COMPASS,               1, CL_M_DESK,    "Build a desk"   }, 1, world::PL_NONE,       MZ_ANY,   0 },
  { { QK_BUILD,  world::B_TORCH,   4, 20, ITEM_BREAD,                 1, CL_M_LIGHT,   "Light the yard" }, 2, world::PL_YARD,       MZ_ANY,   9 },
  { { QK_GATHER, world::B_STONE,   6, 20, toolId(TK_PICK, TT_STONE),  1, CL_M_STONE6,  "Gather stone"   }, 0, world::PL_NONE,       MZ_ANY,   0 },
  { { QK_SURVIVE, 0,               1, 40, ITEM_BED,                   1, CL_Q_NIGHT,   "Survive a night"}, 1, world::PL_NONE,       MZ_ANY,   0 },
  { { QK_GOTO,   0,                1, 40, world::B_TORCH,             4, CL_M_GLYPH,   "Find the glyph" }, 2, world::PL_GLYPH,      MZ_BELOW, 0 },
  // ---- Act 2: the quota ----
  { { QK_BRING,  world::B_IRON,    3, 60, toolId(TK_SWORD, TT_IRON),  1, CL_Q_IRON3,   "Bring iron"     }, 3, world::PL_NONE,       MZ_ANY,   0 },
  { { QK_BUILD,  BUILD_ANY,       10, 30, ITEM_BREAD,                 2, CL_M_RAIL,    "Fix the rail"   }, 0, world::PL_STATION,    MZ_ANY,   3 },
  { { QK_DEFEAT, 0,                3, 40, ITEM_BREAD,                 2, CL_M_DEFEAT3, "Defeat monsters"}, 1, world::PL_NONE,       MZ_ANY,   0 },
  { { QK_GOTO,   0,                1, 50, world::B_DIAMOND,           1, CL_M_ROOF,    "Reach the roof" }, 3, world::PL_TOWER_ROOF, MZ_ABOVE, 2 },
  // ---- Act 3: the far tower and the party ----
  { { QK_GOTO,   0,                1, 60, ITEM_BREAD,                 3, CL_M_FAR,     "Far tower"      }, 2, world::PL_FAR_TOWER,  MZ_ANY,   3 },
  { { QK_BRING,  ITEM_APPLE,       4,100, world::B_DIAMOND,           3, CL_M_PARTY,   "Party apples"   }, 3, world::PL_NONE,       MZ_ANY,   0 },
};
constexpr int MISSION_N = (int)(sizeof(kMission) / sizeof(kMission[0]));
static_assert(MISSION_Q0 + MISSION_N < QUEST_NONE, "mission ids run into QUEST_NONE");

