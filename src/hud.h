// =============================================================================
//  hud.h — the in-play HUD and its overlays (docs/UI_SPEC.md sections 5 and 7)
//
//  Drawn after the 3D view, the hand and the particles, in logical pixels on
//  the 480x320 canvas on every build: every x and width is even, so the board
//  (every other column stored) and the browser show the same picture. Nothing
//  sits on an opaque plate: slots, the dial and the toast darken what is behind
//  them, and text over the view carries a shadow.
//
//  Calm state: the points, the crosshair and the hotbar. Everything else
//  appears only when it has news: hearts while hurt, chat while someone
//  speaks, the quest while one is taken, the compass once one is carried, a
//  toast for three seconds per milestone, the item name after a slot change.
// =============================================================================
#pragma once

#include <stdint.h>

#include "game.h"

namespace ui {

// ---- geometry, logical pixels -----------------------------------------------
//
// HUD_UNIT is kept for older callers (render/sprites.cpp scales topClear by
// it): the HUD lays out in logical pixels now, so it is 1 on every build.
constexpr int HUD_UNIT = 1;
constexpr int HUD_W    = 480;
constexpr int HUD_ROWS = 320;

// The hotbar: ten slots of 32 at a 36 pitch, centered, 6 rows off the bottom.
// Here rather than in hud.cpp so a touch screen hit-tests what the HUD draws.
constexpr int BAR_SLOT  = 32, BAR_GAP = 4;
constexpr int BAR_PITCH = BAR_SLOT + BAR_GAP;
constexpr int BAR_W     = game::SLOT_N * BAR_SLOT + (game::SLOT_N - 1) * BAR_GAP;
constexpr int BAR_X     = (HUD_W - BAR_W) / 2;           // 62
constexpr int BAR_Y     = HUD_ROWS - BAR_SLOT - 6;       // 282

// Hearts, 18 x 16 at a 20 pitch, over the bar's left end.
constexpr int HEART_X = BAR_X, HEART_Y = 262, HEART_W = 18, HEART_H = 16;
constexpr int HEART_PITCH = 20;

// Rows the hearts and the hotbar take at the bottom of the panel.
constexpr int HUD_H = HUD_ROWS - HEART_Y;

// The top band: chat at the top left, points at the top right, a line per
// LINE_STEP rows.
constexpr int TOP_Y = 6, LINE_STEP = 16;

// The touch hit test (UI_SPEC 5): slot i takes x from 60 + 36i to 95 + 36i
// and rows 280 to 319, so the 4 px gaps belong to a slot and every tap on the
// bar picks one. -1 off the bar.
inline int barSlotAt(int x, int y) {
  if (y < BAR_Y - 2 || y >= HUD_ROWS) return -1;
  const int rel = x - (BAR_X - BAR_GAP / 2);
  if (rel < 0 || rel >= game::SLOT_N * BAR_PITCH) return -1;
  return rel / BAR_PITCH;
}

// The rows the top band used on the last frame (chat, points, the quest line,
// the compass dial), so the speech bubbles over the villagers stay below it.
int topClear(const game::State& s);

// ---- drawing ----------------------------------------------------------------

// Everything but the crosshair. While the console is open the chat, points,
// quest, compass and toasts are left out (the console covers that band); the
// hotbar, hearts and the diagnostics plate stay.
void hud(const game::State& s);
// The craft and recipe cards (UI_SPEC 4.8, 4.9): hudStep before the card keeps
// the HUD's timers running and draws nothing; hudBar after it draws only the
// hearts and the hotbar, at full light over the card's dim.
void hudStep(const game::State& s);
void hudBar(const game::State& s);

// The crosshair on raycast::crosshairRow(), open in the middle, and the
// mining bar under it while the aimed block takes damage.
void crosshair(const game::State& s);

// Forgets every timer and queue: the item name, the hearts after a heal, the
// toasts, the milestones already seen, the diagnostics averages. Call at the
// start of every run, so a new world does not inherit the last one's toasts.
void hudReset();
// A hotbar count as drawn: digits up to 999, thousands as "1k".."9k", so the
// label stays inside its 28 px slot (UI_SPEC 4.3).
void countLabel(unsigned n, char* buf, int size);

// Queues the toast for milestone m (text and icon from the game). Milestones
// reached during play are queued by hud() itself; this is for anything that
// wants to show one directly, such as a test.
void toastMilestone(uint8_t m);

// ---- diagnostics (UI_SPEC 7) ------------------------------------------------
//
// The plate at the left edge: fps, draw ms, how long present() waited, field,
// tail rows, free heap, draw distance, averaged over 500 ms, and whether a touch
// controller answered. Off by default. The Settings card's Diagnostics row and
// the console's diag command call these. Defined
// here, not in hud.cpp, so code that only toggles the flag (the console
// commands, built into the host tests too) does not need the renderer.
inline bool& diagnosticsFlag() {
  static bool on = false;
  return on;
}
inline void setDiagnostics(bool on) { diagnosticsFlag() = on; }
inline bool diagnostics() { return diagnosticsFlag(); }

// ---- the minimap (DESIGN-v4 section 6) ----------------------------------------
//
// A 32 by 32 cell map of the land around the player in the corner, north up.
// Off by default; the Settings card's Minimap row turns it on (pref "map").
inline bool& minimapFlag() {
  static bool on = false;
  return on;
}
inline void setMinimap(bool on) { minimapFlag() = on; }
inline bool minimap() { return minimapFlag(); }

// ---- the world map (M in play; src/worldmap.inl) ------------------------------
//
// The whole screen, the world seen from above: pan, turn and zoom anywhere, an
// arrow where the player is and which way they face, and a ring as far as the
// view reaches. At the closest zoom T puts the player on the cell in the middle.
// The app keeps the view (MapView) and reads the keys; this only draws it.
constexpr int WMAP_W = 480, WMAP_H = 320;
constexpr int WMAP_TOP = 40, WMAP_BOTTOM = 280;   // the bands the words sit in
constexpr int WMAP_ZOOM_N = 7;                    // 1/8 to 8 pixels a cell, doubling
constexpr int WMAP_FIT = 160;                     // the widest zoom shows the world this big
struct MapView {
  float cx = 0.0f, cy = 0.0f;   // the world position in the middle of the screen
  float ang = 0.0f;             // turn in radians; 0 is north (-y) up
  int   zoom = 4;               // a level, 0 to WMAP_ZOOM_N - 1
  int   dist = 0;               // the draw distance setting, 0 for Auto
  float reach = 0.0f;           // how far the view reaches now, in cells: the ring
  const char* note = nullptr;   // one line over the keys, or none
};
float mapPpc(int zoom);         // pixels a cell at a zoom level
int   mapZoomMin();             // the widest level for this world's size
float mapPlayerX(const game::State& s);   // the player's world position
float mapPlayerY(const game::State& s);
// The secret shop's way in, as a world position: the middle of the cell in
// front of its glyph, where digging two blocks opens the stair. False when the
// world has no shop room.
bool  mapShop(float& wx, float& wy);
// The shop spawner's portal, if one is placed: the middle of its cell.
bool  mapPortal(const game::State& s, float& wx, float& wy);
void  worldMap(const game::State& s, const MapView& v);
const char* mapHint(bool touch, int line);   // the key lines along the bottom

}  // namespace ui
