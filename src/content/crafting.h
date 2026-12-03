// =============================================================================
//  content/crafting.h — the tools and the recipes
//
//  Recipes are shapes on the 2x2 grid; the invariants are in the comments.
//  Included by game.cpp only; edit here, the host tests say what broke.
// =============================================================================
#pragma once

#include <stdint.h>

#include "../game.h"
#include "../world.h"

namespace game {

// The tool table. Mining effort is per tick against world::EFFORT_PER_TICK's 16.
//
// Swords all mine at hand speed. That is the whole reason to have two tools
// rather than one good one: holding the sword costs you the ability to dig,
// holding the pickaxe costs you the ability to fight, and the hotbar is a
// choice you keep making instead of a label.
//
// Diamond's damage is 127 rather than 4. Nothing on the map has more than three
// hearts, so anything above three is already a one-hit kill -- naming it 127
// says the one-hit is the POINT of the tier, and keeps it one if mob health is
// ever retuned upward.
static const ToolInfo kTool[TK_COUNT][TT_COUNT] = {
  // pickaxes:  name        dur  effort  dmg
  { { "Wood pick",           60,     16,   1 },
    { "Stone pick",         132,     24,   1 },
    { "Iron pick",          251,     40,   1 },
    { "Diamond pick",      1562,     64,   1 } },
  // swords:
  { { "Wood sword",          60,  HAND_EFFORT,   2 },
    { "Stone sword",        132,  HAND_EFFORT,   2 },
    { "Iron sword",         251,  HAND_EFFORT,   3 },
    { "Diamond sword",     1562,  HAND_EFFORT, 127 } },
};

// Fifteen recipes over four cells, as SHAPES. Three things hold the table
// together.
//
// Every tool takes a plank as its handle, so the chain out of an empty spawn is
// always wood -> planks -> tool, and the first pickaxe is three planks from one
// log. That is the only bootstrap the game has now, and it wants to be short.
//
// The shapes are pictures of the thing. A pickaxe is a wide head over a handle,
// a sword is a blade over a handle, a torch is coal over wood -- so the grid
// teaches the recipe rather than merely accepting it, and the recipe book can
// draw a recipe as the arrangement it actually is.
//
// No two rows are the same NORMALISED PATTERN. That is the invariant, and it is
// deliberately weaker than "no two rows are the same multiset" -- which would
// leave BRICKS and STONE PICK competing for "3 stone" and cap every recipe under
// four cells. Shape is what buys the room for MASONRY, TORCHES and SALVE.
//
// Every row here is stored already shifted to the top-left, which is what makes
// fillGrid() lay out a grid matchGrid() is guaranteed to recognise.
static const RecipeInfo kRecipe[R_COUNT] = {
  //  [W][ ]   two logs stacked, for four planks. It was one log for three,
  //  [W][ ]   which made wood the one material you never had to think about:
  //           a single punched tree paid for the whole bootstrap and left
  //           change. Two-for-four is a worse rate per log, and that is the
  //           point -- it puts a second tree between the player and their first
  //           pickaxe, which is where the early game was missing a step.
  { "Planks",  { world::B_WOOD,  CELL_EMPTY, world::B_WOOD, CELL_EMPTY },
    world::B_PLANK, 4, 0 },
  //  [C][ ]   coal over wood: a torch, drawn the way a torch looks.
  //  [W][ ]
  { "Torch",   { world::B_COAL,  CELL_EMPTY, world::B_WOOD, CELL_EMPTY },
    world::B_TORCH, 4, 0 },
  //  [C][C]   the same thing at width. Ten for four rather than eight, because
  //  [W][W]   the whole point is stocking up before dusk rather than at it.
  { "Torches", { world::B_COAL,  world::B_COAL, world::B_WOOD, world::B_WOOD },
    world::B_TORCH, 10, 0 },
  //  [S][S]
  //  [S][ ]
  { "Bricks",  { world::B_STONE, world::B_STONE, world::B_STONE, CELL_EMPTY },
    world::B_BRICK, 3, 0 },
  //  [S][S]   a full square of stone -- otherwise masonry exists only in the
  //  [S][S]   structures the generator puts down.
  { "Masonry", { world::B_STONE, world::B_STONE, world::B_STONE, world::B_STONE },
    world::B_MASONRY, 4, 0 },
  //  [L][L]
  //  [W][ ]
  { "Patch",   { world::B_LEAVES, world::B_LEAVES, world::B_WOOD, CELL_EMPTY },
    ITEM_NONE, 0, 2 },
  //  [L][L]   the same shape filled out: more of both, and worth more than two
  //  [W][W]   patches, so there is a reason to carry the wood for it.
  { "Salve",   { world::B_LEAVES, world::B_LEAVES, world::B_WOOD, world::B_WOOD },
    ITEM_NONE, 0, 5 },

  // Picks: a head across the top, a handle under it.
  { "Wood pick",    { world::B_PLANK, world::B_PLANK, world::B_PLANK, CELL_EMPTY },
    toolId(TK_PICK, TT_WOOD), 1, 0 },
  { "Stone pick",   { world::B_STONE, world::B_STONE, world::B_PLANK, CELL_EMPTY },
    toolId(TK_PICK, TT_STONE), 1, 0 },
  { "Iron pick",    { world::B_IRON, world::B_IRON, world::B_PLANK, CELL_EMPTY },
    toolId(TK_PICK, TT_IRON), 1, 0 },
  { "Diamond pick", { world::B_DIAMOND, world::B_DIAMOND, world::B_PLANK, CELL_EMPTY },
    toolId(TK_PICK, TT_DIAMOND), 1, 0 },

  // Swords: a blade over a handle. One column, which is what makes them
  // different from the picks rather than merely cheaper than them.
  { "Wood sword",    { world::B_PLANK, CELL_EMPTY, world::B_PLANK, CELL_EMPTY },
    toolId(TK_SWORD, TT_WOOD), 1, 0 },
  { "Stone sword",   { world::B_STONE, CELL_EMPTY, world::B_PLANK, CELL_EMPTY },
    toolId(TK_SWORD, TT_STONE), 1, 0 },
  { "Iron sword",    { world::B_IRON, CELL_EMPTY, world::B_PLANK, CELL_EMPTY },
    toolId(TK_SWORD, TT_IRON), 1, 0 },
  { "Diamond sword", { world::B_DIAMOND, CELL_EMPTY, world::B_PLANK, CELL_EMPTY },
    toolId(TK_SWORD, TT_DIAMOND), 1, 0 },
};

}  // namespace game
