// =============================================================================
//  hal_web.cpp — the browser as a board
//
//  The same hal.h contract the Cardputer meets, for the WebAssembly build. The
//  page (web/shell.html) owns the canvas, the keyboard, the touch buttons and
//  Web Audio; this file is the C side of each.
//
//  Input arrives from the page as key ids (Key, below; the page's KEY table
//  uses the same numbers). A key that goes down and up inside one frame would
//  be missed by a held-state sample, which is what a quick tap on a touch
//  button does, so every press is also latched until the frame has seen it.
//
//  The picture skips the panel streamer: the page draws the framebuffer
//  itself, so present() and the panel calls are never used here.
// =============================================================================
#include "../src/hal/hal.h"

#include <emscripten.h>
#include <stddef.h>
#include <stdint.h>

#include "../src/console.h"
#include "../src/game.h"
#include "../src/hal/wavetables.h"
#include "../src/hud.h"
#include "../src/render.h"
#include "../src/ui.h"
#include "../src/hud.h"

// The heap stub (test/stubs/esp_heap_caps.h) reads this; 0 is "no limit".
size_t g_hostHeapLimit = 0;

namespace {

// Key ids, shared with the page. Append only: shell.html names these numbers.
enum Key : int {
  K_LEFT, K_RIGHT, K_FWD, K_BACK,
  K_ACT, K_BUILD, K_DROP,
  K_LUP, K_LDOWN,
  K_ENTER, K_JUMP, K_ESC, K_TAB,
  K_1, K_2, K_3, K_4, K_5, K_6, K_7, K_8, K_9,
  K_CON,          // 22: the mod console, T
  K_0,            // 23: slot ten
  K_SHIFT,        // 24: run
  K_F,            // 25: flight on and off
  K_Z,            // 26: sink while flying
  K_MINUS,        // 27: step back along the bar, or the gun's block
  K_PLUS,         // 28: ...and forward
  K_MAP,          // 29: the world map, M
  K_COUNT
};

// Slot i's key: K_1..K_9, then K_0 for the tenth.
inline int slotKey(int i) { return i < 9 ? K_1 + i : K_0; }

bool s_down[K_COUNT];
bool s_latch[K_COUNT];

inline bool held(int k) { return s_down[k] || s_latch[k]; }

// Typed text for the console (console.h codes), filled by dw_type.
constexpr int TYPED_N = 32;
uint8_t s_typed[TYPED_N];
int s_typedHead = 0, s_typedTail = 0;

}  // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE void dw_key(int k, int down) {
  if (k < 0 || k >= K_COUNT) return;
  s_down[k] = down != 0;
  if (down) s_latch[k] = true;
}

// One typed code from the page (shell.html's keydown and the iPad's hidden
// input): printable ASCII, or a console::T_* editing code. 1..255; the queue
// keeps the oldest 31 when it overflows.
EMSCRIPTEN_KEEPALIVE void dw_type(int c) {
  if (c < 1 || c > 255) return;
  const int next = (s_typedHead + 1) % TYPED_N;
  if (next == s_typedTail) return;
  s_typed[s_typedHead] = (uint8_t)c;
  s_typedHead = next;
}

// 1 while the mod console is open: the page keeps the iPad keyboard up only
// then.
EMSCRIPTEN_KEEPALIVE int dw_console_open() { return console::isOpen() ? 1 : 0; }

// Every key up, for when the page loses focus with keys still held.
EMSCRIPTEN_KEEPALIVE void dw_release_all() {
  for (int k = 0; k < K_COUNT; ++k) s_down[k] = false;
}

// A tap at canvas pixel (x, y), the logical 480x320. On the hotbar it picks
// the slot under the finger, as the number key would: ui::barSlotAt widens
// each slot over the gaps, so every tap on the bar lands on one. Returns 1 if
// it landed on the bar.
EMSCRIPTEN_KEEPALIVE int dw_tap(int x, int y) {
  const int i = ui::barSlotAt(x, y);
  if (i < 0 || i >= 10) return 0;
  s_latch[slotKey(i)] = true;
  return 1;
}

}  // extern "C"

// ---- sound, on the page's side ----------------------------------------------

EM_JS(void, js_audio_tables, (const uint8_t* t, int len), {
  if (Module.dwAudio) Module.dwAudio.tables(HEAPU8.slice(t, t + 4 * len), len);
});
EM_JS(void, js_audio_voice, (int ch, int hz, int ms, int wave, int vol), {
  if (Module.dwAudio) Module.dwAudio.voice(ch, hz, ms, wave, vol);
});
EM_JS(void, js_audio_sample, (int ch, const int8_t* pcm, int n, int rate, int vol), {
  if (Module.dwAudio) Module.dwAudio.sample(ch, pcm, HEAP8.subarray(pcm, pcm + n), rate, vol);
});
EM_JS(void, js_audio_silence, (), {
  if (Module.dwAudio) Module.dwAudio.silence();
});

// ---- the player's own files, on the page's side ----------------------------------
// what: 0 pictures, 1 music, 2 a save file to load, 3 the run saved to a file
// (no picker: the page's download). The picker opens now if the page holds the
// key or tap that asked for it, else on his next one; the download the same.
EM_JS(void, js_files_pick, (int what), {
  if (Module.dwFiles) Module.dwFiles.pick(what);
});
// what: 0 tracks held, 1 his music on, 2 stop and forget the list.
EM_JS(int, js_files_music, (int what), {
  return Module.dwFiles ? Module.dwFiles.music(what) : 0;
});

namespace hal {

static Buttons s_btn;
static Buttons s_prev;

static const Caps s_caps = {
  /*kTurn   */ "\x1B\x1A",
  /*kMove   */ "\x18\x19",
  /*kAct    */ "W",
  /*kBuild  */ "A",
  /*kConfirm*/ "ENTER",
  /*kBack   */ "ESC",
  /*kCraft  */ "TAB",
  /*kDrop   */ "Q",
  /*kLook   */ "S D",
  /*kCentre */ "ENTER",
  /*kJump   */ "SPACE",
  /*kFly    */ "F",
  /*kDown   */ "Z",
  /*kRun    */ "SHIFT",
};

// On a touch screen (the page puts class "touch" on its body) the controls
// card and the hints name the pad's buttons in web/shell.html instead. The pad
// has no run, fly or fly down button; the hotbar is tapped.
static const Caps s_touchCaps = {
  /*kTurn   */ "\x1B\x1A",
  /*kMove   */ "\x18\x19",
  /*kAct    */ "MINE",
  /*kBuild  */ "BUILD",
  /*kConfirm*/ "OK",
  /*kBack   */ "PAUSE",
  /*kCraft  */ "CRAFT",
  /*kDrop   */ "DROP",
  /*kLook   */ "LOOK",
  /*kCentre */ "OK",
  /*kJump   */ "JUMP",
  /*kFly    */ nullptr,
  /*kDown   */ nullptr,
  /*kRun    */ nullptr,
};

void begin() {
  uint8_t t[4 * WAVE_LEN];
  for (int w = 0; w < 4; ++w)
    for (int i = 0; i < WAVE_LEN; ++i) t[w * WAVE_LEN + i] = kWave[w][i];
  js_audio_tables(t, WAVE_LEN);
}

void update() {
  s_prev = s_btn;
  Buttons b;
  b.left  = held(K_LEFT);
  b.right = held(K_RIGHT);
  b.fwd   = held(K_FWD);
  b.back  = held(K_BACK);
  b.act   = held(K_ACT);
  b.build = held(K_BUILD);
  b.drop  = held(K_DROP);
  b.lookUp     = held(K_LUP);
  b.lookDown   = held(K_LDOWN);
  b.lookCentre = held(K_ENTER);
  b.jump  = held(K_JUMP);
  b.run   = held(K_SHIFT);
  b.fly   = held(K_F);
  b.down  = held(K_Z);
  {
    static bool prevMinus = false, prevPlus = false;
    const bool mi = held(K_MINUS), pl = held(K_PLUS);
    b.step = (mi && !prevMinus) ? -1 : ((pl && !prevPlus) ? 1 : 0);
    prevMinus = mi;
    prevPlus  = pl;
  }

  // The Cardputer keeps its own previous state for these three, since they
  // are only ever edges; here the held flags of the last frame are enough.
  static bool prevEnter = false, prevEsc = false, prevTab = false;
  const bool enter = held(K_ENTER), esc = held(K_ESC), tab = held(K_TAB);

  b.leftEdge  = b.left  && !s_prev.left;
  b.rightEdge = b.right && !s_prev.right;
  b.fwdEdge   = b.fwd   && !s_prev.fwd;
  b.backEdge  = b.back  && !s_prev.back;
  b.actEdge   = b.act   && !s_prev.act;
  b.buildEdge = b.build && !s_prev.build;
  b.confirmEdge = enter && !prevEnter;
  b.cancelEdge  = esc && !prevEsc;
  b.craftEdge   = tab && !prevTab;

  b.navUp    = b.fwdEdge;
  b.navDown  = b.backEdge;
  b.navLeft  = b.leftEdge;
  b.navRight = b.rightEdge;

  static uint16_t prevSlot = 0;
  uint16_t slotNow = 0;
  for (int k = 0; k < 10; ++k)
    if (held(slotKey(k))) slotNow |= (uint16_t)(1u << k);
  for (int k = 0; k < 10; ++k) {
    const uint16_t bit = (uint16_t)(1u << k);
    if ((slotNow & bit) && !(prevSlot & bit)) { b.slotPick = (uint8_t)(k + 1); break; }
  }
  prevSlot = slotNow;
  prevEnter = enter;
  prevEsc = esc;
  prevTab = tab;

  static bool prevCon = false;
  const bool con = held(K_CON);
  b.consoleEdge = con && !prevCon;
  prevCon = con;

  static bool prevMap = false;
  const bool map = held(K_MAP);
  b.mapEdge = map && !prevMap;
  prevMap = map;

  // Any key or touch button going down, for the screens any key leaves.
  static bool prevHeld[K_COUNT] = {};
  b.anyEdge = false;
  for (int k = 0; k < K_COUNT; ++k) {
    const bool h = held(k);
    if (h && !prevHeld[k]) b.anyEdge = true;
    prevHeld[k] = h;
  }

  // The frame has seen every press now. A key still held stays held through
  // s_down; one that was tapped and let go reads as up next frame, which
  // gives it its up edge.
  for (int k = 0; k < K_COUNT; ++k) s_latch[k] = false;
  s_btn = b;
}

const Buttons& buttons() { return s_btn; }
const Caps&    caps()    {
  return EM_ASM_INT({ return document.body.classList.contains('touch') ? 1 : 0; })
             ? s_touchCaps : s_caps;
}
const char*    boardName() { return "Browser"; }

uint8_t typed() {
  if (s_typedTail == s_typedHead) return 0;
  const uint8_t c = s_typed[s_typedTail];
  s_typedTail = (s_typedTail + 1) % TYPED_N;
  return c;
}

// The page draws the framebuffer itself (main_web.cpp), so the panel is never
// opened. These keep the linker and frame.cpp's inline path satisfied.
void     panelOpen() {}
void     panelWindow(int, int, int, int) {}
void     panelWrite(const uint16_t*, uint32_t) {}
bool     panelBusy() { return false; }
void     panelWait() {}
uint32_t panelHz() { return 40000000u; }
void     panelDepth(int) {}
void     panelWriteBytes(const uint8_t*, uint32_t) {}

void fatal(const char* msg) {
  EM_ASM({ if (Module.dwFatal) Module.dwFatal(UTF8ToString($0)); }, msg);
  emscripten_force_exit(1);
  for (;;) {}
}

void beep(uint16_t freqHz, uint16_t ms) { js_audio_voice(0, freqHz, ms, 0, 160); }

void voice(uint8_t channel, uint16_t freqHz, uint16_t ms, uint8_t wave, uint8_t vol) {
  if (channel > 7) channel = 7;
  if (wave > 3) wave = 3;
  js_audio_voice(channel, freqHz, ms, wave, vol);
}

bool sample(uint8_t channel, const int8_t* pcm, size_t n, uint32_t rateHz, uint8_t vol) {
  if (channel > 7) channel = 7;
  js_audio_sample(channel, pcm, (int)n, (int)rateHz, vol);
  return true;
}

void silence() { js_audio_silence(); }

// The page draws its own touch pad; the game's ghost outlines are the board's.
bool touchReady() { return false; }

// The player's own files: the page's pickers (shell.html, Module.dwFiles).
// What he picks stays in the page's memory; a reload forgets it. The pictures
// come back through main_web.cpp dw_pictures_picked into render's slots.
bool canPickFiles() { return true; }
void pickPictures() { js_files_pick(0); }
int  pictureCount() { return render::pictureCount(); }
void pickMusic() { js_files_pick(1); }
int  musicCount() { return js_files_music(0); }
void musicOff() { js_files_music(2); }
bool ownMusicOn() { return js_files_music(1) != 0; }

// The save file: the page asks main_web.cpp for the run as text (dw_save_export)
// and hands it over as a download, and gives a file he picks to dw_save_import.
void saveGame() { js_files_pick(3); }
void loadGame() { js_files_pick(2); }

}  // namespace hal
