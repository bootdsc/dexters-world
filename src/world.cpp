// =============================================================================
//  world.cpp — storage, terrain generation, light, mining
//
//  Terrain is two octaves of value noise mapped through a threshold: a bit
//  over half the map stays at height 0 so there is somewhere to walk and to be
//  caught in the open, and the rest ramps up into outcrops. Flat-then-ramp
//  rather than a straight scaling of the noise, because noise mapped directly
//  to height gives rolling dunes with nowhere flat and nothing to hide behind.
//
//  The material table is src/content/blocks.h.
// =============================================================================
#include "world.h"

#include "content/blocks.h"

#include <math.h>
#include <string.h>

namespace world {

// A structure column is made of itself all the way down to ground level: a
// brick wall is brick, a trunk is wood. A torch is deliberately NOT one — it
// is a single block sitting on top of whatever was already there, and treating
// it as a structure would make mining one reveal another torch underneath.
bool isStructure(uint8_t b) {
  return b == B_WOOD || b == B_LEAVES || b == B_BRICK || b == B_PLANK
      || b == B_MASONRY || b == B_GLASS;
}

uint8_t emission(uint8_t b) {
  if (b == B_TORCH || b == B_NEON || b == B_SIGN) return LIGHT_MAX;
  if (b == B_LAVA)  return LIGHT_MAX - 2;   // a glow, not a lantern
  if (b == B_MAGMA) return LIGHT_MAX - 4;   // embers in the rock
  return 0;
}

bool isHazard(uint8_t b) { return b == B_LAVA; }
bool isWater(uint8_t b) { return b == B_WATER; }

uint8_t dropOf(uint8_t b) {
  if (b < B_ITEMS) return b;
  if (b == B_BASALT || b == B_MAGMA) return B_STONE;
  if (b == B_ICE) return B_SNOW;
  return B_COUNT;
}

const BlockInfo& info(uint8_t b) { return kInfo[b < B_COUNT ? b : 0]; }

// Every cell index wraps: the world is a torus. See wrapX in world.h.
static inline int idx(int x, int y) { return wrapY(y) * W + wrapX(x); }


// ---- storage ----------------------------------------------------------------
//
// A column is a 32-bit occupancy mask, one bit a block, and MAX_H is exactly
// 32 so the world's full height is exactly one word.
//
// A bitmask has no cap: any block anywhere can be taken out or put back, a
// column can be swiss cheese, and the walker finds its runs with a bit scan
// rather than by chasing a list.
//
// Geometry and material are separate concerns here, which is the other half of
// it. Removing a block cannot alter what anything is made of, so mining never
// allocates and can never be refused.
static uint32_t g_solid[W * H];

// The height the terrain generator left this column at, and the material of the
// block it left on top. Together they anchor the soil profile: grass over dirt
// over stone over ore falls out of depth below g_surf, so it costs no memory
// and cannot drift out of step with the terrain.
//
// Both are terrain, not state: mining and building must not move them. Measure
// depth from the CURRENT height instead and digging down re-exposes the dirt
// band forever, putting stone out of reach. Nothing but the generator writes
// g_surf.
static uint8_t g_surf[W * H];

// The natural surface material and the torch light, one byte for both.
//
// Neither needs eight bits: a material is one of fifteen and light runs 0..6,
// so they are four bits and three. Splitting them into two arrays cost nine
// kilobytes for six wasted bits a cell, and nine kilobytes is eighteen rows of
// the frame tail the panel output overlaps the drawing with.
constexpr uint8_t SMAT_MASK  = 0x1F;   // five bits since the realms: 32 surface materials
constexpr uint8_t LIGHT_SHIFT = 5;    // light is 0..6, three bits
static uint8_t g_cell[W * H];

static inline uint8_t smatOf(int i)  { return (uint8_t)(g_cell[i] & SMAT_MASK); }
static inline uint8_t lightOf(int i) { return (uint8_t)(g_cell[i] >> LIGHT_SHIFT); }
static inline void setSmat(int i, uint8_t m) {
  g_cell[i] = (uint8_t)((g_cell[i] & ~SMAT_MASK) | (m & SMAT_MASK));
}
static inline void setLight(int i, uint8_t v) {
  g_cell[i] = (uint8_t)((g_cell[i] & SMAT_MASK) | (uint8_t)(v << LIGHT_SHIFT));
}

// ---- the window onto a big world --------------------------------------------
//
// The rest is src/world_window.inl. These few are here because code above the
// include reads them. Each delta is world minus local, and every one is zero on
// Small, so a zero-initialised table is already the identity and a Small world
// reads exactly as it did before the window existed.
static bool    s_windowed = false;
static int16_t s_colDX[W];      // world column = local column + s_colDX[local]
static int16_t s_rowDY[H];      // world row    = local row    + s_rowDY[local]
static int     s_parkN = 0;     // frames parked outside the window

// A column as it read before an edit, so the edit store learns what changed.
struct ColSnap { uint32_t solid; uint8_t mat[MAX_H]; };
static void snapCol(int i, ColSnap& sn);
static void noteCol(int i, const ColSnap& sn);
static void windowReset();
static bool generateBig(uint32_t seed);
static uint8_t bigBiome(int wx, int wy);
static uint8_t bigKingdom(int wx, int wy);
static void windowDestroyed();

// ---- material markers -------------------------------------------------------
//
// Everything the depth profile cannot derive -- a trunk, a canopy, a brick
// wall, a plank floor, anything a player placed -- is a step function over z,
// stored as its steps.
//
// A marker says "from this z upward, the material is m", until the next marker.
// M_DERIVE means "from here upward, go back to the soil profile", and it is
// load-bearing rather than a tidy default: putting a plank into a tunnel mined
// out below the surface writes (z, PLANK) AND (z+1, DERIVE), because without
// the second one the plank's material would run on up over untouched ground.
//
// Why a marker list and not a fixed pair of material bands per cell: material
// identity is functional here, not cosmetic. emission(), isHazard() and
// rebuildLight() all key off it, so a scheme that has to coerce a third
// material into one of two bands does not merely mis-colour a block -- it can
// light a column that has no torch in it, or turn lava inert. There is no
// coercion in this one, so there is no such case to get wrong.
//
// The pool is global rather than per-cell, and mining never draws from it, so
// exhaustion needs thousands of distinct placements rather than four in one
// column. marksFree() is on the dev overlay so that stays visible.
constexpr uint8_t  M_DERIVE   = 255;
constexpr int      MARK_POOL_N = 4096;
constexpr uint16_t MARK_NIL   = 0xFFFF;

struct MatMark {
  uint8_t  base;   // material applies from here upward...
  uint8_t  mat;    // ...and is this, or M_DERIVE for "use the soil profile"
  uint16_t next;   // pool index, ascending by base, MARK_NIL ends the list
};

static MatMark  g_mark[MARK_POOL_N];
static uint16_t g_mhead[W * H];
static uint16_t g_freeMark = MARK_NIL;

static void marksInit() {
  for (int i = 0; i < MARK_POOL_N - 1; ++i) g_mark[i].next = (uint16_t)(i + 1);
  g_mark[MARK_POOL_N - 1].next = MARK_NIL;
  g_freeMark = 0;
  for (int i = 0; i < W * H; ++i) g_mhead[i] = MARK_NIL;
}

static uint16_t markAlloc() {
  if (g_freeMark == MARK_NIL) return MARK_NIL;
  const uint16_t n = g_freeMark;
  g_freeMark = g_mark[n].next;
  return n;
}

static void markRelease(uint16_t n) {
  g_mark[n].next = g_freeMark;
  g_freeMark = n;
}

static void markClear(int i) {
  uint16_t n = g_mhead[i];
  while (n != MARK_NIL) { const uint16_t nx = g_mark[n].next; markRelease(n); n = nx; }
  g_mhead[i] = MARK_NIL;
}

int marksFree() {
  int k = 0;
  for (uint16_t n = g_freeMark; n != MARK_NIL; n = g_mark[n].next) ++k;
  return k;
}

// The material the step function reads at z, before the soil profile is
// consulted: the highest marker at or below z.
static inline uint8_t markAt(int i, int z) {
  uint8_t m = M_DERIVE;
  for (uint16_t n = g_mhead[i]; n != MARK_NIL; n = g_mark[n].next) {
    if ((int)g_mark[n].base > z) break;      // sorted ascending
    m = g_mark[n].mat;
  }
  return m;
}

// Drops steps that say nothing: a marker equal to the one before it, a run of
// M_DERIVE at the bottom (which is what the absence of any marker already
// means), and any marker whose whole range has no solid block left in it.
//
// That last clause is what keeps the pool from being a slow leak. "Mining never
// allocates" is true, but without this it would still only ever grow: dig a
// built wall away and its markers would describe air forever.
static void markNormalise(int i) {
  const uint32_t solid = g_solid[i];
  uint16_t* link = &g_mhead[i];
  uint8_t   prev = M_DERIVE;
  while (*link != MARK_NIL) {
    const uint16_t n = *link;
    const int base = (int)g_mark[n].base;
    const uint16_t nx = g_mark[n].next;
    const int top = (nx == MARK_NIL) ? MAX_H : (int)g_mark[nx].base;

    // Rows this step covers, as a mask. Empty range or no solid bits under it
    // means the step describes nothing.
    const uint32_t span = (base >= top || base >= MAX_H)
        ? 0u
        : (((top >= MAX_H) ? ~0u : ((1u << top) - 1u)) & ~((1u << base) - 1u));

    if (g_mark[n].mat == prev || (span & solid) == 0u) {
      *link = nx;
      markRelease(n);
      continue;
    }
    prev = g_mark[n].mat;
    link = &g_mark[n].next;
  }
}

// Makes the step function read `mat` over [a, b), leaving what it read at and
// above b untouched. Returns false only if the pool is empty.
static bool markSetRange(int i, int a, int b, uint8_t mat) {
  if (a < 0) a = 0;
  if (b > MAX_H) b = MAX_H;
  if (a >= b) return true;

  const uint8_t after = markAt(i, b);        // read before anything moves
  const int nOpen = (b < MAX_H && after != mat) ? 2 : 1;

  // Whether this can succeed is settled before the list changes. The steps in
  // [a, b] are released below and come back as free nodes, so they count; but
  // a call that fails must leave the column exactly as it was. Unlinking first
  // and finding the pool empty afterwards deleted the material of the block
  // above a refused placement.
  int freed = 0;
  for (uint16_t n = g_mhead[i]; n != MARK_NIL; n = g_mark[n].next) {
    const int base = (int)g_mark[n].base;
    if (base > b) break;
    if (base >= a) ++freed;
  }
  uint16_t a0 = markAlloc();
  uint16_t a1 = (nOpen == 2 && a0 != MARK_NIL) ? markAlloc() : MARK_NIL;
  const int got = (a0 != MARK_NIL) + (a1 != MARK_NIL);
  if (got + freed < nOpen) {
    if (a0 != MARK_NIL) markRelease(a0);
    if (a1 != MARK_NIL) markRelease(a1);
    return false;
  }

  // Drop every step strictly inside (a, b] -- they are about to be overwritten
  // or replaced by the closing marker below.
  uint16_t* link = &g_mhead[i];
  while (*link != MARK_NIL) {
    const uint16_t n = *link;
    const int base = (int)g_mark[n].base;
    if (base >= a && base <= b) { *link = g_mark[n].next; markRelease(n); continue; }
    if (base > b) break;
    link = &g_mark[n].next;
  }

  // What could not be had before the release above can be had now.
  if (a0 == MARK_NIL) a0 = markAlloc();
  if (nOpen == 2 && a1 == MARK_NIL) a1 = markAlloc();

  // Insert (a, mat), then (b, after) where b is still inside the world.

  g_mark[a0] = { (uint8_t)a, mat, MARK_NIL };
  link = &g_mhead[i];
  while (*link != MARK_NIL && (int)g_mark[*link].base < a) link = &g_mark[*link].next;
  g_mark[a0].next = *link;
  *link = a0;

  if (nOpen == 2) {
    g_mark[a1] = { (uint8_t)b, after, MARK_NIL };
    link = &g_mark[a0].next;
    while (*link != MARK_NIL && (int)g_mark[*link].base < b) link = &g_mark[*link].next;
    g_mark[a1].next = *link;
    *link = a1;
  }

  markNormalise(i);
  return true;
}

// ---- column geometry --------------------------------------------------------

// Blocks in the contiguous run resting on the base plane. This is what `height`
// meant when a column was a height, and most of the game still asks for it --
// but it is now derived from the mask rather than stored, so it cannot disagree
// with what is actually solid.
static inline int colHeight(uint32_t m) {
  const uint32_t gaps = ~m;
  return gaps == 0u ? MAX_H : __builtin_ctz(gaps);
}

// ---- derived accessors ------------------------------------------------------
//
// The old model stored a column height and a top material. Both are still the
// question most of the game asks, so both survive as names -- but they are read
// off the mask and the markers now rather than stored, so they cannot fall out
// of step with what is actually solid. That was a real class of bug here: mine()
// had to recompute the revealed material BEFORE moving the column, because
// asking afterwards asked about the block it had just removed.
static inline int ghAt(int i) { return colHeight(g_solid[i]); }

static uint8_t matAtIdx(int i, int z);          // defined with the access group

static inline uint8_t gtopAt(int i) {
  const int h = ghAt(i);
  return h == 0 ? smatOf(i) : matAtIdx(i, h - 1);
}

// The lowest solid block at or above z, or 255 for open sky. This is the "how
// much room is over this floor" question every movement rule asks.
//
// Deliberately not MAX_H when there is nothing up there: MAX_H is a real height
// a column can reach, so returning it would make the top HEADROOM blocks of the
// world behave as though something were resting on them.
// True where the cell carries anything above its ground column -- a roof, a
// bridge deck, a tree crown, a shelf a player built.
static inline bool hasFloating(int i) {
  const int h = ghAt(i);
  return h < MAX_H && (g_solid[i] >> h) != 0u;
}

static inline int ceilingAbove(int i, int z) {
  if (z >= MAX_H) return 255;
  const uint32_t m = g_solid[i] & (z <= 0 ? ~0u : ~((1u << z) - 1u));
  return m ? __builtin_ctz(m) : 255;
}

// The run of solid blocks containing z, or an empty range if z is air.
// Both ends are found with a single bit scan; on Xtensa NSAU makes each of
// these one instruction.
static inline void runAround(uint32_t m, int z, int& base, int& top) {
  if (z < 0 || z >= MAX_H || !((m >> z) & 1u)) { base = top = 0; return; }
  const uint32_t below = ~m & ((1u << z) - 1u);         // gaps under z
  base = below ? (32 - __builtin_clz(below)) : 0;
  const uint32_t above = ~m >> z;                        // gaps at or above z
  top = above ? z + __builtin_ctz(above) : MAX_H;
}

// Sets the mask bits over [a, b). Geometry only -- material is the markers'
// business, and keeping the two apart is what makes mining allocation-free.
static inline void solidFill(int i, int a, int b) {
  if (a < 0) a = 0;
  if (b > MAX_H) b = MAX_H;
  if (a >= b) return;
  g_solid[i] |= (((b >= MAX_H) ? ~0u : ((1u << b) - 1u)) & ~((1u << a) - 1u));
}

static inline void solidClear(int i, int a, int b) {
  // Layer zero is bedrock and never comes out, whatever asks. Minecraft's floor
  // is a course of bedrock for the same reason: without it the bottom of a pit
  // is not a block, and a thing that is not a block has no texture to draw, no
  // face to outline and nothing for a pick to bite on. An ordinary block needs
  // no special case anywhere -- it is unbreakable because its toughness is
  // zero, which is a rule the world already had.
  if (a < 1) a = 1;
  if (b > MAX_H) b = MAX_H;
  if (a >= b) return;
  g_solid[i] &= ~(((b >= MAX_H) ? ~0u : ((1u << b) - 1u)) & ~((1u << a) - 1u));
}

// Reshapes the terrain itself: the column becomes h blocks of natural ground
// with `mat` on top, and the soil anchor moves with it.
//
// Separate from setCol below, which stacks a material on top of terrain rather
// than being terrain. The generator does both -- levelArea cuts a building
// platform, placeTree grows a trunk -- and they are not the same edit: only
// this one is allowed to move g_surf.
static void setTerrain(int x, int y, int h, uint8_t mat) {
  if (h < 1) h = 1;              // the bedrock course; see solidClear
  if (h > MAX_H) h = MAX_H;
  const int i = idx(x, y);
  g_solid[i] = (h >= MAX_H) ? ~0u : ((1u << h) - 1u);
  g_surf[i]  = (uint8_t)h;
  setSmat(i, mat);
  markClear(i);
}
int32_t g_seed = 1;     // kept for biomeAt, which is queried after generate

// The village yard's centre, once placeStructures has built one; -1 before.
static int s_vilX = -1, s_vilY = -1;
// Which kind of town that yard belongs to; see world_city.inl.
static TownKind s_town = TOWN_NONE;

bool villageAt(int& x, int& y) {
  if (s_vilX < 0) return false;
  x = s_vilX;
  y = s_vilY;
  return true;
}

// One mining target at a time. The player can only look at one column, so a
// full damage array would be kilobytes to store a single live number — and
// "effort resets when you look away" falls out of this for free.
static int      s_mineX = -1, s_mineY = -1, s_mineZ = -1;
static uint16_t s_effort = 0;

// ---- noise ------------------------------------------------------------------

static inline uint32_t hash32(uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352du;
  x ^= x >> 15; x *= 0x846ca68bu;
  x ^= x >> 16; return x;
}

// [0,1) from a lattice point. The odd multipliers are large primes; they keep
// x and y from aliasing onto each other along the diagonal.
static inline float latticef(int x, int y, uint32_t seed) {
  uint32_t h = hash32((uint32_t)x * 374761393u ^ (uint32_t)y * 668265263u ^ seed);
  return (float)(h >> 8) * (1.0f / 16777216.0f);
}

// The raw hash, for callers that only want to compare against a threshold.
// matAt is on the render path — it runs for every block face drawn — and the
// float conversion and compare that latticef adds is pure overhead there.
static inline uint32_t latticeu(int x, int y, uint32_t seed) {
  return hash32((uint32_t)x * 374761393u ^ (uint32_t)y * 668265263u ^ seed);
}

// Value noise that tiles the world: `period` lattice steps span exactly W
// cells (and H), and the lattice index wraps at the period, so the cell at
// x = W - 1 blends into the lattice point the cell at x = 0 starts from. That
// is what makes the torus seamless -- there is no edge for the noise to meet.
// Cell coordinates in, so every caller samples on the same grid.
static float valueNoise(int cx, int cy, int period, uint32_t seed) {
  const float x = (float)cx * ((float)period / (float)W);
  const float y = (float)cy * ((float)period / (float)H);
  int xi = (int)floorf(x), yi = (int)floorf(y);
  const float xf = x - (float)xi, yf = y - (float)yi;
  const float u = xf * xf * (3.0f - 2.0f * xf);   // smoothstep, so hills have
  const float v = yf * yf * (3.0f - 2.0f * yf);   // rounded shoulders not facets
  xi %= period; if (xi < 0) xi += period;
  yi %= period; if (yi < 0) yi += period;
  const int xn = (xi + 1 == period) ? 0 : xi + 1;
  const int yn = (yi + 1 == period) ? 0 : yi + 1;
  const float a = latticef(xi, yi, seed);
  const float b = latticef(xn, yi, seed);
  const float c = latticef(xi, yn, seed);
  const float d = latticef(xn, yn, seed);
  const float top = a + (b - a) * u;
  const float bot = c + (d - c) * u;
  return top + (bot - top) * v;
}

// ---- generation -------------------------------------------------------------

// Lattice steps across the whole world, per noise field. Whole numbers so the
// noise tiles the torus; each is the nearest whole count to the scale it
// replaced (0.075, x2.9 of that, 0.028 and 0.10 a cell), so the hills, the
// biome patches and the groves keep their size.
constexpr int   TERRAIN_PERIOD = 7;    // ~14 cells a step
constexpr int   DETAIL_PERIOD  = 20;   // the second octave
constexpr int   BIOME_PERIOD   = 3;
constexpr int   GROVE_PERIOD   = 10;
constexpr float FLAT_BELOW  = 0.40f;   // noise under this stays at ground level
constexpr int   SPAWN_CLEAR = 7;

// How the noise above FLAT_BELOW maps to height. Not linear: a straight ramp
// over twenty-four blocks puts most of the map halfway up a slope, and a world
// with nowhere flat is a world with nowhere to be caught in the open and
// nowhere to build. The exponent, with the per-biome amplitude below, is what
// keeps the bulk of the map low and the tall ground rare — lowland with
// outcrops in it rather than dunes everywhere.
constexpr float RISE_CURVE  = 1.0f;

static void placeStructures(uint32_t seed);   // defined below, after the accessors
static void dropOrphanCanopy(int cx, int cy);  // ditto
static float biomeNoise(int x, int y);         // ditto
static void terrainShape(float bn, float& amp, float& rough);
static uint8_t surfaceOf(uint8_t biome);      // ditto
static void setSlab(int x, int y, int base, int top, uint8_t mat);

#include "world_shoproom.inl"


// The loading bar's caller and how far it has been told, so each percent is
// reported once and never goes backwards.
static GenProgress s_progress = nullptr;
static void* s_progressCtx = nullptr;
static int s_progressAt = -1;
static void progress(int pct) {
  if (!s_progress || pct <= s_progressAt) return;
  s_progressAt = pct;
  s_progress(pct, s_progressCtx);
}

void generate(uint32_t seed, GenProgress cb, void* ctx) {
  s_progress = cb;
  s_progressCtx = ctx;
  s_progressAt = -1;
  progress(0);
  g_seed = seed;
  s_vilX = s_vilY = -1;
  s_town = TOWN_NONE;
  clearFrames();
  s_glyphAsk = GlyphAsk{};
  s_room = ShopRoom{};
  marksInit();
  s_mineX = s_mineY = s_mineZ = -1;
  s_effort = 0;
  // Small unless a bigger size was chosen; a big world is a window and is
  // built by world_window.inl, not by the loop below.
  windowReset();
  if (generateBig(seed)) {
    progress(100);
    s_progress = nullptr;
    s_progressCtx = nullptr;
    return;
  }

  for (int y = 0; y < H; ++y) {
    if ((y & 15) == 15) progress(2 + 38 * (y + 1) / H);   // terrain: 2..40
    for (int x = 0; x < W; ++x) {
      const int i = idx(x, y);
      // The second octave breaks up the smooth blobs the first alone produces,
      // which otherwise look like a lava lamp rather than rock. How much of it
      // goes in is the biome's business: a dune is the first octave nearly
      // alone, and a tundra peak is most of the second.
      const uint8_t biome = biomeAt(x, y);
      float amp, rough;
      terrainShape(biomeNoise(x, y), amp, rough);
      const float n = valueNoise(x, y, TERRAIN_PERIOD, seed) * (1.0f - rough)
                    + valueNoise(x, y, DETAIL_PERIOD, seed ^ 0x9e3779b9u) * rough;

      int rise = 0;
      if (n > FLAT_BELOW) {
        const float t = (n - FLAT_BELOW) * (1.0f / (1.0f - FLAT_BELOW));
        rise = 1 + (int)(powf(t, RISE_CURVE) * amp * (float)(MAX_H - GROUND - 1));
      }
      int h = GROUND + rise;
      if (h > MAX_H) h = MAX_H;

      // The rock and snow lines are heights now, not noise thresholds. On a
      // world six blocks tall those were the same thing; on one twenty-four
      // blocks tall a peak has to change material as it climbs, or a mountain
      // is a grass cone. Snow above the rock, in every biome — ground high
      // enough is above the snow line whatever grows at its foot, and that is
      // the single strongest cue that the world has real height now.
      const uint8_t surface = surfaceOf(biome);
      uint8_t top = surface;
      if (rise >= 16) {
        top = B_SNOW;
      } else if (rise >= 10) {
        top = B_STONE;                 // exposed rock on the high ground
      } else if (rise >= 4) {
        top = (latticef(x, y, seed ^ 0xD1D7u) < 0.4f) ? B_DIRT : surface;
      }

      g_solid[i] = (h >= MAX_H) ? ~0u : ((1u << h) - 1u);
      g_surf[i] = (uint8_t)h;
      setSmat(i, top);
    }
  }

  placeStructures(seed);
  // After every structure: setCol rewrites a whole column, so anything built
  // over the room after it was cut would fill it in.
  buildShopRoom(seed);
  progress(92);
  rebuildLight();
  progress(96);

  // Last, so it clears anything a structure dropped on the spawn point.
  // Guarantee a flat landing pad, otherwise generate() can drop the player
  // inside a hill.
  const int cx = W / 2, cy = H / 2;
  for (int y = cy - SPAWN_CLEAR; y <= cy + SPAWN_CLEAR; ++y) {
    for (int x = cx - SPAWN_CLEAR; x <= cx + SPAWN_CLEAR; ++x) {
      if ((x - cx) * (x - cx) + (y - cy) * (y - cy) > SPAWN_CLEAR * SPAWN_CLEAR) continue;
      if (isBedrock(x, y)) continue;
      // Everything in the column, not just the ground: clearing the column and
      // leaving what floated over it behind is how you get a roof, an eave or a
      // tree crown hanging over the landing pad with nothing under it. One mask
      // write now says all of that.
      setTerrain(x, y, GROUND, surfaceOf(biomeAt(x, y)));
    }
  }
  // A tree standing just inside the pad hangs its crown just outside it, and
  // wiping the trunk on its own leaves the crown in the air. The sweep looks at
  // the ring of cells around each one it is given, so running it over the pad
  // covers everything the pad could have held up.
  for (int y = cy - SPAWN_CLEAR; y <= cy + SPAWN_CLEAR; ++y)
    for (int x = cx - SPAWN_CLEAR; x <= cx + SPAWN_CLEAR; ++x)
      dropOrphanCanopy(x, y);

  progress(100);
  s_progress = nullptr;
  s_progressCtx = nullptr;
}


// ---- structures -------------------------------------------------------------
//
// Placed after the noise, onto ground the noise left flat. Each one is a shape
// the terrain generator could never produce on its own, and each one is there
// for a reason the player will feel: a tree is the best block-per-effort trade
// in the game, a house is shelter that is already lit, a castle is the landmark
// you navigate by, and a quarry is the only place ore is visible from the
// surface.
//
// All of it is sized against a world twenty-four blocks tall: a keep is
// eighteen blocks, a tree is nine, and the blocks look small because there are
// enough of them to make a shape.

// Free ground: at the untouched height, not built on, and — the part that is
// easy to forget — nothing already hanging over it. Without the slab test a
// tree grows through a bridge deck and a house is built under an arch, because
// a slab leaves the column beneath it looking exactly like open field.
static inline bool flatAt(int x, int y) {
  if (isBedrock(x, y)) return false;
  const int i = idx(x, y);
  return ghAt(i) == GROUND && !isStructure(gtopAt(i)) && !hasFloating(i);
}

static bool flatArea(int x0, int y0, int w, int d) {
  for (int y = y0; y < y0 + d; ++y)
    for (int x = x0; x < x0 + w; ++x)
      if (!flatAt(x, y)) return false;
  return true;
}

// Ground that is not necessarily flat but is clear: nothing built, nothing
// hanging, and no more slope than `drop` across it. What a tower footing needs,
// where a house needs a level floor.
static bool clearArea(int x0, int y0, int w, int d, int drop) {
  int lo = MAX_H, hi = 0;
  for (int y = y0; y < y0 + d; ++y)
    for (int x = x0; x < x0 + w; ++x) {
      if (isBedrock(x, y)) return false;
      const int i = idx(x, y);
      if (isStructure(gtopAt(i)) || hasFloating(i)) return false;
      if (ghAt(i) < lo) lo = ghAt(i);
      if (ghAt(i) > hi) hi = ghAt(i);
    }
  return hi - lo <= drop;
}

static void setCol(int x, int y, int h, uint8_t top);

// Cuts a level platform and reports the height it settled on.
//
// A builder picks a spot and cuts a platform, so this does too. Demanding
// ground already at exactly GROUND leaves three seeds in ten with no house at
// all, because on a world with hills the footprint never finds a perfectly
// level patch big enough.
//
// The mean rather than the minimum, so a site is half cut and half filled and
// the platform does not sit in a pit. Cutting exposes whatever was under the
// column; filling puts the local surface material down.
static int levelArea(int x0, int y0, int w, int d) {
  int sum = 0, n = 0;
  for (int y = y0; y < y0 + d; ++y)
    for (int x = x0; x < x0 + w; ++x) {
      sum += ghAt(idx(x, y));
      ++n;
    }
  if (n == 0) return GROUND;
  const int h = (sum + n / 2) / n;
  for (int y = y0; y < y0 + d; ++y)
    for (int x = x0; x < x0 + w; ++x) {
      if (isBedrock(x, y)) continue;
      const int i = idx(x, y);
      const int cur = ghAt(i);
      if (cur == h) continue;
      // The biome surface either way, cut or filled. Exposing the subsoil
      // where the platform was cut is both uglier — a village yard half grass
      // and half dirt — and a quiet lie about the world: every other patch of
      // ground at the untouched height shows what the biome grows, and code
      // that reads the map has no way to know this one is different.
      setCol(x, y, h, surfaceOf(biomeAt(x, y)));
    }
  return h;
}

// Raises (or cuts) a column to h blocks with `top` on its cap.
//
// Terrain underneath is left alone: g_surf does not move, so a trunk grown on a
// hillside still has that hillside's soil profile under it rather than becoming
// wood all the way down. The marker says so; matAt needs no special case.
static void setCol(int x, int y, int h, uint8_t top) {
  if (isBedrock(x, y)) return;
  if (h < 1) h = 1;              // the bedrock course; see solidClear
  if (h > MAX_H) h = MAX_H;
  const int i = idx(x, y);
  const int surf = (int)g_surf[i];

  g_solid[i] = (h >= MAX_H) ? ~0u : ((1u << h) - 1u);

  if (isStructure(top)) {
    // A tree is a trunk under its canopy, not leaves on a dirt plug, and a ruin
    // wall is brick to the ground: a structure's interior is made of itself.
    // One block of cap material, the body below it -- and leaves cap a trunk.
    const uint8_t body = (top == B_LEAVES) ? B_WOOD : top;
    markSetRange(i, GROUND < h - 1 ? GROUND : h - 1, h - 1, body);
    markSetRange(i, h - 1, h, top);
  } else {
    // Not a structure: everything from the natural surface up is this material,
    // and a column cut BELOW the surface still shows it on the freshly cut cap.
    markSetRange(i, surf < h - 1 ? surf : h - 1, h, top);
  }
}

static inline int groundOf(int x, int y) {
  return ghAt(idx(x, y));
}

// ---- trees ------------------------------------------------------------------

// A trunk with a canopy that hangs out over open ground.
//
// A canopy is leaves *over air*, one cell out from a trunk that is not
// underneath them, and a heightmap cannot say that — leaves standing on the
// ground are a bush however tall you make them. Slabs can say it, so the crown
// is slabs and what you get is a tree you walk *under*.
//
// Sized against the draw distance, not against a real tree. A block subtends
// PROJ / d pixels, so at five cells one block is 32 rows of a 135-row panel and
// four blocks fill the screen. Four or five logs under a 3x3 crown is a tree
// you can stand next to and still read as a tree; anything taller can only be
// seen entire from around the fog line, where it is already grey.
//
// Layers, measured from the first z above the top log:
//
//     trunkTop      a plus: the four orthogonal neighbours and the trunk cap
//     trunkTop-1    3x3
//     trunkTop-2    3x3, and for a spruce one course lower again
//
// A cell's leaves are one contiguous run, so each gets a single setSlab rather
// than a layer at a time — the runs would merge into exactly this anyway.
//
// The crown comes down when the trunk does, but not all at once: see
// world::decayTick.
static bool placeTree(int x, int y, uint32_t& rng) {
  if (!flatAt(x, y)) return false;

  const uint8_t biome = biomeAt(x, y);
  if (biome == BIOME_DESERT) return false;          // cactus country; see below

  rng = rng * 1664525u + 1013904223u;
  // A tundra spruce is taller and narrower than a plains oak. At the size a
  // tree occupies six cells away the only thing that separates two of them is
  // the outline, so the variants differ in shape and not in colour.
  const bool pine = (biome == BIOME_TUNDRA);
  const int logs = (pine ? 6 : 4) + (int)((rng >> 16) % 2u);
  const int trunkTop = GROUND + logs;               // first z above the top log

  // Where the crown starts, and the oak's is at its floor: the leaves() lambda
  // below refuses a cell whose base is less than HEADROOM above the ground, so
  // trunkTop - 2 over a four-log trunk puts the skirt at exactly GROUND + 2.
  // Three logs would shed the whole crown rather than make a smaller tree.
  const int skirt = pine ? trunkTop - 3 : trunkTop - 2;

  setCol(x, y, trunkTop, B_WOOD);                   // wood all the way down
  // The trunk's own cap: exactly one block of leaves, oak or spruce. One,
  // because the whole column below it is trunk and the rest of the game reads
  // a tree as "wood under a single leaf cap" — chop through two and the second
  // one is a leaf you got where a log should have been.
  setSlab(x, y, trunkTop, trunkTop + 1, B_LEAVES);

  // A canopy cell is refused where the ground would come up into it, and where
  // it would leave too little air underneath to walk through. The old rule
  // wanted dead flat ground under every leaf, which is why a tree on any kind
  // of slope lost half its crown; this wants only the clearance that makes a
  // canopy shade rather than a wall.
  auto leaves = [](int nx, int ny, int base, int top) {
    if (isBedrock(nx, ny)) return;
    // Somewhere a body could already stand, and still somewhere a body can
    // stand once the leaves are over it. The second test alone is not enough:
    // the cell may already be roofed by a neighbouring crown lower than this
    // one, and adding to it would not be what made it unwalkable but would
    // certainly be found holding the bag.
    if (!standable(nx, ny)) return;
    // Where the ground under a leaf comes up, the leaf comes up with it rather
    // than being dropped. Refusing instead takes a leaf off for every cell of
    // rise — the skirt clears the ground by exactly HEADROOM — and trees on any
    // slope come out visibly half bald. What the rule protects is the air
    // underneath, which lifting preserves exactly.
    const int lift = (int)ghAt(idx(nx, ny)) + HEADROOM;
    if (lift > base) base = lift;
    // Unless the ground has risen into the crown itself, which is where a
    // leaf really does have nowhere to go. Keeping this as a hard floor is
    // what stops a lifted cell from ending up above the trunk that has to
    // hold it — the rule dropOrphanCanopy and the canopy test both apply.
    if (base >= top) return;
    setSlab(nx, ny, base, top, B_LEAVES);
  };

  // The whole crown, one ring of it. A second ring two cells out is most of the
  // screen from anywhere close enough to see its colour: it buys a ragged
  // outline and costs the view.
  static const int kR1[8][2] = { {1,0},{-1,0},{0,1},{0,-1},{1,1},{1,-1},{-1,1},{-1,-1} };

  for (int i = 0; i < 8; ++i) {
    const int nx = x + kR1[i][0], ny = y + kR1[i][1];
    // Orthogonal neighbours reach the top layer; the diagonals stop one short,
    // which is what turns the crown's cap into a plus instead of a block.
    const int top = (i < 4) ? trunkTop + 1 : trunkTop;
    // A spruce's ring stops a course lower than an oak's and hangs from a
    // deeper skirt, so it tapers to its point instead of ending in a cap. With
    // the outer ring gone that difference and the extra two logs are the whole
    // of what tells the two apart at range, so neither can be tuned away.
    leaves(nx, ny, skirt, pine ? trunkTop - 1 : top);
  }
  return true;
}

// Clears leaves that have nothing left to hang from.
//
// This runs at GENERATION time only, and the distinction is the whole point of
// it. The generator cuts platforms and clears a spawn pad out from under trees
// it has already grown, and a world handed to the player with crowns floating
// over nothing is a world that looks broken before it is touched.
//
// What it deliberately does NOT do any more is run when the player chops. Cut
// the trunk out from under an oak in Minecraft and the crown stays where it is;
// you climb it, or you knock it down a block at a time, or you leave it. Doing
// this on every mine meant a whole canopy winked out on the frame the last log
// came off, which is not a thing that happens in the game this is imitating and
// took the harvest with it.
//
// Tested per canopy cell rather than per trunk, because two trees can stand
// close enough to share one and only one of them is being cut down. A slab is
// held up if any column within two cells is wood or leaves and still reaches
// the slab's underside — which is the actual rule, with no height constant in
// it to drift out of step with placeTree.
static void dropOrphanCanopy(int cx, int cy) {
  for (int y = cy - 2; y <= cy + 2; ++y)
    for (int x = cx - 2; x <= cx + 2; ++x) {
      const int i = idx(x, y);
      // Every floating run of this cell, not just the first: a cell can carry
      // any number of them now, and a crown left hanging is exactly what this
      // sweep is for. Runs are found by bit scan, walking up from the top of
      // the ground column.
      for (int z = ghAt(i); z < MAX_H; ) {
        if (!((g_solid[i] >> z) & 1u)) { ++z; continue; }
        int base, top;
        runAround(g_solid[i], z, base, top);
        z = top;
        if (matAtIdx(i, base) != B_LEAVES) continue;

        // Held up by a standing tree, which is a column whose top is its leaf
        // cap. Not "wood or leaves": placeTree lays the cap down in the same
        // breath as the trunk, so a live trunk's top is always B_LEAVES, and
        // the only things a bare wood top can be are a snag or a house corner
        // post. Neither of those ever grew a canopy, and accepting one meant a
        // snag two cells away could adopt a crown whose own trunk the spawn
        // pad had just wiped -- leaving exactly the floating leaves this sweep
        // exists to remove.
        bool held = false;
        for (int ty = y - 2; ty <= y + 2 && !held; ++ty)
          for (int tx = x - 2; tx <= x + 2 && !held; ++tx) {
            const int j = idx(tx, ty);
            held = gtopAt(j) == B_LEAVES && ghAt(j) >= base;
          }
        if (held) continue;
        solidClear(i, base, top);
        markNormalise(i);
      }
    }
}

// ---- scatter ----------------------------------------------------------------
//
// The small stuff, one or two cells each. It is what stops a biome reading as
// an empty field with the interesting things parked on it: you should be able
// to tell where you are from the litter, not only from the colour of the floor.

// Sand column with arms, which is as close to a saguaro as one cell gets. The
// arms are slabs, so they stand off the trunk with air under them.
static bool placeCactus(int x, int y, uint32_t& rng) {
  if (!flatAt(x, y) || biomeAt(x, y) != BIOME_DESERT) return false;
  rng = rng * 1664525u + 1013904223u;
  // Four blocks at the shortest, because the arms hang two below the top and
  // anything less than HEADROOM over the sand is an arm you walk into rather
  // than under. Every slab in this generator has to clear that, or the map
  // grows obstacles that look like scenery.
  const int top = GROUND + 4 + (int)((rng >> 16) % 3u);
  setCol(x, y, top, B_LEAVES);            // the one green thing in a desert
  static const int kD[4][2] = { {1,0},{-1,0},{0,1},{0,-1} };
  for (int i = 0; i < 4; ++i) {
    rng = rng * 1664525u + 1013904223u;
    if ((rng >> 16) % 100u >= 38u) continue;
    const int nx = x + kD[i][0], ny = y + kD[i][1];
    if (flatAt(nx, ny)) setSlab(nx, ny, top - 2, top - 1, B_LEAVES);
  }
  return true;
}

// A lump of rock two or three cells across, domed rather than cubic.
static bool placeBoulder(int cx, int cy, uint32_t& rng) {
  rng = rng * 1664525u + 1013904223u;
  const int r = 1 + (int)((rng >> 16) & 1u);
  if (!clearArea(cx - r, cy - r, 2 * r + 1, 2 * r + 1, 1)) return false;
  for (int y = cy - r; y <= cy + r; ++y)
    for (int x = cx - r; x <= cx + r; ++x) {
      const int dx = x - cx, dy = y - cy;
      const int d2 = dx * dx + dy * dy;
      if (d2 > r * r + 1) continue;
      setCol(x, y, groundOf(x, y) + (d2 == 0 ? 3 : (d2 <= 1 ? 2 : 1)), B_STONE);
    }
  return true;
}

// A rock needle: one cell wide and five to eight tall. Useless, unmissable,
// and the cheapest landmark in the generator.
//
// Sized against the draw distance rather than against the map: height a player
// only meets from close up runs off the top of the panel, which is the opposite
// of unmissable.
static bool placeSpire(int x, int y, uint32_t& rng) {
  if (!clearArea(x - 1, y - 1, 3, 3, 2)) return false;
  rng = rng * 1664525u + 1013904223u;
  const int h = 5 + (int)((rng >> 16) % 4u);
  const int base = groundOf(x, y);
  setCol(x, y, base + h, B_STONE);
  // A shoulder or two, so it tapers instead of standing like a chimney.
  static const int kD[4][2] = { {1,0},{-1,0},{0,1},{0,-1} };
  for (int i = 0; i < 4; ++i) {
    rng = rng * 1664525u + 1013904223u;
    if ((rng >> 16) % 100u >= 50u) continue;
    const int nx = x + kD[i][0], ny = y + kD[i][1];
    if (!isBedrock(nx, ny)
        && !hasFloating(idx(nx, ny)))
      setCol(nx, ny, base + 2 + (int)((rng >> 8) % (uint32_t)(h / 2)), B_STONE);
  }
  return true;
}

// A dead trunk with no crown. Tundra only, where the pines thin out.
static bool placeSnag(int x, int y, uint32_t& rng) {
  if (!flatAt(x, y) || biomeAt(x, y) != BIOME_TUNDRA) return false;
  rng = rng * 1664525u + 1013904223u;
  // The height of a live spruce, less its crown. A dead trunk standing taller
  // than every living tree around it reads as a mistake rather than as a snag.
  //
  // Still deliberately clear of a house's corner post, which is a bare wood
  // column of the same material and now tops out at base + 4. Two bare wood
  // columns of the same height are the same thing to anything reading the map,
  // tests included.
  setCol(x, y, GROUND + 5 + (int)((rng >> 16) % 2u), B_WOOD);
  return true;
}

// ---- buildings --------------------------------------------------------------

// A house: three materials at three brightnesses, a door you walk through,
// windows you can see through and cannot climb, a roof that overhangs its own
// walls, and a torch burning inside it.
//
// Every one of those is there to be read at distance rather than to be pretty.
// Fog pulls every colour toward the same grey, so the three materials are
// picked from opposite ends of the luminance list at the top of this file —
// wood 67 for the corner posts, plank 155 for the walls, brick 116 for the
// roof — and what survives a view's worth of haze is a light box with dark posts at
// its corners. The eave is what tells a roof from a lid. The torch is why you
// run for one at dusk: it lights the inside, and the spawner will not put a
// mob anywhere lit.
//
// Five or six cells square and four blocks to the wall top, down from eight and
// six. The materials are what make it readable at range; the size is what
// makes it readable at five, where one block is 32 of the panel's 135 rows and
// the old roofline was off the top of the screen. Four is the floor and not a
// preference: the sill has to be two blocks or STEP_UP lets a zombie walk in
// through the window, and the roof sits two above the sill.
static bool placeHouse(int x0, int y0, int w, int d, uint32_t& rng) {
  // Two cells of margin rather than one: the roof overhangs by a cell, and an
  // eave landing on somebody else's wall is a cell with two things in it and
  // room for one.
  if (!clearArea(x0 - 2, y0 - 2, w + 4, d + 4, 4)) return false;
  const int base = levelArea(x0 - 2, y0 - 2, w + 4, d + 4);
  if (base + 5 > MAX_H || base < 2) return false;

  rng = rng * 1664525u + 1013904223u;
  const int side = (int)((rng >> 16) % 4u);
  rng = rng * 1664525u + 1013904223u;
  const int doorAt = 1 + (int)((rng >> 16) % (uint32_t)((side < 2 ? w : d) - 2));

  const int wallTop = base + 4;
  int doorX = -1, doorY = -1;

  for (int y = y0; y < y0 + d; ++y) {
    for (int x = x0; x < x0 + w; ++x) {
      const int ox = x - x0, oy = y - y0;
      const bool ex = (ox == 0 || ox == w - 1);
      const bool ey = (oy == 0 || oy == d - 1);
      if (!ex && !ey) continue;                     // the floor, left as it is

      if (ex && ey) { setCol(x, y, wallTop, B_WOOD); continue; }   // corner post

      const int wall  = (oy == 0) ? 0 : (oy == d - 1) ? 1 : (ox == 0) ? 2 : 3;
      const int along = (wall < 2) ? ox : oy;
      const int span  = (wall < 2) ? w  : d;

      if (wall == side && along == doorAt) {        // the threshold, left open
        doorX = x; doorY = y;
        continue;
      }
      // One window per wall, in the middle of it, and two courses off the
      // ground. STEP_UP is one — so a zombie can see you through it and cannot
      // come through it, which is the whole reason a window is not a doorway.
      // Two and not three: the wall is one course shorter than it was, and a
      // sill that kept its old height would have left the roof resting on it.
      if (along == span / 2) { setCol(x, y, base + 2, B_PLANK); continue; }

      setCol(x, y, wallTop, B_PLANK);
    }
  }

  // The lintel over the door and the eave over the lintel are one run, because
  // a cell carries one slab. Split into two, the roof pass below would
  // overwrite whichever went down first and the eave would have a hole in it
  // exactly where the door is. Its underside sits HEADROOM above the
  // threshold, which is what canEnter asks for and is therefore walkable.
  if (doorX >= 0) setSlab(doorX, doorY, base + HEADROOM, wallTop + 1, B_PLANK);

  // The roof, the wall course it caps, and one ring of eave past that. Cells
  // that already carry a slab are skipped — the door's lintel is one, and so
  // is an arch deck if a footprint ever overlaps one.
  for (int y = y0 - 1; y <= y0 + d; ++y)
    for (int x = x0 - 1; x <= x0 + w; ++x) {
      if (isBedrock(x, y) || hasFloating(idx(x, y))) continue;
      setSlab(x, y, wallTop, wallTop + 1, B_BRICK);
    }

  return true;
}

// Three to five houses around a common yard. One house on a hillside is a
// curiosity; a village is a place -- but it is an unlit one. Nothing on the
// map emits any more except lava, because light is the one thing the player
// has to make, and a village that came with its own torches was four free
// ones sitting in a building you could also shelter in.
static bool placeVillage(int cx, int cy, uint32_t& rng, int drop) {
  constexpr int SPAN = 10;                 // yard plus a house on each side
  if (!clearArea(cx - SPAN, cy - SPAN, 2 * SPAN + 1, 2 * SPAN + 1, drop)) return false;
  const int base = levelArea(cx - SPAN, cy - SPAN, 2 * SPAN + 1, 2 * SPAN + 1);
  if (base + 5 > MAX_H || base < 2) return false;

  int built = 0;
  // Pulled in with the houses. The slots have to keep two clear cells between
  // adjacent footprints, because placeHouse reserves that margin for its eave
  // and an eave landing on somebody else's wall is a cell with two things in
  // it. A slot that violates it does not corrupt anything — placeHouse's own
  // clearArea simply refuses — but the village quietly comes out half built.
  static const int kAt[6][2] = { {-8,-7}, {2,-7}, {-8,3}, {2,3}, {-3,-8}, {-3,4} };
  rng = rng * 1664525u + 1013904223u;
  const int want = 3 + (int)((rng >> 16) % 3u);
  for (int i = 0; i < 6 && built < want; ++i) {
    rng = rng * 1664525u + 1013904223u;
    const int w = 5 + (int)((rng >> 16) % 2u);
    rng = rng * 1664525u + 1013904223u;
    const int d = 5 + (int)((rng >> 16) % 2u);
    if (placeHouse(cx + kAt[i][0], cy + kAt[i][1], w, d, rng)) {
      // The first house is the shop: the secret glyph goes on its yard wall.
      if (built == 0) shopHouseGlyph(cx + kAt[i][0], cy + kAt[i][1], w, d, cx, cy);
      ++built;
    }
  }
  return built >= 2;
}

// A ruin: a brick enclosure with one doorway, a slab roof over it, and a course
// or two knocked out of a wall. Four walls taller than a mob can step, which is
// the entire point of running to one at dusk.
//
// The gaps are not damage for its own sake. A ruin and the house above it are
// the same silhouette at the distance either is first seen from, and a broken
// wall is the one difference that survives being most of a view away and half in
// fog. One is shelter you repair; the other is shelter you can just walk into.
static bool placeRuin(int x0, int y0, int w, int d, uint32_t& rng) {
  if (!clearArea(x0 - 1, y0 - 1, w + 2, d + 2, 4)) return false;
  const int base = levelArea(x0 - 1, y0 - 1, w + 2, d + 2);
  if (base + 5 > MAX_H || base < 2) return false;

  rng = rng * 1664525u + 1013904223u;
  const int side = (int)((rng >> 16) % 4u);
  rng = rng * 1664525u + 1013904223u;
  const int doorW = 1 + (int)((rng >> 16) % 2u);      // one or two cells wide
  rng = rng * 1664525u + 1013904223u;
  const int doorAt = 1 + (int)((rng >> 16) % (uint32_t)((side < 2 ? w : d) - doorW - 1));

  // The same height as a house's, and that is the point: the two are meant to
  // be one silhouette at the range either is first seen from, and the broken
  // course is the only thing that separates them. Shrink one without the other
  // and a ruin stops reading as a house somebody stopped maintaining.
  const int wallTop = base + 4;
  for (int y = y0; y < y0 + d; ++y) {
    for (int x = x0; x < x0 + w; ++x) {
      const bool edge = (x == x0 || x == x0 + w - 1 || y == y0 || y == y0 + d - 1);
      if (!edge) continue;

      bool door = false;
      const int ox = x - x0, oy = y - y0;
      if      (side == 0 && oy == 0     && ox >= doorAt && ox < doorAt + doorW) door = true;
      else if (side == 1 && oy == d - 1 && ox >= doorAt && ox < doorAt + doorW) door = true;
      else if (side == 2 && ox == 0     && oy >= doorAt && oy < doorAt + doorW) door = true;
      else if (side == 3 && ox == w - 1 && oy >= doorAt && oy < doorAt + doorW) door = true;
      if (door) continue;

      setCol(x, y, wallTop, B_BRICK);
    }
  }

  // Knock a course or two out. Never a corner, and never so low that a mob can
  // step in: two blocks of wall are left, so what the gap costs the player is
  // the look of the thing rather than the shelter.
  rng = rng * 1664525u + 1013904223u;
  const int gaps = 1 + (int)((rng >> 16) & 1u);
  for (int g = 0; g < gaps; ++g) {
    rng = rng * 1664525u + 1013904223u;
    const int gx = x0 + 1 + (int)((rng >> 16) % (uint32_t)(w - 2));
    rng = rng * 1664525u + 1013904223u;
    const int gy = ((rng >> 16) & 1u) ? y0 : y0 + d - 1;
    const int gi = idx(gx, gy);
    if (ghAt(gi) == wallTop && gtopAt(gi) == B_BRICK)
      setCol(gx, gy, base + 2, B_BRICK);
  }

  // Roof it. This is the shape a plain heightmap cannot make: a slab of brick
  // over open air, with a floor you can stand on underneath. It is also the
  // only fully enclosed shelter in the game — mobs cannot spawn under it once
  // it is lit, and they cannot drop in from above.
  for (int y = y0 + 1; y < y0 + d - 1; ++y)
    for (int x = x0 + 1; x < x0 + w - 1; ++x)
      setSlab(x, y, wallTop, wallTop + 1, B_BRICK);
  return true;
}

// ---- masonry ----------------------------------------------------------------

// Crenellations: the top course of a wall, every other cell a block higher.
// Two blocks of difference read as a notch at any distance the wall is visible
// from; one reads as a rounding error.
static inline void crenellate(int x, int y, int top) {
  setCol(x, y, top + (((x + y) & 1) ? 2 : 0), B_MASONRY);
}

// A keep: a solid block of cut stone, fourteen to eighteen blocks up, notched
// at the top, with a stair winding round the outside of it.
//
// The stair is the reason this is worth building rather than drawing. STEP_UP
// is one block, so a ring of cells each one higher than the last is climbable
// by construction — and by anything else with legs, which is the trade. What
// you get is height you can fight from and a thing on the skyline you can
// navigate by, and both of those were impossible in a world nine blocks tall.
static bool placeTower(int cx, int cy, uint32_t& rng) {
  constexpr int R = 2;                     // a 5x5 keep
  if (!clearArea(cx - R - 2, cy - R - 2, 2 * R + 5, 2 * R + 5, 5)) return false;
  const int base = levelArea(cx - R - 2, cy - R - 2, 2 * R + 5, 2 * R + 5);
  if (base < 2) return false;
  rng = rng * 1664525u + 1013904223u;
  // Nine to eleven, down from fourteen to eighteen. The footprint is unchanged
  // — 5x5 is already small — and all of the saving is height, because height is
  // what a ten-cell draw distance cannot afford: at five cells a block is 32 of
  // 135 rows, so eighteen of them is four screens of tower.
  const int top = base + 9 + (int)((rng >> 16) % 3u);
  if (top + 2 > MAX_H) return false;

  for (int y = cy - R; y <= cy + R; ++y)
    for (int x = cx - R; x <= cx + R; ++x) {
      const bool edge = (x == cx - R || x == cx + R || y == cy - R || y == cy + R);
      if (edge) crenellate(x, y, top);
      else      setCol(x, y, top, B_MASONRY);      // the roof you stand on
    }

  // The stair, one cell out from the wall, winding anticlockwise. It stops
  // where it meets the parapet rather than running past it into the air.
  static const int kRing[24][2] = {
    {-3,-3},{-2,-3},{-1,-3},{0,-3},{1,-3},{2,-3},{3,-3},
    {3,-2},{3,-1},{3,0},{3,1},{3,2},{3,3},
    {2,3},{1,3},{0,3},{-1,3},{-2,3},{-3,3},
    {-3,2},{-3,1},{-3,0},{-3,-1},{-3,-2}
  };
  for (int i = 0; i < 24; ++i) {
    const int h = base + 1 + i;
    if (h >= top) break;
    setCol(cx + kRing[i][0], cy + kRing[i][1], h, B_MASONRY);
  }
  return true;
}

// A castle: four corner towers, a curtain wall between them, and a gatehouse
// you walk through. The one thing on the map big enough that you see it before
// you can see what it is made of.
static bool placeCastle(int x0, int y0, int sz, uint32_t& rng) {
  if (!clearArea(x0 - 1, y0 - 1, sz + 2, sz + 2, 6)) return false;
  const int base = levelArea(x0 - 1, y0 - 1, sz + 2, sz + 2);
  if (base < 2) return false;
  const int curtain = base + 5;
  const int tower   = base + 9;
  if (tower + 2 > MAX_H) return false;

  rng = rng * 1664525u + 1013904223u;
  const int gate = (int)((rng >> 16) % 4u);          // which wall the gate is in
  const int gateAt = sz / 2;

  for (int y = y0; y < y0 + sz; ++y) {
    for (int x = x0; x < x0 + sz; ++x) {
      const int ox = x - x0, oy = y - y0;
      const bool ex = (ox <= 1 || ox >= sz - 2);
      const bool ey = (oy <= 1 || oy >= sz - 2);
      if (ex && ey) { crenellate(x, y, tower); continue; }   // corner tower, 2x2

      const bool edge = (ox == 0 || ox == sz - 1 || oy == 0 || oy == sz - 1);
      if (!edge) continue;                                   // the bailey

      const int wall  = (oy == 0) ? 0 : (oy == sz - 1) ? 1 : (ox == 0) ? 2 : 3;
      const int along = (wall < 2) ? ox : oy;
      // The gate: a two-cell opening with the wall carried over it on a slab,
      // so it is an arch rather than a hole. One slab per cell, so the whole
      // thickness of the wall above the gate is that one run.
      if (wall == gate && (along == gateAt || along == gateAt + 1)) {
        setSlab(x, y, base + HEADROOM, curtain + 1, B_MASONRY);
        continue;
      }
      crenellate(x, y, curtain);
    }
  }

  // The bailey is bare. A castle is five blocks of cut stone and nothing else
  // -- it is shelter, not a lit camp, and what you do with the dark inside it
  // is your own problem.
  return true;
}

// An open pit cut past the stone line. Not a cave — nothing here can roof one
// over — but it does the job a cave does in this game: it is where ore shows
// on the surface, and it is a hole you can be cornered in.
static bool placeQuarry(int cx, int cy, int r, uint32_t& rng) {
  // Some quarries have found something. A pool of lava at the bottom of a pit
  // is a light source, a hazard and a reason to carry blocks to bridge with,
  // all from one material — and it makes the ore down there cost something.
  rng = rng * 1664525u + 1013904223u;
  const bool molten = ((rng >> 16) % 100u) < 45u;

  // Lowland only, and clear of anything already built. Not required to be dead
  // flat — cutting into the side of a rise is what a quarry looks like — but a
  // tall hill would leave a cliff the player cannot climb back out of.
  //
  // Scanned one cell WIDER than the pit: the rim ring is cut to GROUND - 1, so
  // whatever stands immediately outside it is the last step out. Stop at the
  // pit's own edge and a quarry that lands in a dip is a hole ringed by
  // untouched hillside, climbable right up to a wall that is not.
  //
  // The ring is counted rather than required. What it owes the player is a way
  // out, not a low horizon all the way round -- demanding every outside cell be
  // steppable refuses so many sites that whole seeds come out with no quarry.
  int exits = 0;
  for (int y = cy - r - 1; y <= cy + r + 1; ++y)
    for (int x = cx - r - 1; x <= cx + r + 1; ++x) {
      if (isBedrock(x, y)) return false;
      const int i = idx(x, y);
      if (x < cx - r || x > cx + r || y < cy - r || y > cy + r) {
        // Not being cut, so it may be any material and any height. It counts
        // as an exit only if the rim can actually step up onto it: at most
        // GROUND, which is one above the rim, and with nothing hanging over it.
        if (ghAt(i) > GROUND || hasFloating(i)) continue;
        // And only if it actually touches the pit. The scan is a square and
        // the pit is a disc, so the corners of this ring are two or three
        // cells clear of anything that gets cut — counting those as exits let
        // a pit whose whole rim was walled in still pass.
        static const int kD[4][2] = { {1,0},{-1,0},{0,1},{0,-1} };
        for (int k = 0; k < 4; ++k) {
          const int ax = x + kD[k][0] - cx, ay = y + kD[k][1] - cy;
          if (ax * ax + ay * ay <= r * r) { ++exits; break; }
        }
        continue;
      }
      // Not onto ground that has already been cut. A quarry reads the material
      // it exposes out of the column it is about to shorten, so a second one
      // laid over the floor of the first asks for a layer that is no longer
      // there — matAt answers B_BEDROCK, isBedrock() reports that as the edge of
      // the map, and the result is a patch of unmineable "border" in the middle
      // of the world that the spawn pad then skips over.
      if (isStructure(gtopAt(i)) || hasFloating(i)) return false;
      if (ghAt(i) > GROUND + 3 || ghAt(i) < GROUND) return false;
    }
  // Three, so the way out is a stretch of bank rather than a single tile the
  // player has to find by walking the whole rim.
  if (exits < 3) return false;

  for (int y = cy - r; y <= cy + r; ++y) {
    for (int x = cx - r; x <= cx + r; ++x) {
      const int dx = x - cx, dy = y - cy;
      const int d2 = dx * dx + dy * dy;
      if (d2 > r * r) continue;
      // Terraced rather than a smooth bowl, so the walls are one-block steps
      // the player can actually climb back out of.
      //
      // One course per terrace, down from two. That is not a separate taste
      // decision from the smaller radius — it is forced by it. A terrace is one
      // ring wide, so at r=2 a two-course step is a two-block wall, STEP_UP is
      // one, and the pit becomes a hole you cannot get out of. At one course a
      // ring is exactly one step whatever the radius is.
      //
      // The pit is still a pit: r=3 cuts four blocks down, which puts its floor
      // at z=4 reading z=3 — past the dirt band at depth 1, into stone and ore,
      // and just inside DIAMOND_MAX_Z, so a quarry floor can still show a seam.
      const int down = r - (int)(sqrtf((float)d2) + 0.5f) + 1;
      int h = GROUND - down;
      if (h < 1) h = 1;
      // A quarry only ever cuts down. Belt and braces against the above: the
      // material comes from a layer of the column as it stands, so raising one
      // here would be reading past its top.
      if (h >= ghAt(idx(x, y))) continue;
      setCol(x, y, h, matAt(x, y, h - 1));
      if (molten && d2 <= 1) setCol(x, y, h, B_LAVA);
    }
  }
  return true;
}

// A rock arch: a span of stone bridging two points of high ground, with a gap
// underneath you can walk through. Purely a landmark.
static bool placeArch(int cx, int cy, int len, bool alongX, uint32_t& rng) {
  const int hx = alongX ? len / 2 : 1, hy = alongX ? 1 : len / 2;
  for (int y = cy - hy; y <= cy + hy; ++y)
    for (int x = cx - hx; x <= cx + hx; ++x) {
      if (isBedrock(x, y)) return false;
      if (isStructure(gtopAt(idx(x, y))) || hasFloating(idx(x, y))) return false;
      if (ghAt(idx(x, y)) > GROUND + 2) return false;
    }

  const int deck = GROUND + 4;
  for (int i = -len / 2; i <= len / 2; ++i) {
    const int x = alongX ? cx + i : cx;
    const int y = alongX ? cy : cy + i;
    const bool foot = (i == -len / 2 || i == len / 2);
    if (foot) {
      setCol(x, y, deck + 1, B_STONE);            // the piers hold it up
    } else {
      setSlab(x, y, deck, deck + 1, B_STONE);     // and the deck floats
    }
  }
  (void)rng;
  return true;
}

// A tunnel bored into a hillside: the floor is cut down to ground level and a
// slab of the hill is left over the top of it. Not a cave system — nothing
// here can branch or turn — but it is a mouth you walk into, out of the light.
static bool placeCave(int cx, int cy, int len, bool alongX, uint32_t& rng) {
  for (int i = 0; i < len; ++i) {
    const int x = alongX ? cx + i : cx;
    const int y = alongX ? cy : cy + i;
    if (isBedrock(x, y)) return false;
    if (isStructure(gtopAt(idx(x, y))) || hasFloating(idx(x, y))) return false;
    // It has to run into a hill, or there is nothing to be inside of — and
    // tall enough at EVERY cell, the mouth included. Allow a lower mouth and
    // the roof lands under the floor plus HEADROOM, where setSlab quietly
    // declines to make it: the floor is still cut, so what comes out is a bare
    // patch of hillside stone with open sky over it. Expressed against HEADROOM
    // rather than as a 3, because it is setSlab's rule that decides this.
    if (ghAt(idx(x, y)) < GROUND + HEADROOM + 1) return false;
  }

  for (int i = 0; i < len; ++i) {
    const int x = alongX ? cx + i : cx;
    const int y = alongX ? cy : cy + i;
    const int roof = ghAt(idx(x, y));
    setCol(x, y, GROUND, matAt(x, y, GROUND - 1));
    setSlab(x, y, GROUND + HEADROOM, roof, B_STONE);
  }
  (void)rng;
  return true;
}

#include "world_city.inl"

static void placeStructures(uint32_t seed) {
  uint32_t rng = seed ^ 0xB10CC0DEu;
  auto next = [&rng](uint32_t n) {
    rng = rng * 1664525u + 1013904223u;
    return (int)((rng >> 16) % n);
  };
  // Anywhere at all: the world is a torus, so a structure that runs over the
  // seam just carries on at the other side -- every cell write wraps. `pad`
  // was the margin from the old wall and has nothing left to keep clear of.
  auto spot = [&next](int pad) {
    (void)pad;
    return next(W);
  };

  // Each structure gets many attempts rather than one. A single random throw
  // lands on ground too steep or too crowded most of the time, and the map is
  // much worse for silently ending up with no castle on it at all.
  //
  // Every placement hoists its random draws into named locals instead of
  // calling next() twice inside one argument list. Sibling arguments are
  // indeterminately sequenced, so which draw happened first was the compiler's
  // choice — and a generator deterministic per compiler rather than per seed is
  // not deterministic, which is the one thing test_world exists to check and
  // the one thing it could not have caught.
  constexpr int TRIES = 90;

  // Strictly largest footprint first. Everything here competes for the same
  // flat lowland and whatever runs last gets what is left, which is why the
  // trees — of which there are a hundred and which need one cell each — go at
  // the very end.
  // The village first: it is the largest footprint of all, twenty-one cells
  // square.
  //
  // The run starts in the village yard, so the village keeps clear of the
  // landing pad generate() wipes at the middle of the map, which would
  // otherwise cut houses in half. Twice the tries: a world without a village
  // starts the player on the bare pad, and that is the case to make rare.
  constexpr int VILLAGE_KEEP = 10 + SPAWN_CLEAR + 2;   // SPAN + the pad + a gap
  // The second pass takes steeper ground, which levelArea cuts flat anyway:
  // a village dug into a hillside beats a run that starts with none.
  for (int i = 0; i < 2 * TRIES && s_vilX < 0; ++i) {
    const int x = spot(15), y = spot(15);
    const int dx = deltaXi(W / 2, x), dy = deltaYi(H / 2, y);
    if (dx >= -VILLAGE_KEEP && dx <= VILLAGE_KEEP &&
        dy >= -VILLAGE_KEEP && dy <= VILLAGE_KEEP) continue;
    // Neo Tokyo stands where the village stood (v4). The plain village stays
    // buildable through buildVillage for a bigger world to set outside it.
    if (placeNeoTokyo(x, y, rng, i < TRIES ? 5 : 9)) {
      s_vilX = x; s_vilY = y; s_town = TOWN_CITY;
    }
  }
  progress(48);
  // Whatever comes after keeps out of it: the big things out of the whole
  // village, the scatter and the trees out of the yard where the run starts.
  // `pad` is how far from the yard centre a placement's own centre must stay.
  auto inVillage = [](int x, int y, int pad) {
    if (s_vilX < 0) return false;
    const int dx = deltaXi(s_vilX, x), dy = deltaYi(s_vilY, y);
    return dx >= -pad && dx <= pad && dy >= -pad && dy <= pad;
  };
  constexpr int VILLAGE_SPAN = 10, YARD = 3;
  for (int want = 0; want < 2; ++want) {
    for (int i = 0; i < TRIES; ++i) {
      const int sz = 9 + next(3);
      const int x = spot(sz / 2 + 2) - sz / 2;
      const int y = spot(sz / 2 + 2) - sz / 2;
      if (inVillage(x + sz / 2, y + sz / 2, VILLAGE_SPAN + sz / 2 + 2)) continue;
      if (placeCastle(x, y, sz, rng)) break;
    }
  }
  progress(54);
  for (int want = 0; want < 4; ++want) {
    for (int i = 0; i < TRIES; ++i) {
      const int x = spot(6), y = spot(6);
      if (inVillage(x, y, VILLAGE_SPAN + 6)) continue;
      if (placeTower(x, y, rng)) break;
    }
  }
  for (int want = 0; want < 3; ++want) {
    for (int i = 0; i < TRIES; ++i) {
      const int w = 5 + next(2);
      const int d = 5 + next(2);
      const int x = spot(w / 2 + 3) - w / 2;
      const int y = spot(d / 2 + 3) - d / 2;
      if (inVillage(x, y, VILLAGE_SPAN + 8)) continue;
      if (placeHouse(x, y, w, d, rng)) break;
    }
  }
  for (int want = 0; want < 4; ++want) {
    for (int i = 0; i < TRIES; ++i) {
      const int w = 5 + next(2);
      const int d = 5 + next(2);
      const int x = spot(w / 2 + 2) - w / 2;
      const int y = spot(d / 2 + 2) - d / 2;
      if (inVillage(x, y, VILLAGE_SPAN + 8)) continue;
      if (placeRuin(x, y, w, d, rng)) break;
    }
  }
  progress(62);
  for (int want = 0; want < 7; ++want) {
    for (int i = 0; i < TRIES; ++i) {
      const int r = 2 + next(2);
      const int x = spot(r + 2), y = spot(r + 2);
      if (inVillage(x, y, VILLAGE_SPAN + r + 2)) continue;
      if (placeQuarry(x, y, r, rng)) break;
    }
  }
  // Arches and cave mouths before the scatter, for the same reason the
  // buildings go first: they need clear ground and the small stuff takes it.
  for (int want = 0; want < 4; ++want) {
    for (int i = 0; i < TRIES; ++i) {
      const int len = 4 + next(3);
      const int x = spot(len + 1), y = spot(len + 1);
      const bool alongX = next(2) == 0;
      if (inVillage(x, y, VILLAGE_SPAN + len + 2)) continue;
      if (placeArch(x, y, len, alongX, rng)) break;
    }
  }
  for (int want = 0; want < 6; ++want) {
    for (int i = 0; i < TRIES; ++i) {
      const int len = 5 + next(5);
      const int x = spot(len + 2), y = spot(len + 2);
      const bool alongX = next(2) == 0;
      if (inVillage(x, y, VILLAGE_SPAN + len + 2)) continue;
      if (placeCave(x, y, len, alongX, rng)) break;
    }
  }
  progress(70);

  // Landmarks that want high ground rather than flat: after the things that
  // need lowland, before the things that will carpet it.
  for (int want = 0; want < 10; ++want) {
    for (int i = 0; i < 30; ++i) {
      const int x = spot(3), y = spot(3);
      if (inVillage(x, y, VILLAGE_SPAN + 3)) continue;
      if (placeSpire(x, y, rng)) break;
    }
  }
  for (int i = 0; i < 90; ++i) {
    const int x = spot(3), y = spot(3);
    if (inVillage(x, y, YARD + 3)) continue;
    placeBoulder(x, y, rng);
  }
  progress(76);

  // The scatter and the trees, last and by the hundred. Each throw is one cell
  // and most of them land on something already taken, which is what makes the
  // distribution follow the terrain rather than the random number generator.
  for (int i = 0; i < 260; ++i) {
    const int x = spot(3), y = spot(3);
    if (inVillage(x, y, YARD + 1)) continue;
    placeCactus(x, y, rng);
  }
  for (int i = 0; i < 120; ++i) {
    const int x = spot(3), y = spot(3);
    if (inVillage(x, y, YARD + 2)) continue;
    placeSnag(x, y, rng);
  }
  progress(80);
  // Woods rather than an orchard, and it is the mask that does it rather than
  // the count: a uniform scatter puts a tree every few cells everywhere, which
  // gives no stands to walk into and no clearings to be caught in. Forest is
  // the biome where the mask is generous; plains get a copse here and there.
  for (int i = 0; i < 900; ++i) {
    if (i % 150 == 149) progress(80 + (i + 1) / 90);   // trees: 81..90
    const int x = spot(3), y = spot(3);
    const float grove = valueNoise(x, y, GROVE_PERIOD, seed ^ 0x7A3Eu);
    const float gate = (biomeAt(x, y) == BIOME_FOREST) ? 0.36f : 0.56f;
    if (grove < gate) continue;
    if (inVillage(x, y, YARD + 2)) continue;   // a crown spreads two cells
    placeTree(x, y, rng);
  }
}

// ---- access -----------------------------------------------------------------

// The ground a cell shows from above. Over the shop room the ground column
// stops at the room's floor and the ground people walk on is the run that
// roofs it, so the surface queries (height, slabs, standable) read that run
// as the ground while its ceiling block stands: the world above goes on as if
// the room were not there. Any roof block counts, not only the top one, so
// digging down from above walks the run down to the ceiling before the cell
// becomes a hole (keyed on the top row alone, the rest of the roof was left
// floating and a dig-then-fill loop never ended). Dig the whole roof out and
// the cell is a hole again.
static int surfaceH(int x, int y, int i) {
  const int h = ghAt(i);
  if (!s_room.on || !inShopRoom(x, y)) return h;
  // The lowest roof block left: the ceiling row, or above it once that is
  // dug, or the one block that roofs a stair step.
  int c = (int)s_room.topZ - 3;
  while (c < (int)s_room.topZ && c < MAX_H && !((g_solid[i] >> c) & 1u)) ++c;
  if (c <= h || c >= MAX_H || c >= (int)s_room.topZ) return h;
  int b, t;
  runAround(g_solid[i], c, b, t);
  return t;
}

uint8_t height(int x, int y) {
  return (uint8_t)surfaceH(x, y, idx(x, y));
}

bool isBedrock(int x, int y) {
  return smatOf(idx(x, y)) == B_BEDROCK;
}

// Material at z, with no solidity test: the step function first, then the soil
// profile the markers defer to.
//
// One function, because with the mask there is no distinction to make between
// the ground column and a run floating over it: a block is at a z, and z is all
// the depth anchor a soil profile needs.
static uint8_t matAtIdx(int i, int z) {
  // The floor of the world, under everything and answerable before the markers
  // are consulted: a player cannot place over it because it is never air, and
  // the soil profile below has nothing to say about a layer that is bedrock by
  // definition.
  if (z <= 0) return B_BEDROCK;

  const uint8_t m = markAt(i, z);
  if (m != M_DERIVE) return m;

  // Below the surface, material is a function of depth: the biome's own ground
  // on top, a band of dirt, then stone with ore seeded by position so a given
  // column always digs the same.
  //
  // Measured from g_surf, the height the generator left this column at, never
  // from the current height. See g_surf.
  const int depth = (int)g_surf[i] - 1 - z;
  if (depth <= 0) return smatOf(i);
  // The realms' ground has its own profile: the lava land is basalt as far as
  // anyone digs before the ores, lava and magma lie in basalt, water lies on
  // sand, ice on more ice.
  switch (smatOf(i)) {
    case B_BASALT: case B_MAGMA: case B_LAVA:
      if (depth <= 4) return B_BASALT;
      break;
    case B_WATER:
      if (depth <= 2) return B_SAND;
      break;
    case B_ICE:
      if (depth <= 2) return B_ICE;
      break;
    case B_SAND: case B_SNOW:
      if (s_windowed && depth == 1) return smatOf(i);   // two deep in a big world: a dune side is sand
      break;
    default: break;
  }
  if (depth == 1) return B_DIRT;
  // World coordinates, so ore in a big world belongs to the world cell and not
  // to whichever local cell the window happens to hold it in. Zero on Small.
  const int lx = i % W, ly = i / W;
  const int x = lx + s_colDX[lx], y = ly + s_rowDY[ly];
  // Diamond, before the ore bands and after the two depth branches above. Both
  // positions are load-bearing. After, because a column whose ground sits low
  // -- a desert floor, the bottom of a quarry -- has its surface and its dirt
  // layer inside the depth band, and answering diamond there would put it on
  // open ground and into g_cell's four-bit surface field, which has no room to
  // describe it. Before the ore bands, because it is the rarest thing here and
  // a band checked later can only ever be what the earlier ones did not claim.
  //
  // Its own lattice seed rather than a slice off the end of iron's range: one
  // field asked twice at the same point is not independent, and carving the
  // diamond band out of iron's would quietly thin the iron in exactly the
  // layers a player digs to for diamond.
  if (z <= DIAMOND_MAX_Z) {
    const uint32_t d = latticeu(x * 11 - z, y * 5 + z, 0x1D0B3u);
    if (d < DIAMOND_RARITY) return B_DIAMOND;
  }
  const uint32_t o = latticeu(x * 7 + z, y * 13 - z, 0x0C0A1u);
  if (o < 214748365u) return B_IRON;    // 0.050 of the range
  if (o < 794568365u) return B_COAL;    // 0.185
  return B_STONE;
}

Cell cellAt(int x, int y) {
  Cell c;
  const int i = idx(x, y);
  // The whole column in one 32-bit load. This call exists because five separate
  // cross-module questions per grid step is the largest line item in a frame;
  // the mask answers all the geometry ones at once, with no run list to copy
  // out and no cap on what it can describe.
  c.solid = g_solid[i];
  c.h     = (uint8_t)colHeight(c.solid);
  c.top   = c.h == 0 ? smatOf(i) : matAtIdx(i, c.h - 1);
  c.light = lightOf(i);
  c.surf  = g_surf[i];
  return c;
}

// The lowest floating run of a cell, under the name the rest of the codebase
// already uses for it. While the generator was the only thing making runs there
// was never more than one, so for every caller that predates the change this is
// the same answer it always got.
static inline void lowestFloat(int i, int& base, int& top) {
  const int h = surfaceH(i % W, i / W, i);
  const uint32_t above = (h >= MAX_H) ? 0u : (g_solid[i] & ~((1u << h) - 1u));
  if (!above) { base = top = 0; return; }
  base = __builtin_ctz(above);
  runAround(g_solid[i], base, base, top);
}

uint8_t slabBase(int x, int y) {
  int b, t; lowestFloat(idx(x, y), b, t);
  return (uint8_t)b;
}
uint8_t slabTop(int x, int y) {
  int b, t; lowestFloat(idx(x, y), b, t);
  return (uint8_t)t;
}
uint8_t slabMat(int x, int y) {
  const int i = idx(x, y);
  int b, t; lowestFloat(i, b, t);
  return t == 0 ? B_STONE : matAtIdx(i, t - 1);
}
bool hasSlab(int x, int y) { return slabTop(x, y) != 0; }

// Every floating run of a cell, ascending. `cap` is the caller's array size: a
// column's run count is unbounded, so the caller says how many it can take.
int runsAt(int x, int y, RunView* out, int cap) {
  if (cap <= 0) return 0;
  const int i = idx(x, y);
  int k = 0;
  for (int z = ghAt(i); z < MAX_H && k < cap; ) {
    if (!((g_solid[i] >> z) & 1u)) { ++z; continue; }
    int base, top;
    runAround(g_solid[i], z, base, top);
    out[k++] = { (uint8_t)base, (uint8_t)top, matAtIdx(i, top - 1) };
    z = top;
  }
  return k;
}

// True if the block at (x, y, z) is solid. One bit test -- the whole reason the
// refusals could go.
bool solidAt(int x, int y, int z) {
  if (z < 0) return true;                  // the base plane
  if (z >= MAX_H) return false;
  return ((g_solid[idx(x, y)] >> z) & 1u) != 0u;
}

// Material of whatever occupies (x, y, z). B_BEDROCK for air, matching matAt's
// convention for "nothing here".
uint8_t blockAt(int x, int y, int z) {
  if (z < 0 || z >= MAX_H) return B_BEDROCK;
  const int i = idx(x, y);
  if (!((g_solid[i] >> z) & 1u)) return B_BEDROCK;
  return matAtIdx(i, z);
}

static void setSlab(int x, int y, int base, int top, uint8_t mat) {
  if (isBedrock(x, y)) return;
  if (top > MAX_H) top = MAX_H;
  if (base < 0) base = 0;
  if (top <= base) return;
  const int i = idx(x, y);
  // Last call wins: any floating run this one overlaps is cleared whole before
  // it goes in. The generator leans on that -- placeTree lays its crown down in
  // layers over the same cells, and a house sets its eaves and then its roof.
  const int h = ghAt(i);
  for (int z = h; z < MAX_H; ) {
    if (!((g_solid[i] >> z) & 1u)) { ++z; continue; }
    int rb, rt;
    runAround(g_solid[i], z, rb, rt);
    z = rt;
    if (rb < top && rt > base) solidClear(i, rb, rt);
  }
  solidFill(i, base, top);
  markSetRange(i, base, top, mat);
}

void devSlab(int x, int y, int base, int top, uint8_t mat) {
  ColSnap sn;
  const int i = idx(x, y);
  if (s_windowed) snapCol(i, sn);
  setSlab(x, y, base, top, mat);
  if (s_windowed) noteCol(i, sn);
}

uint8_t topMat(int x, int y) {
  const int i = idx(x, y);
  const int h = surfaceH(x, y, i);           // over the shop: its roof's top
  return h == 0 ? smatOf(i) : matAtIdx(i, h - 1);
}

// Air reports the base plane, which is this file's convention for "nothing
// here" and what every caller tests against. There is one column, so matAt and
// blockAt give one answer.
uint8_t matAt(int x, int y, int z) {
  return blockAt(x, y, z);
}

// ---- biomes -----------------------------------------------------------------

// One extra octave of noise at a much longer wavelength than the terrain, so a
// biome is a region you walk across rather than a speckle.
static float biomeNoise(int x, int y) {
  return valueNoise(wrapX(x), wrapY(y), BIOME_PERIOD, g_seed ^ 0xB10E5u);
}

static uint8_t biomeOfNoise(float n) {
  if (n < 0.38f) return BIOME_DESERT;
  if (n > 0.66f) return BIOME_TUNDRA;
  return (n > 0.52f) ? BIOME_FOREST : BIOME_PLAINS;
}

// Local coordinates in, as everywhere else; a big world answers for the world
// cell the window holds there.
uint8_t kingdomAt(int x, int y) {
  if (!s_windowed) return KD_NONE;
  return bigKingdom(worldX(wrapX(x)), worldY(wrapY(y)));
}

uint8_t biomeAt(int x, int y) {
  if (s_windowed) return bigBiome(worldX(wrapX(x)), worldY(wrapY(y)));
  const float n = biomeNoise(x, y);
  if (n < 0.38f) return BIOME_DESERT;
  if (n > 0.66f) return BIOME_TUNDRA;
  return (n > 0.52f) ? BIOME_FOREST : BIOME_PLAINS;
}

static uint8_t surfaceOf(uint8_t biome) {
  switch (biome) {
    case BIOME_DESERT: return B_SAND;
    case BIOME_TUNDRA: return B_SNOW;
    default:           return B_GRASS;      // plains and forest share it
  }
}

// How hard the ground is allowed to climb here, as a fraction of the full
// range, and how much of the high octave goes into it.
//
// Continuous in the biome noise rather than switched on the enum: a step in
// amplitude at a biome edge is a cliff running the whole length of the border,
// and no amount of tuning the two sides hides it. So the thresholds above pick
// the *material*, which can change abruptly without looking wrong, and the
// numbers below pick the *shape*, which cannot.
//
// Roughness is the number that decides whether the map stays walkable. It is
// the weight on the octave three times finer than the terrain, so it is what
// puts a two-block step between one cell and the next — and STEP_UP is one. At
// roughness much past this, a fifth of the ground stops being reachable from
// spawn at all; the generator will happily build a castle you cannot walk to.
static void terrainShape(float bn, float& amp, float& rough) {
  if (bn < 0.38f) {                       // desert: long, smooth, low dunes
    amp   = 0.32f;
    rough = 0.12f;
  } else if (bn < 0.52f) {                // plains: lowland with outcrops
    const float t = (bn - 0.38f) * (1.0f / 0.14f);
    amp   = 0.32f + 0.20f * t;
    rough = 0.12f + 0.20f * t;
  } else if (bn < 0.66f) {                // forest: as plains, a touch rolling
    amp   = 0.58f;
    rough = 0.32f;
  } else {                                // tundra: peaks, and broken ones
    const float t = (bn - 0.66f) * (1.0f / 0.34f);
    amp   = 0.58f + 0.80f * t * t;
    rough = 0.32f + 0.22f * t;
  }
}

// ---- light ------------------------------------------------------------------

uint8_t light(int x, int y) {
  return lightOf(idx(x, y));
}

// The brightest light source anywhere in a column. Light is 2D, but a torch
// is not always the ground top: one on a bridge plank, an overhang, or left
// standing after the block under it was mined is the top of a floating run.
// Emitters come from markers (a placed torch, quarry lava) or, for the ground
// top only, the soil profile, so the marker list plus the ground top covers
// every case without asking each solid block for its material.
static uint8_t columnEmission(int i) {
  uint8_t e = emission(gtopAt(i));
  const uint32_t solid = g_solid[i];
  for (uint16_t n = g_mhead[i]; n != MARK_NIL; n = g_mark[n].next) {
    const uint8_t em = emission(g_mark[n].mat);
    if (em <= e) continue;
    const int base = (int)g_mark[n].base;
    const uint16_t nx = g_mark[n].next;
    const int top = (nx == MARK_NIL) ? MAX_H : (int)g_mark[nx].base;
    if (base >= top || base >= MAX_H) continue;
    const uint32_t span = ((top >= MAX_H) ? ~0u : ((1u << top) - 1u)) & ~((1u << base) - 1u);
    if (span & solid) e = em;
  }
  return e;
}

void rebuildLight() {
  for (int i = 0; i < W * H; ++i) setLight(i, 0);
  for (int y = 0; y < H; ++y) {
    for (int x = 0; x < W; ++x) {
      const uint8_t e = columnEmission(idx(x, y));
      if (!e) continue;
      // Splat a diamond rather than a circle: it costs a subtraction instead
      // of a square root and at this radius the two are indistinguishable.
      for (int dy = -LIGHT_MAX; dy <= LIGHT_MAX; ++dy) {
        for (int dx = -LIGHT_MAX; dx <= LIGHT_MAX; ++dx) {
          const int d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
          if (d > (int)e) continue;
          const int nx = x + dx, ny = y + dy;
          const uint8_t v = (uint8_t)((int)e - d);
          const int j = idx(nx, ny);
          if (v > lightOf(j)) setLight(j, v);
        }
      }
    }
  }
}

// ---- movement ---------------------------------------------------------------

uint8_t surfaceUnder(int x, int y, int fromZ) {
  const int i = idx(x, y);

  // A body may step up by STEP_UP and down by any amount, so every solid top
  // at or below that ceiling is a candidate and the highest one wins. The
  // ground column is one candidate; the top of each run is another, and that
  // is the whole of "you can stand on what you built".
  // The highest run top at or below the ceiling. Scanned down from the ceiling
  // rather than up through a list: the first solid block at or below `limit`
  // is the top block of the run a body would come to rest on, so its top is
  // one above it, and there is nothing to iterate.
  // A negative limit (a body below the base plane) has nothing under it but
  // the plane: shifting by it was undefined behavior (UBSan, soak test).
  const int limit = fromZ + STEP_UP;
  const uint32_t below = g_solid[i] & ((limit >= MAX_H) ? ~0u
                                       : (limit <= 0) ? 0u
                                       : ((1u << limit) - 1u));
  // No solid under the ceiling at all still leaves the base plane to stand on,
  // which is what a column dug out to nothing is.
  const int best = below ? (32 - __builtin_clz(below)) : 0;

  // ...and there has to be room to stand up on it. Without this a body walks
  // into a bridge pier and ends up inside the deck.
  //
  // Only the winning candidate is tested, not each in turn: a surface with
  // something pressed down on top of it is not somewhere to stand, and falling
  // through to the next one down would mean passing through whatever blocked
  // it.
  if (ceilingAbove(i, best) - best < HEADROOM) return NO_SURFACE;
  return (uint8_t)best;
}

bool canEnter(int fromZ, int x, int y) {
  return surfaceUnder(x, y, fromZ) != NO_SURFACE;
}

bool fits(int fromZ, float px, float py, float r) {
  const int x0 = (int)floorf(px - r), x1 = (int)floorf(px + r);
  const int y0 = (int)floorf(py - r), y1 = (int)floorf(py + r);
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x)
      if (!canEnter(fromZ, x, y)) return false;
  return true;
}

uint8_t groundAt(float px, float py, int fromZ) {
  const uint8_t sfc = surfaceUnder((int)floorf(px), (int)floorf(py), fromZ);
  // Nowhere to stand is not a height. Leaving the body where it was is the
  // only answer that does not teleport it, and fits() is what stops it getting
  // there in the first place.
  return sfc == NO_SURFACE ? (uint8_t)fromZ : sfc;
}

uint8_t groundAt(float px, float py) {
  return height((int)floorf(px), (int)floorf(py));
}

// ---- mining -----------------------------------------------------------------

// Merges any run that has come to rest directly on the ground column into it,
// There is no cell to normalise any more, and no room to run out of.
//
// The old model needed both: a solid could be described either as "column to 9"
// or as "column to 6 plus a run from 6", so every edit had to fold the two back
// together, and every edit that split a column had to ask first whether the
// cell had a spare node to describe the hole with. A mask has exactly one
// representation of a given solid, so there is nothing to fold, and clearing a
// bit cannot fail.

MineResult mine(int x, int y, int z, int effort,
                uint8_t& dropMat, uint8_t& dropBlocks) {
  x = wrapX(x); y = wrapY(y);   // the block in progress is kept by its cell
  if (isBedrock(x, y)) return MINE_NOTHING;
  const int i = idx(x, y);
  if (!solidAt(x, y, z)) return MINE_NOTHING;

  const uint8_t m = blockAt(x, y, z);
  const BlockInfo& bi = kInfo[m];
  if (bi.toughness == 0) return MINE_NOTHING;

  // There is no MINE_NO_ROOM, and its absence is the point of the whole model.
  // Taking a block out is one cleared bit. It cannot fail.

  if (x != s_mineX || y != s_mineY || z != s_mineZ) {
    s_mineX = x; s_mineY = y; s_mineZ = z; s_effort = 0;
  }
  const int acc = (int)s_effort + effort;
  if (acc < (int)bi.toughness) { s_effort = (uint16_t)acc; return MINE_PROGRESS; }

  dropMat    = m;
  dropBlocks = bi.dropBlocks;

  // The edit itself. Everything the old code did around this -- recomputing the
  // revealed material before the column moved, splitting a run in two, carrying
  // the upper piece's soil anchor across -- was bookkeeping the two-part
  // representation forced on it. Geometry is one bit and material is untouched,
  // so a mined block is exactly this:
  ColSnap sn;
  if (s_windowed) snapCol(i, sn);
  solidClear(i, z, z + 1);
  markNormalise(i);
  if (s_windowed) noteCol(i, sn);

  s_mineX = s_mineY = s_mineZ = -1;
  s_effort = 0;
  // Leaves are NOT swept here. Chopping the trunk out from under a crown used
  // to delete the whole crown on the spot; in Minecraft it stays, and so does
  // this one. See dropOrphanCanopy, which is now generator-only.
  if (emission(m)) rebuildLight();       // a torch just came down
  return MINE_BROKE;
}

// The old shape, kept because most callers mean "take the top block off this
// column" and should not have to work out which z that is.
bool mineTop(int x, int y, int effort,
             uint8_t& dropMat, uint8_t& dropBlocks) {
  const int h = surfaceH(x, y, idx(x, y));   // over the shop: its roof
  if (h == 0) return false;
  return mine(x, y, h - 1, effort, dropMat, dropBlocks) == MINE_BROKE;
}

void resetDamage(int x, int y, int z) {
  x = wrapX(x); y = wrapY(y);
  if (x == s_mineX && y == s_mineY && (z < 0 || z == s_mineZ)) {
    s_mineX = s_mineY = s_mineZ = -1;
    s_effort = 0;
  }
}
void resetDamage(int x, int y) { resetDamage(x, y, -1); }

uint8_t damage(int x, int y, int z) {
  x = wrapX(x); y = wrapY(y);
  if (x != s_mineX || y != s_mineY) return 0;
  if (z >= 0 && z != s_mineZ) return 0;
  if (!solidAt(x, y, s_mineZ)) return 0;
  const uint16_t t = kInfo[blockAt(x, y, s_mineZ)].toughness;
  if (t == 0) return 0;
  const uint32_t d = (uint32_t)s_effort * 255u / t;
  return (uint8_t)(d > 255 ? 255 : d);
}
uint8_t damage(int x, int y) { return damage(x, y, -1); }

bool standable(int x, int y) {
  // Over the shop room this is the ground over its roof (surfaceH), so
  // nothing spawns, wanders or lands inside the room.
  const int i = idx(x, y);
  const int h = surfaceH(x, y, i);
  return ceilingAbove(i, h) - h >= HEADROOM;
}

PlaceResult place(int x, int y, int z, uint8_t mat) {
  if (isBedrock(x, y)) return PLACE_REFUSED;
  if (z < 0 || z >= MAX_H) return PLACE_OCCUPIED;
  if (solidAt(x, y, z)) return PLACE_OCCUPIED;
  const int i = idx(x, y);

  // Nothing may be built on a light source. It is the Minecraft rule, and it
  // also keeps every emitter at the top of a run where rebuildLight can find it.
  if (z > 0 && emission(blockAt(x, y, z - 1))) return PLACE_REFUSED;

  // Geometry first, then material -- and the material is written for exactly
  // this one block. That second part matters below the natural surface: putting
  // a plank into a mined-out tunnel has to say "plank at z" AND "back to the
  // soil profile at z + 1", or the plank's material runs on up over untouched
  // ground. markSetRange writes both.
  //
  // The only way this fails is the marker pool being empty world-wide, which
  // takes thousands of distinct placements.
  // The bit goes down BEFORE the marker, and the order is load-bearing:
  // markSetRange normalises, and normalising drops any marker whose range holds
  // no solid block. Written the other way round the marker describes air for
  // the instant it exists, is collected on the spot, and the block comes out as
  // whatever the soil profile says instead of what was placed.
  ColSnap sn;
  if (s_windowed) snapCol(i, sn);
  solidFill(i, z, z + 1);
  if (!markSetRange(i, z, z + 1, mat)) { solidClear(i, z, z + 1); return PLACE_NO_ROOM; }
  if (s_windowed) noteCol(i, sn);

  if (emission(mat)) rebuildLight();
  return PLACE_OK;
}

// The old shape: put one block on top of this column.
bool place(int x, int y, uint8_t mat) {
  const int i = idx(x, y);
  const int h = surfaceH(x, y, i);           // over the shop: on its roof
  if (h >= MAX_H) return false;
  // Never build a floor up so close to something overhead that nothing can
  // stand between them, which would seal a body into a cell the movement rules
  // say is impossible to be in.
  if (ceilingAbove(i, h + 1) - (h + 1) < HEADROOM) return false;
  return place(x, y, h, mat) == PLACE_OK;
}

int explode(int cx, int cy, int radius) {
  int n = 0;
  const int r2 = radius * radius;
  for (int y = cy - radius; y <= cy + radius; ++y) {
    for (int x = cx - radius; x <= cx + radius; ++x) {
      const int dx = x - cx, dy = y - cy;
      const int d2 = dx * dx + dy * dy;
      if (d2 > r2 || isBedrock(x, y)) continue;
      const int i = idx(x, y);
      if (ghAt(i) == 0) continue;
      // Deepest at the centre, one block at the rim: a blast should leave a
      // crater, not a cylinder punched out of the ground.
      int take = radius - (int)(sqrtf((float)d2)) + 1;
      if (take > ghAt(i)) take = ghAt(i);
      if (take <= 0) continue;
      // No revealed-material dance: what is under the crater was already
      // whatever it was, and clearing bits does not change it.
      // Count what really came out: the bedrock layer never does, so a
      // column dug to the bottom gives one less than it was asked for.
      const int had = __builtin_popcount(g_solid[i]);
      ColSnap sn;
      if (s_windowed) snapCol(i, sn);
      solidClear(i, ghAt(i) - take, ghAt(i));
      markNormalise(i);
      if (s_windowed) noteCol(i, sn);
      n += had - __builtin_popcount(g_solid[i]);
    }
  }
  // A blast leaves whatever it did not reach standing, leaves included -- no
  // canopy sweep afterwards, or a creeper going off under a tree takes the
  // whole tree with it.
  if (n) { resetDamage(s_mineX, s_mineY); rebuildLight(); }
  return n;
}

int quenchLava(int cx, int cy, int radius) {
  int n = 0;
  const int r2 = radius * radius;
  for (int y = cy - radius; y <= cy + radius; ++y) {
    for (int x = cx - radius; x <= cx + radius; ++x) {
      const int dx = x - cx, dy = y - cy;
      if (dx * dx + dy * dy > r2 || isBedrock(x, y)) continue;
      const int i = idx(x, y);
      const int h = ghAt(i);
      if (h < 1 || gtopAt(i) != B_LAVA) continue;
      // Only the lava turns to stone. setCol rewrote the whole mask as a plain
      // stack of height h, which deleted every block built over the pool: a
      // bridge, a torch on it, a bed. The lava run is already solid in the
      // mask, so this is a material change and nothing else.
      int lo = h - 1;
      while (lo > 1 && matAtIdx(i, lo - 1) == B_LAVA) --lo;
      ColSnap sn;
      if (s_windowed) snapCol(i, sn);
      if (!markSetRange(i, lo, h, B_STONE)) continue;
      if (s_windowed) noteCol(i, sn);
      ++n;
    }
  }
  if (n) rebuildLight();
  return n;
}

// ---- picture frames -------------------------------------------------------------

uint64_t g_frameBloom = 0;
static Frame s_frames[FRAMES_MAX];
static int   s_frameN = 0;

static void rebuildFrameBloom() {
  g_frameBloom = 0;
  for (int i = 0; i < s_frameN; ++i)
    g_frameBloom |= frameBit(s_frames[i].x, s_frames[i].y);
}

int frameCount() { return s_frameN; }
const Frame& frame(int i) { return s_frames[i < 0 ? 0 : (i >= FRAMES_MAX ? FRAMES_MAX - 1 : i)]; }

int frameAt(int x, int y, int z, int side) {
  x = wrapX(x); y = wrapY(y);   // frames are kept by wrapped cell
  for (int i = 0; i < s_frameN; ++i) {
    const Frame& f = s_frames[i];
    if (f.x == x && f.y == y && f.z == z && f.side == side) return i;
  }
  return -1;
}

bool addFrame(int x, int y, int z, int side, uint16_t seq) {
  if (z < 0 || z >= MAX_H || side < 0 || side > 3) return false;
  x = wrapX(x); y = wrapY(y);
  int i = frameAt(x, y, z, side);
  if (i < 0) {
    // Frames parked outside a big world's window still hold their places.
    if (s_frameN + s_parkN >= FRAMES_MAX) return false;
    i = s_frameN++;
  }
  s_frames[i] = Frame{(int16_t)x, (int16_t)y, (uint8_t)z, (uint8_t)side, seq};
  rebuildFrameBloom();
  return true;
}

void removeFrame(int i) {
  if (i < 0 || i >= s_frameN) return;
  s_frames[i] = s_frames[--s_frameN];
  rebuildFrameBloom();
}

void clearFrames() {
  s_frameN = 0;
  g_frameBloom = 0;
}

int destroyAll() {
  int n = 0;
  for (int i = 0; i < W * H; ++i) {
    uint32_t m = g_solid[i];
    int c = 0;
    while (m) { m &= m - 1; ++c; }
    if (c > 1) n += c - 1;       // the bedrock course stays: it is the floor
  }
  for (int y = 0; y < H; ++y)
    for (int x = 0; x < W; ++x) setTerrain(x, y, 1, B_BEDROCK);
  s_room = ShopRoom{};           // the shop went with everything else
  s_mineX = s_mineY = s_mineZ = -1;
  s_effort = 0;
  // A big world is gone everywhere, not just in the window: every strip
  // regenerated from here on is the bedrock course too.
  if (s_windowed) windowDestroyed();
  rebuildLight();
  return n;
}

#include "world_window.inl"

// ---- live play on the PC ------------------------------------------------------
//
// Every array above in one block, in a fixed order, with a size header so a
// build whose world layout changed refuses the bytes instead of misreading
// them. The mining in progress is not kept: it starts over.

namespace {
constexpr uint32_t LIVE_MAGIC = 0x32574C44u;   // "DLW2": five bits of surface material
constexpr uint32_t LIVE_MAGIC_1 = 0x31574C44u; // "DLW1": four, the light above them

struct LivePart { void* p; size_t n; };

int liveParts(LivePart* out) {
  int k = 0;
  out[k++] = { g_solid, sizeof g_solid };
  out[k++] = { g_surf, sizeof g_surf };
  out[k++] = { g_cell, sizeof g_cell };
  out[k++] = { g_mark, sizeof g_mark };
  out[k++] = { g_mhead, sizeof g_mhead };
  out[k++] = { &g_freeMark, sizeof g_freeMark };
  out[k++] = { &g_seed, sizeof g_seed };
  out[k++] = { &s_vilX, sizeof s_vilX };
  out[k++] = { &s_vilY, sizeof s_vilY };
  out[k++] = { &s_town, sizeof s_town };
  out[k++] = { s_frames, sizeof s_frames };
  out[k++] = { &s_frameN, sizeof s_frameN };
  // A big world's window, its parked frames and its edits.
  out[k++] = { &s_windowed, sizeof s_windowed };
  out[k++] = { s_colDX, sizeof s_colDX };
  out[k++] = { s_rowDY, sizeof s_rowDY };
  out[k++] = { &s_size, sizeof s_size };
  out[k++] = { &s_lx0, sizeof s_lx0 };
  out[k++] = { &s_ly0, sizeof s_ly0 };
  out[k++] = { &s_wx0, sizeof s_wx0 };
  out[k++] = { &s_wy0, sizeof s_wy0 };
  out[k++] = { &s_destroyed, sizeof s_destroyed };
  out[k++] = { s_park, sizeof s_park };
  out[k++] = { &s_parkN, sizeof s_parkN };
  out[k++] = { s_editKey, sizeof s_editKey };
  out[k++] = { s_editVal, sizeof s_editVal };
  out[k++] = { &s_editN, sizeof s_editN };
  out[k++] = { &s_editDrop, sizeof s_editDrop };
  out[k++] = { &s_room, sizeof s_room };
  // Last, and optional on the way in: a save from before a big world had a
  // town ends at s_room (liveCheck, liveLoad).
  out[k++] = { &s_home, sizeof s_home };
  return k;
}
}  // namespace

size_t liveBytes() {
  LivePart p[40];
  const int k = liveParts(p);
  size_t n = 2 * sizeof(uint32_t);
  for (int i = 0; i < k; ++i) n += p[i].n;
  return n;
}

void liveSave(uint8_t* out) {
  LivePart p[40];
  const int k = liveParts(p);
  const uint32_t head[2] = { LIVE_MAGIC, (uint32_t)liveBytes() };
  memcpy(out, head, sizeof head);
  out += sizeof head;
  for (int i = 0; i < k; ++i) { memcpy(out, p[i].p, p[i].n); out += p[i].n; }
}

bool liveCheck(const uint8_t* in, size_t n) {
  uint32_t head[2];
  // This build's size, or the size before the town's home was added.
  if (!in || (n != liveBytes() && n != liveBytes() - sizeof s_home)) return false;
  memcpy(head, in, sizeof head);
  return (head[0] == LIVE_MAGIC || head[0] == LIVE_MAGIC_1) && head[1] == (uint32_t)n;
}

bool liveLoad(const uint8_t* in, size_t n) {
  if (!liveCheck(in, n)) return false;
  const bool old = n != liveBytes();
  uint32_t magic;
  memcpy(&magic, in, sizeof magic);
  in += 2 * sizeof(uint32_t);
  LivePart p[40];
  int k = liveParts(p);
  if (old) { --k; s_home = TownHome{}; }   // no town in a big world then
  for (int i = 0; i < k; ++i) { memcpy(p[i].p, in, p[i].n); in += p[i].n; }
  if (magic == LIVE_MAGIC_1) {
    // The old packing: material in the low four bits, light in the high four.
    for (int i = 0; i < W * H; ++i) {
      const uint8_t b = g_cell[i];
      g_cell[i] = (uint8_t)((b & 0x0Fu) | (uint8_t)((b >> 4) << LIGHT_SHIFT));
    }
  }
  if (s_frameN < 0 || s_frameN > FRAMES_MAX) s_frameN = 0;
  windowAfterLoad();
  townSync();
  rebuildFrameBloom();
  s_mineX = s_mineY = s_mineZ = -1;
  s_effort = 0;
  return true;
}

}  // namespace world
