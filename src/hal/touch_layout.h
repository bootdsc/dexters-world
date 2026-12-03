// =============================================================================
//  touch_layout.h — where the board's touch buttons are, and what a finger does
//
//  Pure: no board library, so the host tests (test/test_touch) check the same
//  code the board runs. touch_ft6336 reads the controller's raw points,
//  toCanvas puts them on the 480x320 logical canvas, and a Tracker turns the
//  fingers into the buttons they hold this frame and the ones they landed on.
//  hal_cardputer.cpp feeds those into Buttons; touchpad.cpp draws the outlines.
//
//  The buttons are the browser pad's (web/shell.html), placed on the canvas
//  around what the HUD draws: the top band (rows 0..67), the crosshair, the
//  mining bar and the item name (the middle columns 160..319), the hearts
//  (from row 262) and the hotbar (from row 280) stay clear; in menus, the
//  menu card's columns 96..383 as well. Every x and width is even, as the
//  board stores every other column.
// =============================================================================
#pragma once

#include <stdint.h>

#include "../hud.h"   // ui::barSlotAt, the hotbar's own hit test

namespace touchpad {

// ---- orientation: the one place to change -----------------------------------
//
// How the controller's raw axes sit on the canvas. Applied in this order:
// swap trades raw x and y, then flipX mirrors left and right, then flipY
// mirrors top and bottom. The default is LovyanGFX's own transform for
// rotation 7 (swap, flip x, flip y) with the flip y taken out, because this
// panel is driven with SS clear (panel_st7796.hpp), which mirrors the picture
// top to bottom against LovyanGFX's own ST7796 setup. UNVERIFIED on the glass.
//
// To correct it, tap the four corners on the dev build and read the [tap]
// lines (raw and canvas point): a tap at the top left must print a canvas
// point near (0, 0).
//   - canvas x follows the finger up and down instead of across: flip swap
//   - left and right come out mirrored: flip flipX
//   - top and bottom come out mirrored: flip flipY
//
// Worked example with the default { swap, flipX }: raw (0, 0) swaps to (0, 0),
// scales to (0, 0), and flipX makes it (479, 0): the raw origin is the
// canvas's top right corner. Raw (319, 479) swaps to (479, 319), scales to
// (479, 319), flipX makes it (0, 319): the bottom left. test_touch checks both.
struct Orient {
  bool swap, flipX, flipY;
};
constexpr Orient ORIENT = { true, true, false };

// The controller's raw range: the panel's native portrait 320 x 480, the
// FT6336U's usual setting on a 3.5" module. UNVERIFIED on this unit.
constexpr int RAW_W = 320, RAW_H = 480;
constexpr int CANVAS_W = 480, CANVAS_H = 320;

// A raw controller point to the logical canvas, clamped onto it.
inline void toCanvas(int rx, int ry, const Orient& o, int& x, int& y) {
  if (rx < 0) rx = 0;
  if (rx > RAW_W - 1) rx = RAW_W - 1;
  if (ry < 0) ry = 0;
  if (ry > RAW_H - 1) ry = RAW_H - 1;
  int u = rx, v = ry, uw = RAW_W, vh = RAW_H;
  if (o.swap) { u = ry; v = rx; uw = RAW_H; vh = RAW_W; }
  x = u * CANVAS_W / uw;
  y = v * CANVAS_H / vh;
  if (x > CANVAS_W - 1) x = CANVAS_W - 1;
  if (y > CANVAS_H - 1) y = CANVAS_H - 1;
  if (o.flipX) x = CANVAS_W - 1 - x;
  if (o.flipY) y = CANVAS_H - 1 - y;
}

// ---- the buttons ------------------------------------------------------------

enum Btn : int {
  B_PAUSE, B_CMD, B_CRAFT, B_DROP,
  B_UP, B_LEFT, B_RIGHT, B_DOWN,
  B_LUP, B_LDOWN,
  B_MINE, B_BUILD, B_JUMP, B_OK,
  B_BACK,
  B_COUNT
};

constexpr uint16_t btnBit(int b) { return (uint16_t)(1u << b); }

struct Box {
  int8_t  btn;
  int16_t x, y, w, h;
};

// Play: PAUSE over CMD at the top left, CMD in the cross's top left corner as
// on the browser pad, the cross under them; CRAFT and DROP on PAUSE's row at
// the right, then LOOK, MINE and BUILD, JUMP and OK, row for row with the
// cross. Cells are 48 at a 52 pitch (about 7 mm on the 3.5" glass).
constexpr Box PLAY[] = {
  { B_PAUSE,   4,  74, 72, 28 },
  { B_CMD,     4, 106, 48, 48 },
  { B_UP,     56, 106, 48, 48 },
  { B_LEFT,    4, 158, 48, 48 },
  { B_RIGHT, 108, 158, 48, 48 },
  { B_DOWN,   56, 210, 48, 48 },
  { B_CRAFT, 336,  74, 68, 28 },
  { B_DROP,  408,  74, 68, 28 },
  { B_LUP,   336, 106, 68, 48 },
  { B_LDOWN, 408, 106, 68, 48 },
  { B_MINE,  336, 158, 68, 48 },
  { B_BUILD, 408, 158, 68, 48 },
  { B_JUMP,  336, 210, 68, 48 },
  { B_OK,    408, 210, 68, 48 },
};

// Menus: the cross moves the cursor, OK confirms, BACK goes one level up. The
// pause, craft and death cards fill columns 96..383, so these keep to the two
// gutters beside them: the cross on the left (UP, then LEFT and RIGHT, then
// DOWN), BACK at the top right and OK at the bottom right, where it is in play,
// with a row between them so a slip does not cancel. The wider cards
// (controls, recipes, shop, gone) still run under the gutters.
constexpr Box MENU[] = {
  { B_UP,      4,  74, 88, 56 },
  { B_LEFT,    4, 134, 42, 56 },
  { B_RIGHT,  50, 134, 42, 56 },
  { B_DOWN,    4, 194, 88, 56 },
  { B_BACK,  388,  74, 88, 56 },
  { B_OK,    388, 194, 88, 56 },
};

constexpr int PLAY_N = (int)(sizeof(PLAY) / sizeof(PLAY[0]));
constexpr int MENU_N = (int)(sizeof(MENU) / sizeof(MENU[0]));

inline const Box* layout(bool inPlay, int& n) {
  n = inPlay ? PLAY_N : MENU_N;
  return inPlay ? PLAY : MENU;
}

// A finger counts for a button out to half the 4 px gap round it, so every
// tap between two neighbors lands on one of them.
constexpr int HIT_PAD = 2;

// The button under canvas point (x, y), or -1.
inline int hit(int x, int y, bool inPlay) {
  int n;
  const Box* b = layout(inPlay, n);
  for (int i = 0; i < n; ++i) {
    if (x >= b[i].x - HIT_PAD && x < b[i].x + b[i].w + HIT_PAD &&
        y >= b[i].y - HIT_PAD && y < b[i].y + b[i].h + HIT_PAD)
      return b[i].btn;
  }
  return -1;
}

// ---- fingers ----------------------------------------------------------------
//
// The browser pad's rules: a finger presses the button it lands on; sliding
// moves the press to the button under it, and sliding off lets go. Only the
// landing types or opens the console, and CMD is never pressed by a slide.
// A landing on the hotbar picks that slot, as a tap on the browser's canvas
// does. The controller reports two fingers at most, so move and turn (or move
// and mine) work at once.

struct Point {
  int16_t x, y;   // canvas
  uint8_t id;     // the controller's touch ID, steady while the finger is down
};

struct Step {
  uint16_t held = 0;      // buttons under a finger this frame, btnBit(Btn)
  uint16_t landed = 0;    // buttons a finger first touched this frame
  uint8_t  slotPick = 0;  // 1..10 for a landing on the hotbar, else 0
  bool     landing = false;  // some finger touched down this frame, anywhere
  int8_t   landIdx = -1;     // which of this frame's points landed (the last, of two)
};

struct Tracker {
  struct Finger {
    bool    on = false;
    uint8_t id = 0;
    int8_t  btn = -1;
  };
  Finger   f[2];
  uint32_t taps = 0;   // landings since boot

  // p: this frame's points, n of them (0..2). Returns what they hold.
  Step step(const Point* p, int n, bool inPlay) {
    Step s;
    if (n < 0) n = 0;
    if (n > 2) n = 2;
    // Fingers still down, by ID; the rest have lifted and let go.
    int  match[2] = { -1, -1 };
    bool seen[2] = { false, false };
    for (int i = 0; i < n; ++i)
      for (int j = 0; j < 2; ++j)
        if (f[j].on && !seen[j] && f[j].id == p[i].id) { match[i] = j; seen[j] = true; break; }
    for (int j = 0; j < 2; ++j)
      if (!seen[j]) { f[j].on = false; f[j].btn = -1; }

    for (int i = 0; i < n; ++i) {
      int b = hit(p[i].x, p[i].y, inPlay);
      int k = match[i];
      if (k >= 0) {
        // A finger already down: the press follows it, except onto CMD.
        if (b == B_CMD && f[k].btn != B_CMD) b = -1;
        f[k].btn = (int8_t)b;
      } else {
        // A new finger.
        for (int j = 0; j < 2; ++j)
          if (!f[j].on) { k = j; break; }
        if (k < 0) continue;
        f[k].on = true;
        f[k].id = p[i].id;
        f[k].btn = (int8_t)b;
        ++taps;
        s.landing = true;
        s.landIdx = (int8_t)i;
        if (b >= 0) {
          s.landed |= btnBit(b);
        } else if (!s.slotPick) {
          const int slot = ui::barSlotAt(p[i].x, p[i].y);
          if (slot >= 0 && slot < 10) s.slotPick = (uint8_t)(slot + 1);
        }
      }
      if (f[k].btn >= 0) s.held |= btnBit(f[k].btn);
    }
    return s;
  }
};

}  // namespace touchpad
