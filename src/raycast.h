// =============================================================================
//  raycast.h — camera -> screen spans
//
//  Free of Arduino/M5GFX so the walker can be checked on the host (see
//  test/test_raycast) at camera positions no play session would reach.
//
//  A ray does not stop at the first solid cell: it keeps stepping outward, and
//  each cell it crosses contributes the side of its ground column (split into
//  one span per block so a stack reads as stacked cubes), the top of that
//  column, and — where the cell carries a slab — the slab's underside, side
//  and top as well.
//
//  Occlusion is a list of still-unpainted row ranges rather than a single
//  "topmost row painted so far". It has to be: with an overhang you can see the
//  ground, then a gap of sky under a bridge, then the bridge deck, so a
//  column's painted region is not one contiguous run. Every candidate span is
//  clipped against the open list, the pieces that land are emitted, and those
//  rows are removed. The walk stops when the list is empty, which is the
//  occlusion test and the early-out at once, and because the list does the
//  ordering nothing needs a depth sort.
// =============================================================================
#pragma once

#include <stdint.h>

namespace raycast {

// Panel geometry. Genuinely two lines: everything below is derived from them,
// so a different panel is these two numbers and nothing else. At 240 columns
// the derivations reproduce the values the game was hand-tuned at on the
// Cardputer's own 240x135 panel: PROJ 160, TILT 30, PITCH 310/250.
//
// 240x160 is half the 3.5" 480x320 panel in both axes, doubled on the way out
// (render/frame.cpp), so a cube stays a cube. 76,800 bytes of framebuffer; a
// full-resolution one would be four times that and the board has no PSRAM.
//
// VIEW_SCALE draws the same view at more pixels. It is 2 on every build since
// 2026-12-01: the logical canvas is the panel's own 480x320, and the board
// stores it at half the columns and one field of rows at a time (render.h,
// DW_XSHIFT and DW_FIELDS). Only pixel counts change with the scale; the
// field of view, the aim and the HUD layout do not. The 2D layer keeps laying
// out at 240x160 (render::UI_W, UI_H) and the primitives scale it.
#ifndef DW_VIEW_SCALE
#define DW_VIEW_SCALE 2
#endif
constexpr int VIEW_SCALE = DW_VIEW_SCALE;
constexpr int VIEW_W = 240 * VIEW_SCALE;
constexpr int VIEW_H = 160 * VIEW_SCALE;

// Half-width of the camera plane: tan(halfFov), so 0.75 is a ~73 degree
// horizontal field of view — wide, because peripheral vision is the only
// warning you get that something is coming for you. An angle, so it is the one
// projection constant a wider panel does not change: a wider panel shows the
// same field of view at more pixels per degree, which is the point.
constexpr float PLANE_LEN = 0.75f;

// Eye height above whatever surface the body is standing on. A little over one
// block, so a one-block step is waist height and a two-block wall is over your
// head — which is the whole reason to build one.
//
// Declared here rather than below the tilt because TILT is derived from it.
constexpr float EYE = 1.2f;

// Pixels per world unit at distance 1. Tied to the horizontal scale so a cube
// is square on screen: at 240 wide this is 160, at 320 wide it is 213.33.
//
// Getting this wrong does not look like a bug, it looks like a lens — cubes
// come out subtly oblong and nothing in the game says why. Hence derived.
constexpr float PROJ = (float)(VIEW_W / 2) / PLANE_LEN;

// How far ahead the crosshair meets flat ground at rest, in cells. This is the
// number that was actually tuned; TILT is what falls out of it. Steeper (fewer
// cells) puts the target closer but eats the sky a six-block tower has to show
// against; shallower pushes it out of reach.
constexpr float AIM_CELLS = 6.4f;

// The camera's resting downward tilt, as the horizon's offset from the middle
// of the panel, in pixels. A board with only four buttons never leaves this
// value; boards with keys to spare shear away from it (see Camera::horizon).
//
// EYE * PROJ / TILT is the reach above, solved for TILT. It has to scale with
// PROJ: a taller panel at a fixed tilt aims at the same screen row, which is a
// different place on the ground.
constexpr int TILT = (int)(EYE * PROJ / AIM_CELLS + 0.5f);
constexpr int HORIZON = VIEW_H / 2 - TILT;

// How far the horizon may shear from its resting place, in pixels.
//
// Pitch is a y-shear, so "straight up" is not a thing this projection can
// reach: the slope through a screen row is (VIEW_H/2 - horizon) / PROJ, and
// vertical is that slope going to infinity. So the limit is an angle — about 60
// degrees either side of level, slope 1.75 — and the pixel count it comes to
// scales with PROJ: 280 at 240 wide, 373 at 320.
constexpr float PITCH_SLOPE = 1.75f;
constexpr int   PITCH_SHEAR = (int)(PITCH_SLOPE * PROJ + 0.5f);

// Two limits and not one, because the rest pose is not level: HORIZON already
// carries TILT pixels of downward tilt, so these are symmetric about level
// rather than about the rest pose, which is what the control has to feel like.
// Level sits at VIEW_H/2, which is HORIZON + TILT, so the shear either side of
// the rest pose is the shear either side of level, plus or minus TILT.
//
// At 240x135: 310 and 250. At 320x240: 413 and 333.
constexpr int PITCH_UP   = PITCH_SHEAR + TILT;
constexpr int PITCH_DOWN = PITCH_SHEAR - TILT;


// The aim ray is the ray through the middle of the panel, so the crosshair sits
// dead centre. The slope is derived from the horizon rather than fixed: shear
// the horizon and the ray through the panel's centre tilts with it, keeping
// reticle and aim in agreement.
constexpr float AIM_SLOPE = (float)TILT / PROJ;
constexpr float slopeFor(int horizon) {
  return (float)(VIEW_H / 2 - horizon) / PROJ;
}

// The walker's far stop. The fog follows it (render shade.cpp): fully shut one
// cell before the stop, so a span past that is exactly the fog colour the
// background already holds and the edge never shows.
//
// MAX_DIST is where the board starts; the frame-time governor
// (render/governor.h) moves the stop between GOV_FLOOR and MAX_DIST_CEIL.
// Without the governor (host, browser) the stop is fixed at MAX_DIST_CEIL.
// render::setMaxDist clamps anything to 2..MAX_DIST_CAP: the console's dist
// and the Settings row. 64 on the board; 512 in the browser and on the host,
// where past the big worlds' 96-cell window the rays read the far terrain
// (world::farGround).
constexpr float MAX_DIST      = 17.0f;
constexpr float MAX_DIST_CEIL = 40.0f;
#if defined(ESP_PLATFORM)
constexpr float MAX_DIST_CAP  = 64.0f;
#else
constexpr float MAX_DIST_CAP  = 512.0f;
#endif
#ifndef DW_GOVERNOR
#if defined(ESP_PLATFORM)
#define DW_GOVERNOR 1
#else
#define DW_GOVERNOR 0
#endif
#endif
extern float g_maxDist;
// Grid steps a column may take, per cell of distance: 72 at the old 17 cells.
// The cap scales with the stop (castColumn), so a farther stop is not cut short.
constexpr float STEPS_PER_CELL = 72.0f / 17.0f;
constexpr int   MAX_STEPS = (int)(MAX_DIST_CAP * STEPS_PER_CELL) + 1;
// A column is 135 rows, so this cannot be reached by geometry that tiles the
// panel — but a stack thirty-two blocks tall seen edge-on emits one span per
// block, and several such stacks along one ray can. The walker stops early at
// MAX_SPANS - 12 and the clipper drops the rest, so overflow costs far detail
// rather than correctness; this is set well clear of it instead.
constexpr int   MAX_SPANS = 112;

// Distance buckets recorded per column for sprite occlusion. See castColumn.
//
// The COUNT is expensive and the EDGES are free: render/ keeps three
// [FB_W][ZBUCKETS] uint16_t arrays, so every added bucket is 1.4 KB of
// internal RAM, which is frame tail the panel output cannot have. So the
// buckets widen with distance rather than multiplying: bucket k starts at
// 1.5 k + b k^2 cells, b chosen so a thirteenth edge would sit on the
// ceiling. At 40 cells the edges are 0, 1.7, 3.6, 6.0, 8.7, 11.8, 15.2,
// 19.0, 23.1, 27.6, 32.4, 37.6: a near mob is still clipped against walls
// within 2 cells of it, where a wrong draw is big; a far one within 5, where
// it is a few pixels (2026-12-02; uniform 28/12 = 2.33-cell buckets before).
//
// Those are the backbone. Each frame the sprites about to be drawn move up to
// ZB_PROBES of edges 1..ZBUCKETS-2 to just in front of themselves
// (setZbucketProbes, before the world pass), so a sprite's sample holds
// everything in front of it but its own last 1/64 cell: a wall in the cell in
// front of a mob is in the mob's sample, wherever the backbone edges fall. The
// walker takes each sample at its edge, the part of the cell crossing the edge
// that is in front of it included (castColumn). Edge 0 stays at 0 and the
// last edge stays on the backbone (the sky reads it).
//
// A true per-pixel depth buffer would be 31 KB and this board does not have it.
constexpr int   ZBUCKETS = 12;
constexpr int   ZB_PROBES = ZBUCKETS - 2;
constexpr float ZB_A = 1.5f;
constexpr float ZB_B = (MAX_DIST_CEIL - ZB_A * (float)ZBUCKETS)
                     / (float)(ZBUCKETS * ZBUCKETS);
// How far in front of a sprite its probe edge sits: past float noise in the
// depth, and short of anything that could stand between the edge and it.
constexpr float ZB_PROBE_BACK = 1.0f / 64.0f;
// Backbone edge k, in cells along the view axis.
constexpr float zbucketBase(int k) { return ZB_A * (float)k + ZB_B * (float)(k * k); }
// This frame's edges, ascending, and PROJ / edge for each (0 for edge 0).
extern float g_zEdge[ZBUCKETS];
extern float g_zInv[ZBUCKETS];
// Where bucket k starts this frame.
inline float zbucketEdge(int k) { return g_zEdge[k]; }
// The bucket a depth falls in: the last one whose edge is at or before it.
inline int zbucketOf(float d) {
  int k = 0;
  while (k + 1 < ZBUCKETS && g_zEdge[k + 1] <= d) ++k;
  return k;
}
// Sets this frame's edges from the depths of the sprites to be drawn (any
// order, any count): the nearest ZB_PROBES distinct ones each take a probe
// edge ZB_PROBE_BACK in front of them, in the slot of the nearest backbone
// edge still free. A depth whose probe falls outside the open buckets, and
// any past ZB_PROBES, uses the backbone. nullptr or 0 is the backbone alone.
void setZbucketProbes(const float* depths, int n);

enum Face : uint8_t { F_NS = 0, F_EW = 1, F_TOP = 2, F_BOT = 3, F_COUNT = 4 };

// A span whose mat is MAT_FRAME + i is the picture in world::frame(i), not a
// block material: the renderer paints it from the picture instead of a
// texture. Always one block tall (cap 1), never merged with its neighbours.
constexpr uint8_t MAT_FRAME = 0xE0;
constexpr bool isFrameMat(uint8_t mat) { return mat >= MAT_FRAME; }

// Still-unpainted rows, kept sorted and disjoint. Six is well past what the
// terrain generator can produce along one ray — a column would need three
// separate overhangs stacked over it — and the clipper degrades by keeping the
// larger fragment rather than by corrupting the list.
constexpr int MAX_OPEN = 6;
struct OpenSpan { int16_t y0, y1; };

// A span's distance in 8.8 cells. 16 bits on the board, where the far stop is
// 64 cells and the span array sits on a small task stack; 32 in the browser,
// whose 512-cell stop is past what 16 bits hold (256 cells).
#if defined(ESP_PLATFORM)
typedef uint16_t DistQ8;
#else
typedef uint32_t DistQ8;
#endif

struct Span {
  int16_t  y0, y1;    // screen rows [y0, y1), already clipped to the panel
  DistQ8   distQ8;    // 8.8 fixed distance, for the shade band
  uint8_t  mat;       // world::Block
  uint8_t  face;      // Face — drives which of the three shade tables is used
  uint8_t  sel;       // 1 = this span belongs to the block the crosshair is on
  uint8_t  tint;      // 0 or 1: a per-block shade wobble, so faces are not flat
  // 0 = a flat face (top, underside): no texture, no rules.
  // 1 = a vertical face exactly one block tall: rule its two ends.
  // 2 = a vertical face covering SEVERAL blocks, merged into one span. The
  //     renderer has to find the block boundaries inside it, which it does off
  //     the texture coordinate — v wraps once a block by construction.
  uint8_t  cap;
  uint8_t  lit;       // torch light on this column, 0..world::LIGHT_MAX

  // Where across the face this column landed, 0..255. Constant for a whole
  // span, because a vertical face seen from a fixed camera column is hit at one
  // horizontal position — which is what makes surface texture cheap here: the
  // renderer needs no interpolation across the span, only down it.
  uint8_t  u;

  // ...and how far down the face it starts, with how much of the texture each
  // screen row covers. Zero on faces that take the flat path.
  //
  // Q12 — texels times 4096 — and the twelve is load-bearing twice over.
  //
  // It must not be 8.8. The step is texels per screen row, TEX_N * dNear /
  // PROJ, so it SHRINKS as the player approaches: a quarter-cell away it is
  // 6.4, which 8.8 rounds to 6. Neighbouring columns of one flat wall sit at
  // slightly different dNear, round to different integers, and disagree about
  // vertical scale by up to a sixth — which walks a brick course several rows
  // up or down between one column and the next. Measured as rows of stagger on
  // a wall 0.3 cells away and 35 degrees off square: 9.0 at 8.8, 1.34 here.
  // The remainder is not precision and cannot be removed; neighbouring columns
  // of an oblique wall genuinely are at different distances.
  //
  // And TEX_N << 12 is 65536 exactly, so a uint16 start wraps at precisely one
  // tile. The wrap IS the modulo; no masking, and no width to overflow.
  uint16_t vStartQ12;
  uint16_t vStepQ12;

  // For a top face: the world height of the surface being looked down on.
  // A floor's texture coordinates are a function of how far the ray has
  // travelled when it reaches each row, and that distance falls out of this
  // height and the row — see render/world_pass.cpp. Zero on every other face.
  uint8_t  zTop;
};

struct Camera {
  float px, py;             // position, in grid cells
  float z;                  // eye height, absolute world units
  float dx, dy;             // unit direction
  float planeX, planeY;     // camera plane, perpendicular to dir, length PLANE_LEN

  // Looking up and down is a y-shear, not a rotation: every row simply projects
  // further from a horizon that has moved. That is what makes it nearly free,
  // and why the world does not distort when you look up.
  //
  // Default member initialisers, so a Camera built without naming these is the
  // fixed-tilt camera a board with no keys to spare for pitch will use.
  int16_t horizon = HORIZON;
  float   aimSlope = AIM_SLOPE;
};

// Points the camera at a horizon row, keeping the aim ray through the centre
// of the panel. The two always move together; nothing should set either alone.
void setPitch(Camera& cam, int horizon);

// Screen row the aim ray projects to. Constant at any pitch: the aim slope is
// defined as whatever puts the ray through the middle of the panel, so the
// reticle never moves and the world moves under it.
constexpr int crosshairRow() { return HORIZON + (int)(AIM_SLOPE * PROJ); }

void setAngle(Camera& cam, float angle);
void init();

// What a walked column leaves behind besides its spans.
struct ColumnResult {
  // Rows nothing was painted into. The renderer fills these with sky; there
  // may be more than one, which is precisely what an overhang looks like.
  OpenSpan open[MAX_OPEN];
  int      nOpen;

  // limit[k] is the topmost row covered by *ground* geometry nearer than
  // zbucketEdge(k) cells: every cell before the edge, and the part of the cell
  // crossing it that is in front of it. A heightmap's ground covers its rows
  // down to the bottom of the panel, so every row from limit[k] down is behind
  // something nearer than the edge: what a billboard clips against. Slabs are
  // excluded deliberately: a mob stands on the floor, so letting a bridge deck
  // overhead into this number would clip mobs that are plainly visible
  // underneath it.
  uint16_t limit[ZBUCKETS];

  // ...but a deck between the camera and a mob does hide the part of it behind
  // the deck, and a single topmost row cannot say that. So slabs in cells
  // wholly before each edge contribute their own band: rows [slabHi, slabLo).
  // A mob row inside that band is behind a slab and must not be drawn. Empty is
  // encoded as hi > lo, which makes the test fail for every row without a
  // special case.
  uint16_t slabHi[ZBUCKETS];
  uint16_t slabLo[ZBUCKETS];

  // Grid cells the walker stepped through for this column: the frame-cost
  // counters (render::drawCounts) add these up.
  uint16_t cells;

  // The rows this column actually painted of the selected block, merged across
  // every face of it, and the material they were made of.
  //
  // One extent per column rather than a mark per span: a selected block emits a
  // side span per stacked block plus a top face, and outlining each separately
  // draws rules through the middle of the thing it is meant to be framing.
  // Merging first also gets the vertical edges, which a span cannot — a column
  // cannot see its neighbours, and its neighbours are on the other core.
  //
  // Empty is encoded as selY0 >= selY1.
  int16_t  selY0, selY1;

  // The same block's extent *before* the clipper saw it. The visible extent
  // alone cannot tell an edge of the block from an edge of whatever is standing
  // in front of it, and drawing a rule along the latter puts a line in mid-air.
  // A boundary is a real block edge only where the two extents agree.
  int16_t  selGeoY0, selGeoY1;
};

// What the crosshair is on. Placing a block *against a face* needs to know
// which face and which block owns it, so this names a block rather than a
// column.
struct Hit {
  int16_t x, y, z;      // the block the ray struck
  uint8_t face;         // which of its faces: F_NS, F_EW, F_TOP, F_BOT
  int8_t  nx, ny, nz;   // that face's outward normal, so a block placed against
                        // it goes at (x + nx, y + ny, z + nz)
  float   dist;         // distance from the eye along the ray, the same measure
                        // pick()'s maxDist is given in
};

// Walks screen column x and writes its spans front to back. Returns the count.
// (selX, selY, selZ) is the block the crosshair is on; its spans come back with
// sel set, so the player can see what they are about to mine. Pass (-1, -1, -1)
// for no selection.
int castColumn(const Camera& cam, int x, int selX, int selY, int selZ,
               Span* out, ColumnResult& res);

// The crosshair ray. Returns the column it lands on and whether it came down
// on the top of that column rather than running into its side.
bool pick(const Camera& cam, float maxDist, Hit& hit);

}  // namespace raycast
