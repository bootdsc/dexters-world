// =============================================================================
//  world.h — the block grid, its material table, and mining
//
//  Deliberately free of Arduino/M5GFX headers so the generator and the mining
//  arithmetic can be checked on the host (see test/test_world). The renderer
//  reads this grid; it never writes to it.
//
//  The world is a 96x96 heightmap: every cell is a stack of 0..MAX_H unit
//  cubes sitting on a solid base plane. That is not a flat maze with tall
//  walls — you walk up a one-block step, you see over a low wall, and a
//  twenty-high outcrop actually reads as a cliff.
//
//  A column is a 32-bit occupancy mask, one bit a block, and MAX_H is exactly
//  32 so a column is exactly one word. Any block anywhere can be taken out or
//  put back: a tunnel, an overhang, a bridge, a roof, a cave mouth and a tower
//  are all just bits, and a column can have as many holes in it as it likes.
//
//  Geometry and material are kept apart, which is the other half of it:
//  removing a block cannot change what anything is made of, so mining
//  allocates nothing and can never be refused for want of room.
//
//  Materials below the surface are computed, not stored: a column keeps its
//  height and the material of its top block, and everything under that is a
//  function of depth. Grass over dirt over stone over ore costs no memory and
//  cannot drift out of step with the height.
// =============================================================================
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace world {

enum Block : uint8_t {
  B_GRASS = 0,
  B_DIRT,
  B_STONE,
  B_WOOD,
  B_LEAVES,
  B_COAL,
  B_IRON,
  B_SAND,       // desert surface
  B_SNOW,       // tundra surface
  B_BRICK,      // ruins, and craftable
  B_PLANK,      // craftable, cheap building stock
  B_MASONRY,    // cut stone: towers, castles. Structural, unlike B_STONE
  B_TORCH,      // emits light and keeps mobs from spawning nearby
  B_LAVA,       // emits light, burns anything standing on it, cannot be mined
  B_BEDROCK,    // map border and the base plane, unbreakable
  // Appended rather than filed next to the other ores, so that adding it
  // renumbers nothing. It is the SIXTEENTH material, and sixteen is the whole
  // of what the four-bit surface-material field in g_cell can hold -- see
  // SMAT_MASK in world.cpp. A seventeenth means repacking that byte first --
  // for a material that can be a column's natural surface. The materials below
  // never are: setTerrain and the generator never give them to a surface, so
  // the four-bit field never has to hold them.
  B_DIAMOND,    // rare, and only in the deepest layers
  // Neo Tokyo's materials (2026-12-03). Past the sixteenth, so none of them may
  // ever be a natural surface: the four-bit surface field cannot hold them.
  // They only ever live in the marker lists, which carry a full byte.
  B_GLASS,      // dark tower glass, a structure material
  B_NEON,       // a lit tube, the light neon; emits like a torch
  B_SIGN,       // a lit sign panel, the dark neon; emits like a torch
  B_GLOW,       // the secret shop's walls: lit, unbreakable, never an item
  // The realms' own ground (2026-12-11). These four are natural surfaces (the
  // surface field holds five bits now) but never items: mined, they give what
  // dropOf says, or nothing.
  B_WATER,      // the lake and the rivers: waded through, never mined
  B_BASALT,     // the lava land's dark rock, all the way down
  B_MAGMA,      // basalt with fire in its cracks, beside the lava; glows a little
  B_ICE,        // the snow land's frozen rivers and spikes
  B_COUNT
};
// The blocks a player can hold: 0 .. B_ITEMS - 1. The inventory is this long
// and stays this long, so a save from before the realms still fits.
constexpr int B_ITEMS = B_WATER;
// What a mined block gives: itself, for anything that can be held; stone for
// basalt, snow for ice, nothing (B_COUNT) otherwise.
uint8_t dropOf(uint8_t b);
// Shallow water: walked through slowly. (Lava is isHazard.)
bool isWater(uint8_t b);

// A biome changes the shape of the ground as well as its colour: each carries
// its own amplitude and roughness, so plains are lowland you get caught in the
// open on, desert rolls in long smooth dunes, and tundra climbs into jagged
// peaks with a snow line on them. Colour alone gives every horizon the same
// shape, which is the opposite of what a biome is for.
//
// Forest shares the plains surface and the plains ground: what makes it a
// forest is that the trees are dense enough to lose a mob in.
enum Biome : uint8_t {
  BIOME_PLAINS, BIOME_FOREST, BIOME_DESERT, BIOME_TUNDRA, BIOME_COUNT
};
uint8_t biomeAt(int x, int y);

// Climate kingdoms: round regions of a big world with their own ground. Small
// has none. The zone holding the spawn is never one.
//
// Since 2026-12-11 a big world is one of each, laid out round a lake in its
// middle (world_window.inl, "the realms"): the snow land north, the desert
// east, the forest south, the lava land west, each a quarter of the world,
// with a ring of meadow (KD_NONE) round the lake where the run starts. The
// cloud banks hang over the north-east of the meadow.
enum Kingdom : uint8_t { KD_NONE, KD_LAVA, KD_ICE, KD_CLOUD, KD_WOODS, KD_DESERT, KD_LAKE,
                         KD_OCEAN,
                         KD_COUNT };
uint8_t kingdomAt(int x, int y);
// What the big world's town has beside the city: castle*100 + villages*10 + towers.
int townParts();

// True for materials that mark a built or grown column rather than natural
// ground. Their interiors are made of themselves down to ground level, and the
// soil profile underneath is measured from GROUND rather than from their top.
bool isStructure(uint8_t b);

// Blocks that make their own light, and how much. 0 for everything else.
uint8_t emission(uint8_t b);

// True for materials that hurt whatever is standing on them.
bool isHazard(uint8_t b);

// Square, and deliberately not a power of two. 128 does not fit: six bytes a
// cell against two 64.8 KB framebuffers leaves 128x128 nineteen kilobytes short
// of the S3's internal RAM. Nothing may assume a shift — the flow field's cell
// decode divides, and a constant divide is a multiply anyway.
constexpr int W = 96;
constexpr int H = 96;

// The world is a torus: walk off the east edge and you come in from the west,
// and the same north to south. There is no wall. Every cell read and write
// wraps its coordinate, so callers may pass any int; anything that stores a
// cell (the village, a frame, the block being mined) stores it wrapped.
//
// The fast path is one unsigned compare, which is all an in-range cell costs.
// The divide only runs for a coordinate already off the map.
inline int wrapX(int x) {
  if ((unsigned)x < (unsigned)W) return x;
  x %= W;
  return x < 0 ? x + W : x;
}
inline int wrapY(int y) {
  if ((unsigned)y < (unsigned)H) return y;
  y %= H;
  return y < 0 ? y + H : y;
}
// One cell step of a walker, s being -1 or +1: a compare, no divide.
inline int stepX(int x, int s) {
  x += s;
  return x < 0 ? W - 1 : (x >= W ? 0 : x);
}
inline int stepY(int y, int s) {
  y += s;
  return y < 0 ? H - 1 : (y >= H ? 0 : y);
}
// A position in [0, W) and [0, H). Positions move a fraction of a cell a tick,
// so the loop runs at most once; it is a loop only so a teleport is safe too.
inline float wrapPX(float x) {
  while (x < 0.0f) x += (float)W;
  while (x >= (float)W) x -= (float)W;
  return x;
}
inline float wrapPY(float y) {
  while (y < 0.0f) y += (float)H;
  while (y >= (float)H) y -= (float)H;
  return y;
}
// The shortest way from one position to another across the wrap: b - a,
// brought into [-W/2, W/2]. Every distance or direction between two things
// goes through these, so a mob one step across the seam is one step away.
inline float deltaX(float a, float b) {
  float d = b - a;
  while (d >  0.5f * (float)W) d -= (float)W;
  while (d < -0.5f * (float)W) d += (float)W;
  return d;
}
inline float deltaY(float a, float b) {
  float d = b - a;
  while (d >  0.5f * (float)H) d -= (float)H;
  while (d < -0.5f * (float)H) d += (float)H;
  return d;
}
inline int deltaXi(int a, int b) {
  int d = (b - a) % W;
  if (d >  W / 2) d -= W;
  if (d < -W / 2) d += W;
  return d;
}
inline int deltaYi(int a, int b) {
  int d = (b - a) % H;
  if (d >  H / 2) d -= H;
  if (d < -H / 2) d += H;
  return d;
}

// Untouched ground sits at GROUND, not at zero, which is what makes digging
// down possible: a column can lose blocks as well as gain them. Eight layers
// below and twenty-four above, over a base plane of bedrock that cannot be dug
// out.
//
// Generous on purpose. Height is the one dimension that is free here — a column
// is one word whether it counts to nine or to thirty-two — and nothing built out
// of three blocks has a silhouette. This buys towers, cliffs, tall trees and a
// mine you can descend, for no memory at all.
constexpr int GROUND = 8;
constexpr int MAX_H  = GROUND + 24;

// How deep diamond goes, and how much of it there is. Public because the host
// tests assert the depth rule directly -- that no diamond is ever reachable
// above this, which is what keeps it out of the four-bit surface field.
//
// Layer 0 is bedrock, so three layers is z 1..3: the floor of the deepest hole
// the map has. At 0.5% of the lattice range a column that goes all the way down
// is usually three layers of stone, and a seam is a thing you go looking for.
constexpr int      DIAMOND_MAX_Z  = 3;
constexpr uint32_t DIAMOND_RARITY = 21474836u;   // 0.005 of the range

// Mining is accumulated in "effort", not seconds, so a pickaxe upgrade is a
// multiplier on the numerator rather than a special case in the timing code.
constexpr int EFFORT_PER_TICK = 16;

struct BlockInfo {
  const char* name;
  // Base colour, RGB888. It is what a block fades to at distance, what fills
  // its top face, and what its break-particles are made of — and it is entry 0
  // of the material's texture palette, which tools/make-textures.py checks
  // against this table so the two cannot drift apart.
  uint8_t r, g, b;
  uint16_t toughness;   // total effort to break; 0 means unbreakable
  // How many of itself a block yields when it comes off. Coal and iron are
  // items you hold like any other, so their richness is spelled here rather
  // than in an abstract currency.
  uint8_t  dropBlocks;

  // How broken up a surface looks is carried by the per-material texture in
  // textures.h, in colour rather than in noise amplitude — which is what lets
  // coal read as black lumps in grey rock instead of as darker grey.
};

const BlockInfo& info(uint8_t b);

// ---- grid -------------------------------------------------------------------

// Deterministic for a given seed — test_world locks this down.
//
// Terrain is noise; on top of it go hand-shaped structures — trees, walled
// ruins to shelter in, and open quarries cut down past the stone line. A
// heightmap cannot express a roof or a cave mouth (both need an overhang), so
// a ruin is a doorway in a wall with the sky above it and a "cave" is an open
// pit. That is the honest version of those shapes in this world.
//
// progress, when given, is called at least ten times with a percent that
// rises from 0 to 100 (each value at most once), so a loading screen can draw
// a bar. It must not touch the world. The world built is the same with or
// without it.
typedef void (*GenProgress)(int percent, void* ctx);
void generate(uint32_t seed, GenProgress progress = nullptr, void* ctx = nullptr);

// Any coordinate is valid: the world wraps (see wrapX), so neither the ray
// stepper nor the mob pathing needs a bounds check inside its inner loop.
uint8_t height(int x, int y);

// Material of layer z (0 is the block resting on the base plane). Layers at or
// above the column height report the material of the base plane.
uint8_t matAt(int x, int y, int z);

// Material of the topmost block, or of the ground itself where height is 0.
uint8_t topMat(int x, int y);

// A column whose surface is bedrock: nothing is mined from it or built on it.
// No such column exists in a fresh world; after destroyAll every column is one.
bool    isBedrock(int x, int y);

// Everything the renderer needs about one cell, fetched in a single call.
// Asking separately — height, slab base, slab top, slab material, light — is
// five cross-module calls per grid step, each re-checking bounds and
// recomputing the index, at ~30 cells a column and 240 columns a frame.
struct RunView { uint8_t base, top, mat; };   // occupies [base, top)

// Everything the renderer needs about one cell, fetched in a single call.
//
// `solid` is the whole column: bit z is set where (x, y, z) is a block. MAX_H
// is 32, so a column is exactly one word, and the runs a walker wants come out
// of it with a bit scan rather than a list walk.
//
// A mask has no cap: a column can have as many holes in it as it has blocks,
// so no tunnel or shelf can ever be refused for want of room.
struct Cell {
  uint32_t solid;     // bit z = (x, y, z) is solid
  uint8_t  h;         // blocks in the run resting on the base plane
  uint8_t  top;       // material of that run's top block
  uint8_t  light;     // 0..LIGHT_MAX
  uint8_t  surf;      // the height the generator left this column at
};
Cell cellAt(int x, int y);

// Copies this cell's floating runs into `out`, ascending by base, and returns
// how many. `cap` is the size of `out`: a cell's run count is unbounded now, so
// the caller states what it can take rather than the world declaring a limit.
int runsAt(int x, int y, RunView* out, int cap);

// True if (x, y, z) is solid, wherever that solidity comes from.
bool solidAt(int x, int y, int z);

// Material occupying (x, y, z), or B_BEDROCK where nothing does.
uint8_t blockAt(int x, int y, int z);

// Material markers still unused. The dev build watches this: a generator that
// has quietly run out stops making tree crowns, and that should be visible
// rather than mysterious.
//
// Only distinct materials cost one. Mining never allocates -- taking a block
// out cannot change what anything is made of -- which is why the refusal this
// replaces is gone.
int marksFree();

// ---- slabs ------------------------------------------------------------------

// A cell's slab occupies [slabBase, slabTop). slabTop == 0 means there is none.
// The gap between the ground column and slabBase is what you walk through.
uint8_t slabBase(int x, int y);
uint8_t slabTop(int x, int y);
uint8_t slabMat(int x, int y);
bool    hasSlab(int x, int y);

// Headroom a body needs between the floor and anything above it.
constexpr int HEADROOM = 2;

// True if a body could stand on this cell at all: inside the map, and with
// room between its floor and any slab over it.
bool standable(int x, int y);

// Places a slab directly. Only the generator and the developer build makes
// slabs — the player cannot, which is why this is not part of place().
void devSlab(int x, int y, int base, int top, uint8_t mat);

// ---- light ------------------------------------------------------------------

constexpr int LIGHT_MAX = 6;   // radius in cells, and the brightest level

// 0 in the open at night, up to LIGHT_MAX next to a torch. Used by the
// renderer to lift a block out of the fog and by the spawner to refuse to put
// a mob anywhere the player has lit.
uint8_t light(int x, int y);

// Rebuilt from scratch whenever a light source appears or goes. A full sweep
// of the grid is a few thousand operations and happens only on an edit, which
// is far cheaper than keeping an incremental source list correct across
// mining, building and creeper blasts.
void rebuildLight();

// ---- movement ---------------------------------------------------------------

constexpr int STEP_UP = 1;    // blocks that can be walked up without stopping

// Returned by surfaceUnder where a body cannot stand at all.
constexpr uint8_t NO_SURFACE = 255;

// The surface a body currently at `fromZ` would come to rest on in this cell:
// the highest solid top no more than STEP_UP above it, with HEADROOM of air
// over it. Stepping down is unbounded; stepping up is not.
//
// The top of a run counts, which is what lets a player stand on a floor they
// built. It is also what keeps a two-high wall unclimbable — its top is two
// above your feet, and STEP_UP is one — so walling yourself in still works.
uint8_t surfaceUnder(int x, int y, int fromZ);

// True if a body standing at `fromZ` can enter this cell at all.
bool canEnter(int fromZ, int x, int y);

// True if a body of radius r centred here clears every cell it overlaps.
bool fits(int fromZ, float px, float py, float r);

// Height of the surface a body at (px, py) stands on, given where its feet are
// now. The two-argument form answers for the ground column alone, which is
// what anything that only ever stands on terrain wants.
uint8_t groundAt(float px, float py, int fromZ);
uint8_t groundAt(float px, float py);

// The village yard's centre cell, where a run starts and the villagers live.
// False on the rare seed that found nowhere to build one; the player then
// starts on the pad at the middle of the map, as before the village existed.
bool villageAt(int& x, int& y);

// ---- towns (src/world_city.inl) ----------------------------------------------
//
// What the run's town is: the plain village of houses, or Neo Tokyo, a block of
// glass towers round a yard with a noodle stall and a station. On today's map
// the town is always the city; the plain village stays buildable so a bigger
// world can set villages outside the city.
enum TownKind : uint8_t { TOWN_NONE = 0, TOWN_VILLAGE, TOWN_CITY };
TownKind townKind();

// Builders a world-size job can call after generate(). Each levels its own
// 21x21 footprint round (cx, cy) and refuses ground steeper than `drop` or
// already built on. asTown makes the result the run's town (villageAt answers
// it); a plain village set out beside a city passes false. Call rebuildLight()
// after the last one: the city's neon is light.
bool buildVillage(int cx, int cy, uint32_t seed, int drop = 9, bool asTown = false);
bool buildNeoTokyo(int cx, int cy, uint32_t seed, int drop = 9, bool asTown = true);

// Named places in the town that missions send the player to. Resolved from the
// map itself, so they need no storage and survive a window-cache reload. z is
// the height the player has to stand at (or dig down to, for the glyph).
enum TownPlace : uint8_t {
  PL_NONE = 0,
  PL_YARD,          // the yard at the town's centre
  PL_GLYPH,         // the lit glyph buried under the noodle stall
  PL_STATION,       // the station platform
  PL_TOWER_ROOF,    // the roof of the nearest city tower
  PL_FAR_TOWER,     // the stone keep farthest from the town
  PL_COUNT
};
bool townPlace(uint8_t place, int& x, int& y, int& z);

// ---- mining -----------------------------------------------------------------

enum MineResult : uint8_t {
  MINE_PROGRESS,   // effort banked, the block is still standing
  MINE_BROKE,      // it came off this tick, and the drops are written
  MINE_NOTHING,    // air, out of bounds, or unbreakable
};

// Adds effort to one block. Returns MINE_BROKE on the tick it comes off, and
// only then writes the yields. Effort is discarded when the player looks away
// (resetDamage), which is what makes a tough block a commitment. dropMat is
// what came off, so the caller can put it in an inventory rather than on one
// anonymous pile.
//
// Taking a block out of the middle of a column splits it: the part above goes
// on standing. That is a tunnel. A column is a bitmask, so a hole is a cleared
// bit and mining cannot be refused for want of room.
MineResult mine(int x, int y, int z, int effort,
                uint8_t& dropMat, uint8_t& dropBlocks);

// Takes the top block off a column. Most callers mean this and should not have
// to work out which z it is.
//
// Named rather than overloaded on arity, and that is not style. It was
// `mine(x, y, effort, mat, blocks)` next to `mine(x, y, z, effort, mat,
// blocks)` — two signatures a single int apart — so a stale six-argument call
// left over from when there was a third out-param bound silently to the OTHER
// overload, mining z = 100000 and reporting nothing. It compiles, it runs, and
// the `while (height > GROUND)` loop around it never terminates. That happened
// three separate times during one refactor before the names were split.
bool mineTop(int x, int y, int effort,
             uint8_t& dropMat, uint8_t& dropBlocks);

void resetDamage(int x, int y, int z);
void resetDamage(int x, int y);

// 0..255 progress toward breaking, for the crosshair arc.
uint8_t damage(int x, int y, int z);
uint8_t damage(int x, int y);

enum PlaceResult : uint8_t {
  PLACE_OK,
  PLACE_OCCUPIED,  // already solid, out of the world, or above MAX_H
  PLACE_NO_ROOM,   // the material-marker pool is exhausted, world-wide
  PLACE_REFUSED,   // the border, or on top of a light source
};

// Puts a block at an exact position, joining it to whatever it touches. This
// is what lets a player build out into the air: a floor, a roof, a bridge.
PlaceResult place(int x, int y, int z, uint8_t mat);

// Adds a block on top of a column. False if it is already at MAX_H or is the
// map border.
bool place(int x, int y, uint8_t mat);

// Creeper blast: knocks blocks off every column within radius, most at the
// centre. Returns how many blocks it destroyed.
int explode(int cx, int cy, int radius);

// ---- the points mod -----------------------------------------------------------

// Lava tops within the radius turn to stone. Every blast from an item he owns
// runs this first, so a crater can never open onto lava under the player:
// nothing he owns may hurt him, even indirectly.
int quenchLava(int cx, int cy, int radius);

// Every block in the world gone. What is left is the
// one-high bedrock course, which the renderer draws as a flat grid while the
// world is gone. Returns how many blocks it removed.
int destroyAll();

// ---- picture frames (the owner's extra, browser first) -------------------------
//
// A frame is a picture hung on one side face of one block, not a block type:
// the block keeps its material and the renderer draws the picture over that
// face. Kept here rather than in the game state because the walker reads it.
// generate() clears the list; the game drops a frame once its block is gone.
//
// side: 0 the block's -x face, 1 its +x face, 2 its -y face, 3 its +y face.
constexpr int FRAMES_MAX = 16;
struct Frame {
  int16_t  x, y;
  uint8_t  z, side;
  uint16_t seq;        // placement order: the page picks the picture from it
};

int  frameCount();
const Frame& frame(int i);
// The frame on that face, or -1.
int  frameAt(int x, int y, int z, int side);
// Hangs a frame, replacing one already on that face. False when all
// FRAMES_MAX are hung (the caller says so; nothing is taken down for it).
bool addFrame(int x, int y, int z, int side, uint16_t seq);
void removeFrame(int i);
void clearFrames();

// ---- the secret shop (version 4, world_shoproom.inl) ---------------------------
//
// A 7x7 room cut below the ground and walled in B_GLOW. Rows run along (nx,ny),
// from the glyph wall into the room; columns along (tx,ty). Cell (0,0) is the
// floor cell in front of the glyph, where digging two blocks opens the stair
// down column 0. generate() cuts it after every structure; a world whose
// village could carry no glyph gets a room on its own, reached by portal only.
constexpr int SHOP_ROOM_N = 7;
constexpr int SHOP_STANDS = 9;
// The goods' stands, in shop order: down the far side, then along the back.
constexpr int8_t kShopStand[SHOP_STANDS][2] = {
  {1, 6}, {2, 6}, {3, 6}, {4, 6}, {5, 6}, {6, 5}, {6, 4}, {6, 3}, {6, 2},
};
constexpr int SHOP_KEEPER_R = 6, SHOP_KEEPER_C = 6;
constexpr int SHOP_PAD_R = 3, SHOP_PAD_C = 3;
// The frame seq that draws the shop glyph instead of a picture.
constexpr uint16_t GLYPH_SEQ = 0xFFFF;

struct ShopRoom {
  bool    on;
  int16_t x, y;            // cell (0,0)
  int8_t  nx, ny, tx, ty;  // row and column directions
  uint8_t floorZ;          // the room's floor: feet height inside
  uint8_t topZ;            // the ground height at cell (0,0)
};
const ShopRoom& shopRoom();
// The world cell of room cell (0,0), wherever the window is: in a big world
// the room is off (shopRoom().on false) while the window does not hold it,
// but it is still there. False when the world has no shop room.
bool shopHome(int& wx, int& wy);
// True where a big world gets the town and its shop (the edit store is roomy:
// the browser and the host). The board's big worlds have neither.
bool canHoldTown();
// The world cell at room row, column; false when there is no room.
bool shopCell(int row, int col, int& x, int& y);
// The room row and column of a world cell (any cell; outside is out of 0..6).
bool shopLocal(int x, int y, int& row, int& col);
// Inside the 7x7.
bool inShopRoom(int x, int y);
// The stand on that cell, 0..SHOP_STANDS-1, or -1.
int  shopStandAt(int x, int y);
// Asks for the glyph on wall cell (wx, wy), its room running in (nx, ny), a unit
// step along one axis. Kept until generate() cuts the room; the city builder
// calls it on whichever shop wall it likes.
void shopGlyph(int wx, int wy, int nx, int ny);

// Live play on the PC (tools/live): the whole world as bytes, so a rebuilt page
// reloads with the world it had. liveLoad refuses bytes of another size or
// layout and leaves the world as it was.
size_t liveBytes();
void   liveSave(uint8_t* out);
bool   liveLoad(const uint8_t* in, size_t n);
// True when liveLoad would take these bytes. Changes nothing: the browser's
// save file (web/main_web.cpp) checks a world before it gives up the one in play.
bool   liveCheck(const uint8_t* in, size_t n);

// A cheap first test for the walker: false means no frame on this column, for
// certain. A 64-bit filter keyed by the cell, so a world with no frames, or
// a column far from them, costs one AND per grid step.
extern uint64_t g_frameBloom;
inline uint64_t frameBit(int x, int y) {
  return 1ull << (((unsigned)(x * 7 + y * 13)) & 63u);
}
inline bool framesNear(int x, int y) { return (g_frameBloom & frameBit(x, y)) != 0; }

// ---- world sizes (src/world_window.inl) -----------------------------------------
//
// Small is the 96x96 torus above, stored whole, and stays the default: every
// test and golden render is a Small world. The larger sizes wrap both ways too,
// but are never stored whole. The 96x96 grid is a window onto them, a cache of
// the cells around the player, and every cell in it is a pure function of
// (seed, world x, world y) plus the edit store. As the player walks the window
// follows by one 8-cell strip at a time (windowFollow), regenerating only the
// strip on the far side, so local coordinates of everything that stays in the
// window never change: the floating origin is the strip, not a shift of the
// player.
//
// What a big world does not have, against Small: no village, castles, quarries,
// caves or arches. Houses, ruins, towers, trees, cacti, snags, boulders and
// spires are all there, one building at most per 16x16 region.
enum WorldSize : uint8_t { WS_SMALL, WS_MEDIUM, WS_LARGE, WS_GLOBE, WS_COUNT };
int         sizeCells(WorldSize ws);       // 96, 256, 640, 4480
const char* sizeName(WorldSize ws);        // "Small", "Medium", "Large", "Globe"
// The size the next generate() builds. Small until set; it stays set.
void        setNextSize(WorldSize ws);
WorldSize   nextSize();
// The size of the world generate() last built, and its side in cells.
WorldSize   worldSize();
int         worldCells();
bool        windowed();                    // true for every size but Small
// World column of a local column, world row of a local row. Identity on Small.
int  worldX(int lx);
int  worldY(int ly);
// The world cell a run starts on and a compass points home to: the middle
// of Small; in a big world, the meadow on the south shore of the lake.
void spawnCell(int& wx, int& wy);
// The local cell holding world cell (wx, wy), if the window holds it now.
bool localOf(int wx, int wy, int& lx, int& ly);
// Moves the window toward a body at local (px, py): at most one 8-cell strip
// per call. Returns true if a strip was regenerated. Nothing on Small.
bool windowFollow(float px, float py);
// True where a local position is within `margin` cells of the window's far
// seam, the place a strip has just been or is about to be regenerated.
bool nearWindowEdge(float lx, float ly, int margin);
// Rebuilds the whole window around world position (wx, wy) and says where that
// position now is locally. For a teleport or a respawn across a big world.
void recenter(float wx, float wy, float& lx, float& ly);
// How far the window reaches from local cell (lx, ly): it holds the columns
// lx + xLo .. lx + xHi and the rows ly + yLo .. ly + yHi (xLo, yLo <= 0).
void windowReach(int lx, int ly, int& xLo, int& xHi, int& yLo, int& yHi);
// The far terrain, for a draw distance past the window (raycast.cpp): true
// where farGround answers, a big world in the browser or on the host. Not on
// the board, not on Small (stored whole), not after the world ender.
bool farField();
// Ground height and top block of world cell (wx, wy), any coordinate (the
// world wraps): the generator's bare terrain, without buildings, trees or the
// player's edits. Cached, 1024 cells square, so each cell is worked out once.
void farGround(int wx, int wy, int& h, uint8_t& top);
// World position of a local one, as floats; identity on Small.
float worldPX(float lx);
float worldPY(float ly);
// The shortest signed way from world coordinate a to b on this world's ring.
float worldDelta(float a, float b);
// Blocks mined or placed outside what a fresh window would generate, kept so a
// strip regenerated later still shows them. The store holds editCap(); past
// that edits outside the window are evicted, and editsDropped() counts every
// edit lost that way or refused for want of room.
int editCount();
int editCap();
int editsDropped();

// The loading screen's stage line for a progress percent, by the marks
// generate() reports (world.cpp progress calls): terrain 2..40, the village
// 48, castles, ruins and caves to 70, boulders, snags and trees to 90, then
// structures and light to 100. Kept here so the two cannot drift apart.
inline const char* genStage(int pct) {
  return pct < 41 ? "Raising hills"
       : pct < 49 ? "Building the village"
       : pct < 71 ? "Carving caves"
       : pct < 91 ? "Planting trees"
                  : "Lighting";
}

}  // namespace world
