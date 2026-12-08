// =============================================================================
//  render.h — the framebuffer, shading, and everything that touches a pixel
//
//  Every build draws one logical canvas of 480x320, the panel's own size, in
//  the panel's own byte order. What is STORED of it depends on the build (see
//  "the framebuffer model" below): the browser keeps all of it, the board
//  keeps every other column and one field of rows at a time. The cost of
//  owning the buffer is that M5GFX's drawing calls cannot be used on it, hence
//  the small primitive set below and the font in font5x7.h.
//
//  Order of a frame:
//    beginFrame   picks this frame's field (the board alternates them)
//    shadeFor     tables for this instant of the day
//    drawWorld    every column: sky gaps, walls, floors, the selection box
//    drawSky      sun, moon, stars into what the terrain left as sky
//    drawMobs, drawDrops, drawParticles   billboards, clipped per column
//    drawTool, drawHurt, then ui::*       the first-person layer and the HUD
//    present      hand it to the panel (render/frame.cpp)
//
//  The parts live in src/render/; render/internal.h is what they share.
// =============================================================================
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "game.h"
#include "raycast.h"

namespace render {

constexpr int W = raycast::VIEW_W;
constexpr int H = raycast::VIEW_H;

// The 2D layer (HUD, menus, cards) lays out at 240x160 whatever the view's
// scale; rect, text and the tile fills multiply by S. The 3D parts draw at
// W x H directly.
constexpr int S = raycast::VIEW_SCALE;
constexpr int UI_W = W / S;
constexpr int UI_H = H / S;

// The panel: the logical canvas, one to one.
constexpr int OUT_W = W;
constexpr int OUT_H = H;

// ---- the framebuffer model --------------------------------------------------
//
// Logical coordinates are panel pixels, 480x320, on every build. Storage:
//
//   DW_XSHIFT 1 (the board): every other logical column is stored, FB_W = 240.
//     Stored column c is logical column c << 1 and goes out doubled.
//   DW_FIELDS 1 (the board): interlaced. A frame draws only the logical rows of
//     one parity, the field, into FB_ROWS = 160 stored rows: stored row r is
//     logical row 2r + field(). The field alternates every frame, so the panel
//     holds a whole picture after two frames. 240 x 160 x 2 = 76.8 KB, the same
//     RAM as the old 240x160 framebuffer, and half the wire per frame.
//   Both 0 (the browser): all 480x320 stored, every row drawn every frame.
//
// Every write goes through colOf() and rowPtr(); a row outside the current
// field has no storage and is not drawn.
#ifndef DW_XSHIFT
#define DW_XSHIFT 1
#endif
#ifndef DW_FIELDS
#define DW_FIELDS 1
#endif
constexpr int XSHIFT  = DW_XSHIFT;
constexpr int YSHIFT  = DW_FIELDS ? 1 : 0;
constexpr int XSTEP   = 1 << XSHIFT;      // logical columns per stored column
constexpr int RSTEP   = 1 << YSHIFT;      // logical rows per stored row
constexpr int FB_W    = W >> XSHIFT;
constexpr int FB_ROWS = H >> YSHIFT;
static_assert(XSHIFT == 0 || XSHIFT == 1, "DW_XSHIFT is 0 or 1");

extern uint16_t* g_fb;
extern int       g_field;

// Advances the field on an interlaced build; a no-op otherwise. Call once at
// the start of every frame, before anything is drawn.
void beginFrame();
// Sets the field directly (tests, and the screenshot path). 0 or 1.
void setField(int f);
inline int field() { return g_field; }

// The stored column logical x lands in.
inline int colOf(int x) { return x >> XSHIFT; }
// The first stored logical column at or right of x.
inline int colUp(int x) { return (x + XSTEP - 1) & ~(XSTEP - 1); }
// Whether logical row y is in the current field (always, unless interlaced).
inline bool inField(int y) { return ((y ^ g_field) & YSHIFT) == 0; }
// The first logical row at or below y in the current field.
inline int fieldStart(int y) { return y + ((y ^ g_field) & YSHIFT); }
// The stored row of logical row y, or nullptr when y is not in this field.
// y must be on the canvas.
inline uint16_t* rowPtr(int y) {
  return inField(y) ? g_fb + (y >> YSHIFT) * FB_W : nullptr;
}
// The same without the field test, for a row already known to be in it.
inline uint16_t* rowAt(int y) { return g_fb + (y >> YSHIFT) * FB_W; }

// The walker's far stop. raycast::MAX_DIST_CEIL (40) on the host and in the
// browser; on the board the governor (render/governor.h) moves it between 10
// and 40, starting at 17. Clamped to 2..raycast::MAX_DIST_CAP. The fog follows
// it: shut one cell before the stop.
void  setMaxDist(float d);
float maxDist();
// The visible fog distance: maxDist() when no governor runs; under the
// governor it slides toward maxDist() by at most a quarter cell a frame.
float fogDist();
// While on, the governor leaves the stop where setMaxDist put it (the console's
// draw distance command).
void setDistOverride(bool on);
// scene::draw calls this on a live world frame: only those feed the governor.
void markWorldFrame();
bool distOverride();
// The governor's once-a-frame step (beginFrame calls it). A no-op unless built
// with DW_GOVERNOR (on by default on the board only).
void governorTick();

// Frame-cost counters, summed over every drawWorld since the last reset: grid
// cells the walker stepped through, spans painted, stored pixels those spans
// covered, and palette colours the spans shaded. Both cores add to them, a few
// adds a column.
struct DrawCounts { uint32_t frames, cells, spans, pixels, shades; };
DrawCounts drawCounts();
void resetDrawCounts();

// Frame timing on the board (zeros on the host): the period from one present()
// to the next, the drawing between them, present() itself, the tail and the
// field that went out.
struct FrameStats {
  uint32_t periodUs;
  uint32_t drawUs;
  uint32_t presentUs;
  uint16_t tailRows;
  uint8_t  field;
};
const FrameStats& frameStats();

// Packs to the panel's byte order. Every colour in the program goes through
// here, so nothing downstream has to think about endianness: native RGB565 is
// rrrrrggg gggbbbbb and the panel takes those two bytes the other way round.
constexpr uint16_t pack(uint8_t r, uint8_t g, uint8_t b) {
  const uint16_t v = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
  return (uint16_t)((v >> 8) | (v << 8));
}

// ---- memory and tasks -------------------------------------------------------

// The framebuffer (FB_W x FB_ROWS) and the two DMA strips the panel is fed from.
// Called first thing in setup, before the libraries fragment the heap.
bool reserve();

// The column worker on core 0 and the panel streamer beside it. Call once,
// after reserve(), from the task that will draw.
void startTasks();

// The frame tail: a copy of some stored rows of the last field sent, which is
// what lets the panel transfer run while the next field is drawn (see
// frame.cpp). Sized to whatever the heap can spare once everything else is up,
// leaving keepFree bytes for the libraries. Returns the rows it got,
// 0..FB_ROWS.
int claimTail(size_t keepFree);
// Exactly `rows` rows, or none if that much cannot be had. For the tests.
bool setTailRows(int rows);
int  tailRows();
// How many tail rows go to the bottom band (the HUD) before the rest go to the
// top (the sky). Re-allocates the tail at its current size. For the tests.
void setTailSplit(int bottomCap);

// 12-bit color, off unless built with -D DW_COLOR12=1, switchable while
// running (the dev build's 'o'): three bytes a pixel pair instead of four,
// dithered. Takes effect at the next present(). (The old alternate-lines cut
// is gone: interlaced fields are that, by design.)
void setColor12(bool on);
bool color12();
// Stored rows the last present() sent.
uint32_t rowsSent();

// ---- primitives, all writing to the buffer being built ----------------------

void fill(uint16_t c);
void rect(int x, int y, int w, int h, uint16_t c);
void frameRect(int x, int y, int w, int h, int t, uint16_t c);
void text(int x, int y, const char* s, uint16_t c, int scale = 1);
int  textWidth(const char* s, int scale = 1);
void textCentred(int cx, int y, const char* s, uint16_t c, int scale = 1);

// Logical pixels per unit for every primitive above and the tile fills
// below. S by default, so cards lay out at UI_W x UI_H on every build. The HUD
// sets HUD_UNIT while it draws: 1 in the browser, so it takes half the room and
// the 3D view gets the rest; 2 on the board, where a 1-unit glyph would be split
// across stored columns. Always set back to S afterwards. Every primitive maps
// a logical x to stored column x >> XSHIFT and writes only the field's rows.
constexpr int HUD_UNIT = XSHIFT ? 2 : 1;
void setUnit(int u);
int  unit();

// Darkens what is already there to keep/256 of itself: a see-through ground
// for HUD items instead of an opaque plate.
void dim(int x, int y, int w, int h, int keep);

// Text with a one-pixel dark shadow down and right, readable over sky and
// snow without a plate behind it.
void textShadow(int x, int y, const char* s, uint16_t c, int scale = 1);
// The same with a black ring all round, for text drawn over the open world.
void textOutline(int x, int y, const char* s, uint16_t c, int scale = 1);

// ---- block art outside the 3D pass ------------------------------------------
//
// The same 16x16 material art the walls are drawn from, for the UI. `top`
// picks the top-face tile where a material has one, `mul` is a 0..256
// darkening.

// One tile stretched to fill w x h. This is what a block preview is.
void stretchTex(int x, int y, int w, int h, uint8_t mat, bool top, int mul = 256);

// The tile repeated at `zoom` pixels per texel. This is what a background is.
void tileTex(int x, int y, int w, int h, uint8_t mat, bool top, int zoom,
             int mul = 256);

// ---- the 3D pass ------------------------------------------------------------

// Rebuilds the sky, ground and block shade tables for this instant of the
// day/night cycle. Must be called before drawWorld. horizon is the camera's,
// so the gradient shears with the pitch.
void shadeFor(float daylight, int horizon = raycast::HORIZON);

// Walks every screen column and paints it, and fills the per-column occlusion
// tables everything after it clips against. (selX, selY) is the column under
// the crosshair; its top block is drawn lit and outlined. (-1, -1) for none.
void drawWorld(const raycast::Camera& cam, int selX, int selY, int selZ);
// Before drawWorld: the occlusion edges for the sprites this frame draws.
void probeSprites(const game::State& s, const raycast::Camera& cam);
// Sun, moon and stars, into whatever the terrain left as sky.
void drawSky(const raycast::Camera& cam, float daylight);

// The camera is passed in rather than read from the state: the frame may be
// drawn from a shaken copy, and mobs have to shake with the world.
void drawMobs(const game::State& s, const raycast::Camera& cam);
void drawDrops(const game::State& s, const raycast::Camera& cam);
// The shop portal, standing where the spawner put it, while it is open.
void drawPortal(const game::State& s, const raycast::Camera& cam);
// The v4 toys: waystones, the pet rock, bubbles and balls (sprites_juice.inl).
void drawJuice(const game::State& s, const raycast::Camera& cam);
// The Glow juice: the light the player carries reaches seven cells, not two
// and a half. Set before drawWorld.
void setPlayerGlow(bool on);
// The secret shop room's goods on their stands and its pad, while the camera
// is inside it (version 4). The keeper is drawn with the mobs.
void drawShopRoom(const game::State& s, const raycast::Camera& cam);
// After the world ender the bedrock floor is drawn as a grid; a new run puts
// the stone back. Cheap to call every frame: it only works on a change.
void setWorldGone(bool gone);

// ---- particles --------------------------------------------------------------
//
// stepParticles advances them and is called only from the play screen;
// drawParticles paints and is called from every screen that shows the world,
// so a plume does not drift on while the game is paused.
void emit(const game::Spark& sp);
void stepParticles();
// Every particle gone: a new world starts with no debris from the last one.
void clearParticles();
int  liveParticles();   // how many are in flight (the host tests)
void drawParticles(const raycast::Camera& cam);

// The hand and whatever is in it, on the swing arc.
void drawTool(const game::State& s);
// The building guns' beam, muzzle to where the shot landed, for the few ticks
// after a shot. Drawn before drawTool so the gun covers its own muzzle.
void drawBeam(const game::State& s, const raycast::Camera& cam);
void drawHurt(const game::State& s);

// ---- pictures for the frames (work list E1) -----------------------------------
//
// The pictures the frames show, PIC_N square, three bytes a pixel, row by row.
// The build sets how many it holds with -D DW_PICTURE_SLOTS (web/build.py: 64;
// the board: none). With none, a frame shows the frame icon blown up. Frame i
// shows picture (its seq) modulo pictureCount(), so picking a new set of
// pictures reassigns every frame already hung.
constexpr int PIC_N = 64;
int  pictureSlots();
bool setPicture(int i, const uint8_t* rgb);   // false past pictureSlots()
void setPictureCount(int n);                  // clamped to pictureSlots()
int  pictureCount();
// Picture i's PIC_N * PIC_N * 3 bytes, as setPicture took them, for the
// browser's save file. nullptr past pictureCount().
const uint8_t* picture(int i);

// ---- output -----------------------------------------------------------------

// Hands the finished frame to the panel. Returns as soon as the framebuffer is
// free to draw the next one into, which with a full tail is almost at once.
void present();

// Blocks until everything presented is on the panel.
void flush();

// The buffer currently being built, FB_W x FB_ROWS in the panel's byte order:
// the current field only, on an interlaced build. The screenshot responder
// reads it between the last draw call and present().
const uint16_t* buildBuffer();

#ifdef DEV_SERIAL
// Per-stage frame cost, so tuning is driven by measurement.
extern uint32_t g_floorSpans, g_floorTall, g_floorPix, g_floorSeg;
extern uint32_t g_usWorld, g_usMobs, g_usSky, g_usSel, g_usShade;
// The output, from the drawing task's side: how long present() held it, how
// much of that was waiting for the previous frame's tail to finish, and how
// many framebuffer rows went to the panel (H when nothing could be skipped).
extern uint32_t g_usPresent, g_usWait, g_txRows;
// Walking the world against drawing it, in CPU cycles summed over both cores.
extern uint32_t g_cyCast, g_cyCols;
#endif

}  // namespace render
