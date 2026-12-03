// =============================================================================
//  ui.h — the screens and cards, and the pieces every screen is built from
//
//  Everything here draws through render's primitives, in logical 480 x 320
//  coordinates, into the same framebuffer as the 3D pass. docs/UI_SPEC.md is
//  the layout; the numbers below are its numbers. Every x and width is even
//  (the board stores every other column). The HUD lives in hud.h.
// =============================================================================
#pragma once

#include <stdint.h>

#include "game.h"
#include "render.h"

namespace ui {

// ---- theme (UI_SPEC 2.1) ----------------------------------------------------

namespace theme {
constexpr uint16_t BG         = render::pack(0x0a, 0x0a, 0x0a);
constexpr uint16_t PANEL      = render::pack(0x14, 0x14, 0x14);
constexpr uint16_t ROW        = render::pack(0x1a, 0x1a, 0x1a);
constexpr uint16_t ROW_ON     = render::pack(0x1e, 0x33, 0x1e);
constexpr uint16_t BORDER     = render::pack(0x2a, 0x2a, 0x2a);
constexpr uint16_t LINE       = render::pack(0x3a, 0x3a, 0x3a);
constexpr uint16_t FAINT      = render::pack(0x5a, 0x5a, 0x5a);
constexpr uint16_t GRAY       = render::pack(0x8a, 0x8a, 0x8a);
constexpr uint16_t GRAY_LT    = render::pack(0xb0, 0xb0, 0xb0);
constexpr uint16_t TEXT       = render::pack(0xd0, 0xd0, 0xd0);
constexpr uint16_t TEXT_HI    = render::pack(0xe0, 0xe0, 0xe0);
constexpr uint16_t GREEN_DK   = render::pack(0x2d, 0x5a, 0x2d);
constexpr uint16_t GREEN      = render::pack(0x5c, 0xb8, 0x5c);
constexpr uint16_t GREEN_GLOW = render::pack(0x7d, 0xcf, 0x7d);
constexpr uint16_t YELLOW     = render::pack(0xff, 0xe0, 0x66);
constexpr uint16_t SHADOW     = render::pack(0x00, 0x00, 0x00);
constexpr uint16_t COIN       = render::pack(0xec, 0xba, 0x38);
constexpr uint16_t COIN_HI    = render::pack(0xff, 0xf0, 0xaa);
constexpr uint16_t COIN_SH    = render::pack(0xb8, 0x82, 0x1e);
constexpr uint16_t COIN_ED    = render::pack(0x3c, 0x28, 0x0a);
}  // namespace theme

// ---- building blocks (UI_SPEC 2.2, 2.3) ---------------------------------------
//
// r is the corner: 4 (cards, rows, plates, selection frames), 2 (chips, cells,
// bars) or 0 (square). rows is 1 for an outline, 2 for a selection frame.
void roundRect(int x, int y, int w, int h, uint16_t c, int r = 4);
void roundDim(int x, int y, int w, int h, int keep, int r = 4);
void roundFrame(int x, int y, int w, int h, uint16_t c, int r = 4, int rows = 1);

// Triangles on 2 px columns. Right and left: h rows tall, h/2 wide. Up and
// down: w wide, w/2 + 2 rows tall. (x, y) is the top-left of the box.
void triRight(int x, int y, int h, uint16_t c);
void triLeft(int x, int y, int h, uint16_t c);
void triUp(int x, int y, int w, uint16_t c);
void triDown(int x, int y, int w, uint16_t c);

// A key cap, 20 tall, R2, label TEXT_HI. The labels "\x18\x19" (up/down) and
// "\x1B\x1A" (left/right), as hal::Caps spells the arrows, draw triangles.
// Returns the width; keyChipWidth measures without drawing.
int keyChip(int x, int y, const char* label);
int keyChipWidth(const char* label);

// Footer hints: [chip] action pairs, centred on cx. shadow for a backdrop or
// the 3D view behind them.
struct Hint { const char* key; const char* action; };
void hints(int cx, int y, const Hint* pairs, int n, bool shadow);

// A menu row, 28 tall. value is right-aligned ("On", "Off"); nullptr for none.
void menuRow(int x, int y, int w, const char* label, bool selected,
             const char* value = nullptr, bool enabled = true);

// A card: R4, PANEL fill, LINE outline, title centred at y+12 in GREEN_GLOW.
void card(int x, int y, int w, int h, const char* title = nullptr);

// The selection frame around a cell: a 2-row R4 frame in TEXT_HI. Pass the
// frame's own rectangle (2 px outside the cell on every side).
void selectionFrame(int x, int y, int w, int h);

// Any item (block, tool, shop item, ITEM_NONE for the heal) at 24 x 24.
// mul darkens it, 0..256 (110 for "cannot afford").
void cardIcon(int x, int y, uint8_t item, int mul = 256);

// The 12 x 12 points coin.
void coin(int x, int y);

// ---- screens ------------------------------------------------------------------

// The title's night backdrop (UI_SPEC 4.3), then dim(keep) over all of it when
// keep is below 256.
void titleBackdrop(int keep = 256);
// The logo, centred, top at y.
void logo(int y);

// Boot splash: the logo and the board name on BG, the whole picture at
// keep/256 of its light (the fade in).
void boot(const char* board, int keep);
constexpr uint32_t BOOT_STEP_MS = 80;    // per fade step: keep 64, 128, 192, 256
constexpr uint32_t BOOT_MS      = 1000;  // fade plus hold

// Loading: backdrop, logo, stage (nullptr: no stage line), bar, percent, and
// tip number tip (any value; it is wrapped).
void loading(int pct, const char* stage, int tip);
int  tipCount();

// The title. sel is the row the cursor is on: 0 Play, 1 Controls, 2 Credits.
// board is unused now (the boot splash shows it); kept so callers need no change.
void title(const char* board, uint32_t best, int sel);
constexpr int TITLE_ROWS = 3;
// Picks a new caption for the title, never the one showing; see ui.cpp.
void rerollSplash(uint32_t seed);
int  splashIndex();
void setSplashIndex(int i);

// Every binding the board has, from hal::caps(). Two columns, no scrolling.
// footer is unused (the hints are built from caps); kept for the callers.
// overWorld: true when opened from pause (the world behind it is already drawn).
void controlsCard(const char* footer, bool overWorld = false);

// The four credit lines over the dimmed backdrop.
void credits();
// The credits' second line, exactly, for the test that measures it.
extern const char* const kCreditLine;

void deathCard(const game::State& s, uint32_t best, bool isRecord);

// The 2x2 crafting card. footer is unused (hints come from caps).
void craftCard(const game::State& s, const char* footer);

// The recipe book. sel is the highlighted recipe; the list window follows it.
void recipeBook(const game::State& s, int sel, const char* footer);
constexpr int BOOK_ROWS = 6;

// The shop: a room of its own, items five to a row, a detail card under them.
constexpr int SHOP_TOP = 5;                       // items per row
constexpr int SHOP_Y = 34;                        // top of the first row
constexpr int SHOP_CELL_W = 80, SHOP_CELL_H = 76; // a cell; rows are 84 apart
void shopRoom();
void shopCard(const game::State& s, int sel, const char* footer);
// Where shop item i is drawn (the cell's top-left), for the cursor and a touch
// screen alike.
void shopCell(int i, int& x, int& y);
// What the shop says about one item: "Enter to buy", "Need 40 more points"...
const char* shopStatus(const game::State& s, uint8_t kind, char* buf, int n);

// The sign over the empty grid after the world ender, with its one button.
void goneCard();

// ---- menus ------------------------------------------------------------------

struct MenuItem {
  const char* label   = nullptr;
  const char* detail  = nullptr;   // unused by the new look; kept for callers
  bool        enabled = true;      // false: FAINT label, no marker
  const char* value   = nullptr;   // right-aligned value, "On" or "Off"
};

// A card with a title and rows (UI_SPEC 4.6 sizing). It renders and moves a
// cursor; the screen that opened it reads input and acts.
class Menu {
 public:
  static constexpr int MAX_ROWS = 7;

  void open(const char* title, const MenuItem* items, int count);
  void close() { items_ = nullptr; }
  bool isOpen() const { return items_ != nullptr; }

  void move(int delta);            // wraps at both ends
  int  index() const { return index_; }
  void setIndex(int i) { if (i >= 0 && i < count_) index_ = i; }

  // footer is unused (hints come from caps); kept for the callers.
  void draw(const char* footer) const;

 private:
  const char*     title_ = nullptr;
  const MenuItem* items_ = nullptr;
  int             count_ = 0;
  int             index_ = 0;
};

}  // namespace ui
