// =============================================================================
//  hal.h — the board, behind one header
//
//  Display, keyboard and speaker. Nothing in src/ outside hal/ includes a board
//  library, which is also what lets the renderer and the UI build on the host
//  for the golden-image tests: there, test/test_render supplies these.
//
//  The input contract is a set of held flags and edges, and the game is
//  playable with only four of them -- see Buttons. Everything past the core
//  degrades to less game, never to a broken one: no pitch keys means the fixed
//  downward tilt, no jump key means a player who walks, no speaker means
//  silence.
// =============================================================================
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace hal {

struct Buttons {
  // Held state, sampled every frame. Movement and mining read these.
  bool left  = false, right = false;
  bool fwd   = false, back  = false;
  bool act   = false, build = false;

  // Looking up and down, and back to rest. Optional: a board with no keys to
  // spare leaves them false and plays at the fixed tilt.
  bool lookUp = false, lookDown = false, lookCentre = false;
  // Held; the simulation paces the repeat that empties a stack.
  bool drop = false;
  // Held, and latched into one take-off inside the simulation. The frame feeds
  // one Input to up to four catch-up ticks, so an edge here would launch the
  // player four times.
  bool jump = false;
  // Held. run is Shift, fly toggles flight (latched in the simulation, as jump
  // is), down sinks while flying. A board without the keys leaves them false.
  bool run = false, fly = false, down = false;
  // The minus and plus keys this frame: -1, +1, or 0. Steps the bar, or the
  // creation gun's block while that is in hand.
  int8_t step = 0;

  // Down-edges, true for exactly one frame. Menus read these, so a held key
  // cannot rip through a card in one press.
  bool leftEdge = false, rightEdge = false;
  bool fwdEdge  = false, backEdge  = false;
  bool actEdge  = false;
  bool confirmEdge = false;   // ENTER
  bool cancelEdge  = false;   // ESC: one level up, whatever level that is

  // The arrow edges again, under the names a card reads them by. Menus
  // navigate; the world moves.
  bool navUp = false, navDown = false, navLeft = false, navRight = false;
  bool buildEdge = false;
  bool craftEdge = false;

  // A hotbar slot named outright: 0 for none, 1..10 for the number key pressed
  // this frame (the 0 key is slot 10).
  uint8_t slotPick = 0;

  // The mod console's key went down this frame: T on a keyboard. On touch
  // the pause card's Mod menu row opens it. The app opens the console on it.
  bool consoleEdge = false;
  // The world map's key went down this frame: M on the browser's keyboard, the
  // MAP button on its touch pad. The board leaves it false (no key for it yet).
  bool mapEdge = false;
  // Any key or touch button went down this frame, modifiers, Space, Q, E, S
  // and T included: the screens any key leaves (boot, credits).
  bool anyEdge = false;
};

// Names of the physical controls, so on-screen hints match the hardware.
struct Caps {
  const char* kTurn;    // e.g. "< >"
  const char* kMove;    // e.g. "^ v"
  const char* kAct;     // e.g. "W"
  const char* kBuild;   // e.g. "A"
  const char* kConfirm; // e.g. "ENTER"
  const char* kBack;    // e.g. "ESC"
  const char* kCraft;   // e.g. "TAB"
  const char* kDrop;    // nullptr where the board has no drop key
  const char* kLook;    // nullptr where the board has no pitch keys
  const char* kCentre;  // nullptr where there is no key for it
  const char* kJump;    // nullptr where the board has no jump
  const char* kFly;     // nullptr where the board cannot fly
  const char* kDown;    // nullptr where the board cannot fly
  const char* kRun;     // nullptr where the board has no run key
};

void           begin();
void           update();        // pump board input, once per frame
const Buttons& buttons();
const Caps&    caps();
const char*    boardName();

// Text typed since the last update(), for the mod console: one code per call,
// oldest first, 0 when none are left. Codes are console.h's: printable ASCII
// is itself, the editing keys are console::T_BACKSPACE .. T_PAGEDOWN. The queue
// fills whether or not the console is open, so the app drains it every frame
// (and drops it while the console is closed). A board with no keyboard returns 0.
uint8_t        typed();

// A touch controller answered at boot, so taps feed Buttons and the board
// draws its ghost button outlines (touchpad.h). False on the browser, which has
// its own pad in the page, and wherever none is fitted.
bool           touchReady();

// ---- the panel --------------------------------------------------------------
//
// A pixel sink fed by DMA, in landscape panel coordinates. A window is opened,
// then its pixels are streamed in rows, left to right, top to bottom, in the
// panel's byte order (render::pack). Only the frame output in render/frame.cpp
// calls these, and after setup only from its own task.
//
// panelWrite returns as soon as the transfer is started. The pixels must stay
// untouched until panelBusy() goes false; the next panelWindow or panelWrite
// waits for that itself.
constexpr int PANEL_W = 480;
constexpr int PANEL_H = 320;

void     panelOpen();       // holds the bus from here on; call from the streamer
void     panelWindow(int x, int y, int w, int h);
void     panelWrite(const uint16_t* px, uint32_t count);
bool     panelBusy();
void     panelWait();
uint32_t panelHz();         // the write clock, for timing a transfer

// 12-bit color (work list A3): COLMOD 0x33, two pixels in three bytes, sent
// with panelWriteBytes. panelDepth(16) puts the panel back to 0x55, where
// panelWrite works again. Called from the streamer only, between transfers.
// Whether this ST7796 takes 12 bits over SPI is unverified on the glass.
void     panelDepth(int bits);
void     panelWriteBytes(const uint8_t* data, uint32_t bytes);

// Puts a message on the panel and stops. For the one failure there is no
// coming back from: no memory for the framebuffer.
[[noreturn]] void fatal(const char* msg);

// ---- sound ------------------------------------------------------------------

// Short beep. No-op on a board with no speaker.
void beep(uint16_t freqHz, uint16_t ms);

// One note on one mixing channel, with a timbre and a volume. Unlike beep(),
// names a channel, so sounds layer.
void voice(uint8_t channel, uint16_t freqHz, uint16_t ms, uint8_t wave, uint8_t vol);

// Plays 8-bit signed PCM on a mixing channel, cutting whatever that channel was
// doing. The data is not copied and must outlive the sound (the bank is const
// in flash). Returns false where the board has no PCM path.
bool sample(uint8_t channel, const int8_t* pcm, size_t n, uint32_t rateHz, uint8_t vol);

// Stops every channel now.
void silence();

// ---- the player's own files -------------------------------------------------
//
// Pictures for the picture frames, and music that plays in place of the game's
// day music. Only the browser has a file picker; the board and the host tests
// answer false and 0 and do nothing. The pickers open from a key or tap the
// Settings card has just read, which the page still counts as the player's
// gesture. Loading is the page's: pictures reach render::setPicture and the
// frames as they decode.
bool canPickFiles();   // the Settings rows for pictures and music show only where true
void pickPictures();   // opens the picture picker
int  pictureCount();   // pictures loaded, 0 when none
void pickMusic();      // opens the music picker; the list starts playing, shuffled
int  musicCount();     // tracks in the player's list, 0 when none
void musicOff();       // stops the player's music and forgets the list
bool ownMusicOn();     // the player's music is on; the game's day music stays off

// The save file, where canPickFiles() is true (the browser, which keeps
// nothing between visits): saveGame hands the run in play to the player as a
// file to keep, loadGame opens the picker for one. Both are the page's work
// (web/shell.html, web/main_web.cpp); the rows for them show only there.
void saveGame();
void loadGame();

}  // namespace hal
