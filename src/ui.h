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

#include "fight.h"
#include "cloud.h"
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
// files: the page can hand the player a save file (the browser), so "Load
// game" shows under Play and the rows count from titleItems.
void title(const char* board, uint32_t best, int sel, bool files = false);
constexpr int TITLE_ROWS = 4;
// The title's rows in the order drawn, a TitleRow each; returns how many:
// TITLE_ROWS, and one more with files.
enum TitleRow : uint8_t { TR_PLAY, TR_CONTROLS, TR_CREDITS, TR_LOAD, TR_FIGHT };
constexpr int TITLE_ROWS_MAX = 5;
int titleItems(uint8_t* rows, bool files = false);
// The fight mode (fight.h, fight_view.inl): the whole screen, drawn from its
// state. best is the most opponents beaten in one run before this one; paused
// puts the moves list over it. fightHint is a key line along the bottom, and
// fightMoves writes the moves list for the punch and kick keys' names.
void fightScreen(const fight::State& s, uint32_t best, bool paused);
// The cloud kingdom's gate game (cloud.h, cloud_view.inl): the whole screen.
void cloudScreen(const cloud::State& s, uint32_t best);
const char* fightHint(bool touch, int line);
int  fightMoves(char lines[][48], int max, const char* punch, const char* kick);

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
// Its width as drawn: the font's own space is 8 px, the credit line's word gaps
// are 6, which brings 464 px down to 454 (UI_SPEC 4.5 allows 456).
int creditLineWidth();

void deathCard(const game::State& s, uint32_t best, bool isRecord);

// The 2x2 crafting card. footer is unused (hints come from caps).
void craftCard(const game::State& s, const char* footer);

// The recipe book. sel is the highlighted recipe; the list window follows it.
void recipeBook(const game::State& s, int sel, const char* footer);
constexpr int BOOK_ROWS = 6;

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
  static constexpr int MAX_ROWS = 8;   // 8 rows draw a little tighter

  void open(const char* title, const MenuItem* items, int count);
  void close() { items_ = nullptr; }
  bool isOpen() const { return items_ != nullptr; }

  void move(int delta);            // wraps at both ends
  int  index() const { return index_; }
  void setIndex(int i) { if (i >= 0 && i < count_) index_ = i; }

  // footer is unused (hints come from caps); kept for the callers.
  void draw(const char* footer) const;

  // The footer's pairs, kept by pointer. open() puts back the default,
  // [up/down] move, [Enter] choose.
  void setHints(const Hint* pairs, int n) { hints_ = pairs; hintN_ = n; }

 private:
  const char*     title_ = nullptr;
  const MenuItem* items_ = nullptr;
  int             count_ = 0;
  int             index_ = 0;
  const Hint*     hints_ = nullptr;
  int             hintN_ = 0;
};

// ---- the pause card and the Settings card (UI_SPEC 4.6, 4.6a) ------------------
//
// The rows are built here rather than in app.cpp so the host tests draw and
// press the very rows the game shows. Each builder fills items and, beside
// each, what the row is (a PauseRow or a SettingRow), and returns the count.

enum PauseRow : uint8_t { PR_RESUME, PR_SETTINGS, PR_MOD, PR_CONTROLS, PR_NEW, PR_QUIT,
                          PR_SAVE, PR_LOAD };
constexpr int PAUSE_ROWS = 6;
// files: the page can hand the player a save file (the browser), so "Save
// game" and "Load game" show under Resume: Menu::MAX_ROWS rows in all.
int pauseItems(MenuItem* items, uint8_t* rows, bool files = false);

// Draw distance: 0 is Auto (the frame-time governor on the board, the full
// stop in the browser), the rest fixed stops in cells, the console's dist.
// The browser goes on to 512; the board stops at 40, its governor's ceiling.
// DIST_DEFAULT is what a player who has never set it gets: 360 in the
// browser (the owner's choice, 2026-12-11), Auto on the board.
#if defined(ESP_PLATFORM)
constexpr int DIST_STEP_N = 8;
constexpr int DIST_DEFAULT = 0;
#else
constexpr int DIST_STEP_N = 16;
constexpr int DIST_DEFAULT = 360;
#endif
int distStepAt(int i);                  // 0, 12, 16, 20, 24, 28, 32, 40, then 48, 64, 96, 128
// One step from d along that list: delta -1 or +1. Stops at both ends unless
// wrap. A value between steps (the console's dist 18) steps to its neighbor.
int distStep(int d, int delta, bool wrap);

// Turn speed: three steps, the middle one the game's own rate.
constexpr int TURN_STEP_N = 3, TURN_NORMAL = 1;
float turnScale(int i);                 // the factor on the turn tune's default
int   turnStep(int i, int delta, bool wrap);

enum SettingRow : uint8_t { SR_SOUND, SR_MUSIC, SR_DIST, SR_TURN, SR_DIAG, SR_PICTURES,
                            SR_OWN_MUSIC, SR_BACK, SR_MINIMAP };
// What the Settings card shows. dist in cells, 0 for Auto; turn an index below
// TURN_STEP_N. showDiag: a dev build (the Diagnostics row). files: the page can
// open the player's own files (the browser), so the two rows for them show.
struct SettingsView {
  bool sound = true, music = true;
  int  dist = 0;
  int  turn = TURN_NORMAL;
  bool showDiag = false, diag = false;
  bool map = false;                // the corner minimap
  bool files = false;
  int  pictures = 0, tracks = 0;
};
// At most Menu::MAX_ROWS rows: the Diagnostics row gives way to the file rows
// in a build that has both, which none does today.
int settingsItems(const SettingsView& v, MenuItem* items, uint8_t* rows);
// The Settings card's footer for the selected row: [up/down] move, then
// [left/right] change on a row with a value, [OK] choose on the others.
const Hint* settingsHints(uint8_t row, int* n);

// One press on a Settings row: step -1 or +1 for left or right, 0 for none;
// confirm for OK. Left and right stop at the ends; OK toggles, opens, or steps
// a value forward and round to the start. A value row changes v in place and
// answers SA_CHANGED; the app compares and applies (saves, sound, renderer).
enum SettingAct : uint8_t { SA_NONE, SA_CHANGED, SA_PICK_PICTURES, SA_PICK_MUSIC,
                            SA_MUSIC_OFF, SA_BACK };
SettingAct settingsPress(SettingsView& v, uint8_t row, int step, bool confirm);

}  // namespace ui
