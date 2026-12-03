// =============================================================================
//  hal_cardputer.cpp — M5Stack Cardputer ADV with the 3.5" ST7796 on EXT
//
//  The keyboard and speaker are the Cardputer's own, brought up by
//  M5Cardputer. The picture goes to an external 3.5" 480x320 panel on the
//  ADV's EXT 2.54-14P header; the internal 1.14" panel is initialised by the
//  same call and then put out.
//
//  The keyboard gives held state directly. Edges are made here rather than in
//  the game, so a board wired to real buttons can produce the same edges
//  without the game knowing the difference.
// =============================================================================
#include "hal.h"

#include <M5Cardputer.h>
#include <algorithm>
#include <utility/Adafruit_TCA8418/Adafruit_TCA8418.h>
#include <utility/Adafruit_TCA8418/Adafruit_TCA8418_registers.h>
// M5GFX.h brings the base classes but not the SPI bus or the panel drivers;
// those come from here, and M5GFX ships no ST7796 at all.
#include <lgfx/v1/platforms/esp32/Bus_SPI.hpp>

#include "panel_st7796.hpp"
#include "touch_ft6336.h"
#include "touch_layout.h"
#include "wavetables.h"
#include "../console.h"   // the typed-key codes, console::T_*
#include "../touchpad.h"

// The SPI write clock. 40 MHz is the ESP32-S3's ceiling for this bus and
// LovyanGFX's default for the controller; a 480x320x2 frame is 61.4 ms on the
// wire at it. The flag is there to go lower, for long wires.
#ifndef DW_SPI_HZ
#define DW_SPI_HZ 40000000
#endif

namespace hal {

// ---- the panel --------------------------------------------------------------
//
// The wiring table is docs/HARDWARE.md; the pin numbers below are the truth it
// describes. G40/G14/G39 are also the Cardputer's microSD bus. The game never
// opens the card (the best score goes to NVS), so this build owns that bus.
// G8/G9 are on the header too and are NOT free: keyboard, IMU and audio codec.
class LGFX_Ext : public lgfx::LGFX_Device {
  Panel_ST7796  panel_;
  lgfx::Bus_SPI bus_;

 public:
  LGFX_Ext() {
    {
      auto cfg = bus_.config();
      // SPI2: M5GFX hard-codes SPI3 for the internal panel, and two Bus_SPI on
      // one host fail quietly -- the second never clocks, and an unclocked
      // panel sits uniformly white.
      cfg.spi_host    = SPI2_HOST;
      cfg.spi_mode    = 0;
      cfg.freq_write  = DW_SPI_HZ;
      cfg.freq_read   = 6000000;
      cfg.spi_3wire   = false;
      cfg.use_lock    = true;
      cfg.dma_channel = LGFX_ESP32_SPI_DMA_CH;
      cfg.pin_sclk    = 40;
      cfg.pin_mosi    = 14;
      cfg.pin_miso    = 39;
      cfg.pin_dc      =  4;
      bus_.config(cfg);
      panel_.setBus(&bus_);
    }
    {
      auto cfg = panel_.config();
      cfg.pin_cs   =  5;
      cfg.pin_rst  =  3;
      cfg.pin_busy = -1;
      cfg.panel_width   = 320;
      cfg.panel_height  = 480;
      cfg.memory_width  = 320;
      cfg.memory_height = 480;
      cfg.offset_x = 0;
      cfg.offset_y = 0;
      cfg.offset_rotation  = 0;
      cfg.dummy_read_pixel = 8;
      cfg.dummy_read_bits  = 1;
      cfg.readable   = true;
      cfg.invert     = true;     // IPS glass: a photo negative without it
      cfg.rgb_order  = false;
      cfg.bus_shared = false;
      panel_.config(cfg);
    }
    setPanel(&panel_);
  }

  // Raw bytes on the data line, by DMA; for the 12-bit path, which the
  // library's pixel writers do not know about.
  void writeRaw(const uint8_t* d, uint32_t n) { bus_.writeBytes(d, n, true, true); }
};

static LGFX_Ext s_tft;
static constexpr int PIN_BL = 13;

void panelOpen()  { s_tft.startWrite(); }
void panelWindow(int x, int y, int w, int h) {
  s_tft.setWindow(x, y, x + w - 1, y + h - 1);
}
void panelWrite(const uint16_t* px, uint32_t count) {
  s_tft.writePixelsDMA((const lgfx::swap565_t*)px, count);
}
bool     panelBusy() { return s_tft.dmaBusy(); }
void     panelWait() { s_tft.waitDMA(); }
uint32_t panelHz()   { return DW_SPI_HZ; }
void panelDepth(int bits) {
  s_tft.waitDMA();
  s_tft.writeCommand(0x3A);                 // COLMOD
  s_tft.writeData(bits == 12 ? 0x33 : 0x55);
}
void panelWriteBytes(const uint8_t* d, uint32_t n) { s_tft.writeRaw(d, n); }

void fatal(const char* msg) {
  s_tft.endWrite();
  s_tft.fillScreen(TFT_BLACK);
  s_tft.setTextColor(s_tft.color888(0xFF, 0xE0, 0x66));   // house error yellow
  s_tft.setTextSize(2);
  s_tft.drawString("ERROR", 16, 16);
  s_tft.drawString(msg, 16, 44);
  for (;;) delay(1000);
}

// ---- input ------------------------------------------------------------------

static Buttons s_btn;
static Buttons s_prev;
// Enter, pause and craft are only ever edges, so their previous state is kept
// here rather than inferred from s_prev.
static bool s_prevEnter = false;
static bool s_prevPause = false;
static bool s_prevCraft = false;
// One bit per number key, so a held '3' selects slot three once.
static uint16_t s_prevSlot = 0;
// The touch panel's fingers, once a controller answered (touch_ft6336.h).
static touchpad::Tracker s_touch;
static bool s_prevMinus = false, s_prevPlus = false;

// Two-handed: the arrow cluster (; . , /) sits under the right hand and does
// all the moving and menu navigation, while the left hand rests on a four-key
// square and does all the acting.
//
//     [Q][W][E][R]     W mines, A builds, Q drops. S jumps under the middle
//        [A][S][D]     finger; R raises the view and D drops it, one above
//                      the other under the index finger. E is free.
//
// SPACE jumps too, for the right thumb. The number row picks a slot, ENTER
// alone confirms. No key means two things. (Reworked 2026-12-03: E over S read
// wrong, and SPACE sits beside the right arrow, so jumping took the moving hand.)
static const Caps s_caps = {
  /*kTurn   */ "\x1B\x1A",   // left/right arrows, from the HUD font
  /*kMove   */ "\x18\x19",   // up/down
  /*kAct    */ "W",
  /*kBuild  */ "A",
  /*kConfirm*/ "ENTER",
  // The key under the left thumb at the top-left corner is where ESC lives on
  // every other keyboard, and the HUD font has no backtick.
  /*kBack   */ "ESC",
  /*kCraft  */ "TAB",
  /*kDrop   */ "Q",
  /*kLook   */ "R D",
  /*kCentre */ "ENTER",
  /*kJump   */ "S",
  /*kFly    */ "F",
  /*kDown   */ "Z",
  /*kRun    */ "SHIFT",
};

// ---- the ADV keyboard reader ---------------------------------------------------
//
// M5Cardputer 1.1.1's TCA8418KeyboardReader takes ONE event off the chip per
// update(), and the game calls update() once a frame. The chip's queue holds
// ten. A burst of presses (run, turn, jump at once) fills it faster than one a
// frame empties it, the chip drops what arrives on a full queue, and a dropped
// release leaves that key held until it is pressed again: forward stays down
// and the player walks on alone (the 12-02 report). This reader empties the
// queue every frame by the chip's own event count, and if the chip reports an
// overflow anyway, lets go of every key rather than trust a list that lost
// releases. The decode and remap are the library's, unchanged.
//
// Polled, not interrupt-driven: one register read a frame when idle.
class DrainingTca8418Reader : public KeyboardReader {
 public:
  void begin() override {
    if (!_tca.begin()) { printf("[kbd] TCA8418 did not answer\n"); return; }
    _tca.matrix(7, 8);
    _tca.flush();
    _tca.enableInterrupts();   // the chip counts events only with KE_IEN set
    _ok = true;
  }

  void update() override {
    if (!_ok) return;
    const uint8_t stat = _tca.readRegister8(TCA8418_REG_INT_STAT);
    if (stat & TCA8418_REG_STAT_OVR_FLOW_INT) {
      _tca.flush();            // reads the queue empty and clears INT_STAT
      _key_list.clear();
      return;
    }
    uint8_t n = _tca.available();
    for (uint8_t i = 0; i < n && i < 16; ++i) {
      const uint8_t ev = _tca.getEvent();
      if (ev == 0) break;
      apply(ev);
      if (i + 1 == n) n = _tca.available() + n;   // more arrived while reading
    }
    if (stat) _tca.writeRegister8(TCA8418_REG_INT_STAT, stat);
  }

 private:
  void apply(uint8_t ev) {
    // Library decode: bit 7 pressed, low 7 bits 1-based row * 10 + col.
    const bool down = ev & 0x80;
    const uint16_t code = (uint16_t)((ev & 0x7F) - 1);
    const uint8_t r = (uint8_t)(code / 10), c = (uint8_t)(code % 10);
    // Library remap onto the original Cardputer's 4 x 14 grid.
    Point2D_t p;
    p.x = r * 2 + (c > 3 ? 1 : 0);
    p.y = (c + 4) % 4;
    auto it = std::find(_key_list.begin(), _key_list.end(), p);
    if (down) { if (it == _key_list.end()) _key_list.push_back(p); }
    else if (it != _key_list.end()) _key_list.erase(it);
  }

  Adafruit_TCA8418 _tca;
  bool _ok = false;
};

void begin() {
  auto cfg = M5.config();
  // The 5 V rail feeds 5VOUT on the EXT header, which is the panel's supply.
  cfg.output_power = true;
  // Keyboard started by hand below: the ADV gets the draining reader. Starting
  // the library's reader first would leave its interrupt handler pointing at a
  // freed object once it was replaced.
  M5Cardputer.begin(cfg, false);
  if (M5.getBoard() == m5::board_t::board_M5CardputerADV)
    M5Cardputer.Keyboard.begin(std::unique_ptr<KeyboardReader>(new DrainingTca8418Reader()));
  else
    M5Cardputer.Keyboard.begin();
  // The touch controller's reset goes low here and is let go once the panel
  // is up, which is far past the 5 ms it needs (touch_ft6336.h).
  ft6336::holdReset();

  // The internal panel comes up with the keyboard and speaker; nothing draws
  // to it, so it is put out.
  M5Cardputer.Display.setBrightness(0);

  // Backlight off until the panel holds a black frame: GRAM wakes up as noise.
  pinMode(PIN_BL, OUTPUT);
  digitalWrite(PIN_BL, LOW);

  s_tft.init();
  // Rotation 7: landscape, the right way up on this module with SS clear in
  // the init list. MADCTL MV with MX and MY both set.
  s_tft.setRotation(7);
  s_tft.setSwapBytes(false);  // render:: packs to the panel's byte order already
  s_tft.fillScreen(TFT_BLACK);
  s_tft.waitDMA();
  digitalWrite(PIN_BL, HIGH);   // full on and left there

  ft6336::begin();

  M5Cardputer.Speaker.begin();
  M5Cardputer.Speaker.setVolume(140);
}

// ---- typed text, for the mod console ------------------------------------------
//
// Made from the key matrix rather than from keysState().word: a key's down
// edge is one code, so pressing Shift over a held letter types nothing new.
// The character is the library's own map, value_second under Shift, Ctrl or
// Caps lock (Keyboard_Class::getKey's rule). The Fn layer is what the keycaps
// print: Fn+; up, Fn+. down, Fn+, left, Fn+/ right; with Shift as well, the far
// moves: page up, page down, home, end. ` is ESC, so the game's back key closes
// the console; Shift+` still types ~. The newest held key repeats after 400 ms,
// then every 60 ms.
//
// UNVERIFIED on the hardware: written from M5Cardputer 1.1.1's Keyboard.cpp
// (keyList(), getKeyValue(), the 4 x 14 map), never run on a board.
static constexpr int TYPED_N = 16;
static uint8_t  s_typedRing[TYPED_N];
static uint8_t  s_typedHead = 0, s_typedTail = 0;
static bool     s_anyDown = false;     // some key went down this frame
static uint64_t s_prevMatrix = 0;      // bit y * 14 + x per key held last frame
static uint8_t  s_repCode = 0;         // the newest held key's code, 0 for none
static int      s_repBit = -1;         // and its matrix bit
static uint32_t s_repAt = 0;           // millis() of its next repeat

static void typedPush(uint8_t c) {
  const uint8_t next = (uint8_t)((s_typedHead + 1) % TYPED_N);
  if (c == 0 || next == s_typedTail) return;   // full: the newest is dropped
  s_typedRing[s_typedHead] = c;
  s_typedHead = next;
}

// The console code for the key at (x, y) going down, or 0 for a key that
// types nothing (the modifiers).
static uint8_t typedCode(Keyboard_Class& kb, int x, int y, bool fn, bool upper) {
  Point2D_t p;
  p.x = x;
  p.y = y;
  const KeyValue_t v = kb.getKeyValue(p);
  const uint8_t first = (uint8_t)v.value_first;
  switch (first) {
    case KEY_BACKSPACE: return fn ? console::T_DELETE : console::T_BACKSPACE;
    case KEY_TAB:       return console::T_TAB;
    case KEY_ENTER:     return console::T_ENTER;
    case KEY_FN: case KEY_OPT: case KEY_LEFT_CTRL: case KEY_LEFT_SHIFT: case KEY_LEFT_ALT:
      return 0;
    default: break;
  }
  if (fn) {
    switch (first) {
      case ';': return upper ? console::T_PAGEUP : console::T_UP;
      case '.': return upper ? console::T_PAGEDOWN : console::T_DOWN;
      case ',': return upper ? console::T_HOME : console::T_LEFT;
      case '/': return upper ? console::T_END : console::T_RIGHT;
      default: break;
    }
  }
  if (first == '`' && !upper) return console::T_ESCAPE;
  const uint8_t c = (uint8_t)(upper ? v.value_second : v.value_first);
  return (c >= 0x20 && c <= 0x7E) ? c : 0;
}

// Queues this frame's typed codes. Returns the console key's down edge (T,
// without Fn).
static bool typedUpdate(Keyboard_Class& kb, bool fn, bool upper) {
  uint64_t now = 0;
  for (const auto& p : kb.keyList())
    if (p.x >= 0 && p.x < 14 && p.y >= 0 && p.y < 4) now |= 1ull << (p.y * 14 + p.x);
  const uint64_t down = now & ~s_prevMatrix;
  s_prevMatrix = now;
  s_anyDown = down != 0;

  const uint32_t ms = millis();
  for (int bit = 0; bit < 56; ++bit) {
    if (!(down & (1ull << bit))) continue;
    const uint8_t c = typedCode(kb, bit % 14, bit / 14, fn, upper);
    if (!c) continue;
    typedPush(c);
    s_repCode = c;
    s_repBit = bit;
    s_repAt = ms + 400;
  }
  if (s_repBit >= 0 && !(now & (1ull << s_repBit))) s_repBit = -1;
  if (s_repBit >= 0 && (int32_t)(ms - s_repAt) >= 0) {
    typedPush(s_repCode);
    s_repAt = ms + 60;
  }
  constexpr int T_BIT = 1 * 14 + 5;   // 't', row 1, column 5
  return !fn && (down & (1ull << T_BIT)) != 0;
}

// A game key by its unshifted keycap. Keyboard_Class::isKeyPressed compares
// against value_second while Shift, Ctrl or Caps lock is on, so holding one
// went dead on every letter and arrow key. UNVERIFIED on the hardware.
static bool held(Keyboard_Class& kb, char c) {
  for (const auto& p : kb.keyList()) {
    if (p.x < 0 || p.x >= 14 || p.y < 0 || p.y >= 4) continue;   // the 4 x 14 map
    if ((char)kb.getKeyValue(p).value_first == c) return true;
  }
  return false;
}

void update() {
  M5Cardputer.update();
  auto& kb = M5Cardputer.Keyboard;
  // Started by hand in begin(), so M5Cardputer.update() skips it.
  kb.updateKeyList();
  kb.updateKeysState();
  s_prev = s_btn;

  const auto st = kb.keysState();
  Buttons b;
  // Right hand: the arrow cluster moves the player and the menu cursor.
  b.left  = held(kb, ',');
  b.right = held(kb, '/');
  b.fwd   = held(kb, ';');
  b.back  = held(kb, '.');
  // Left hand, left column of the square: W swings, A builds.
  b.act   = held(kb, 'w');
  b.build = held(kb, 'a');
  // Q throws the selected item on the floor, held.
  b.drop  = held(kb, 'q');
  // R raises the view, D lowers it, R above D. ENTER puts the view back at rest.
  b.lookUp     = held(kb, 'r');
  b.lookDown   = held(kb, 'd');
  b.lookCentre = st.enter;
  // S jumps under the left hand; SPACE still does for the right thumb.
  b.jump  = held(kb, 's') || held(kb, ' ');
  // Shift runs, F toggles flight, Z sinks while flying.
  b.run   = st.shift;
  b.fly   = held(kb, 'f');
  b.down  = held(kb, 'z');
  // Minus and plus (the = key) step the bar, or the creation gun's block.
  {
    const bool mi = held(kb, '-'), pl = held(kb, '=');
    b.step = (mi && !s_prevMinus) ? -1 : ((pl && !s_prevPlus) ? 1 : 0);
    s_prevMinus = mi;
    s_prevPlus  = pl;
  }

  // Touch: the browser pad's buttons, held and landed (touch_layout.h). With
  // no controller answering, tp stays empty and the keys alone count.
  touchpad::Step tp;
  ft6336::service();
  if (ft6336::ready()) {
    ft6336::Raw raw[2];
    touchpad::Point pt[2];
    const int n = ft6336::poll(raw);
    for (int i = 0; i < n; ++i) {
      int x, y;
      touchpad::toCanvas(raw[i].x, raw[i].y, touchpad::ORIENT, x, y);
      pt[i].x = (int16_t)x;
      pt[i].y = (int16_t)y;
      pt[i].id = raw[i].id;
    }
    tp = s_touch.step(pt, n, touchpad::playLayout());
    if (tp.landing) {
      const int i = tp.landIdx;
      ft6336::noteLanding(raw[i], pt[i].x, pt[i].y,
                          touchpad::hit(pt[i].x, pt[i].y, touchpad::playLayout()),
                          s_touch.taps);
    }
  }
  touchpad::setPressed(tp.held);
  {
    using namespace touchpad;
    const uint16_t h = tp.held;
    b.fwd      |= (h & btnBit(B_UP)) != 0;
    b.back     |= (h & btnBit(B_DOWN)) != 0;
    b.left     |= (h & btnBit(B_LEFT)) != 0;
    b.right    |= (h & btnBit(B_RIGHT)) != 0;
    b.act      |= (h & btnBit(B_MINE)) != 0;
    b.build    |= (h & btnBit(B_BUILD)) != 0;
    b.drop     |= (h & btnBit(B_DROP)) != 0;
    b.lookUp   |= (h & btnBit(B_LUP)) != 0;
    b.lookDown |= (h & btnBit(B_LDOWN)) != 0;
    b.jump     |= (h & btnBit(B_JUMP)) != 0;
    b.lookCentre |= (h & btnBit(B_OK)) != 0;
    // Only a landing types, as on the browser pad: PAUSE and BACK are ESC,
    // OK is ENTER.
    if (tp.landed & (btnBit(B_PAUSE) | btnBit(B_BACK))) typedPush(console::T_ESCAPE);
    if (tp.landed & btnBit(B_OK)) typedPush(console::T_ENTER);
  }
  const bool tOk    = (tp.held & touchpad::btnBit(touchpad::B_OK)) != 0;
  const bool tPause = (tp.held & (touchpad::btnBit(touchpad::B_PAUSE) |
                                  touchpad::btnBit(touchpad::B_BACK))) != 0;
  const bool tCraft = (tp.held & touchpad::btnBit(touchpad::B_CRAFT)) != 0;
  const bool enter  = st.enter || tOk;

  const bool pause = held(kb, '`') || tPause;
  const bool crf   = st.tab || tCraft;

  b.leftEdge  = b.left  && !s_prev.left;
  b.rightEdge = b.right && !s_prev.right;
  b.fwdEdge   = b.fwd   && !s_prev.fwd;
  b.backEdge  = b.back  && !s_prev.back;
  b.actEdge   = b.act   && !s_prev.act;
  b.buildEdge = b.build && !s_prev.build;
  b.confirmEdge = enter && !s_prevEnter;
  b.cancelEdge  = pause && !s_prevPause;

  // One cluster, two vocabularies. Up the panel is up the list.
  b.navUp    = b.fwdEdge;
  b.navDown  = b.backEdge;
  b.navLeft  = b.leftEdge;
  b.navRight = b.rightEdge;
  b.craftEdge = crf && !s_prevCraft;

  // The number row picks a hotbar slot, 1..9 and then 0 for the tenth. Lowest
  // key wins if two are down.
  uint16_t slotNow = 0;
  for (int k = 0; k < 9; ++k)
    if (held(kb, (char)('1' + k))) slotNow |= (uint16_t)(1u << k);
  if (held(kb, '0')) slotNow |= (uint16_t)(1u << 9);
  for (int k = 0; k < 10; ++k) {
    const uint16_t bit = (uint16_t)(1u << k);
    if ((slotNow & bit) && !(s_prevSlot & bit)) { b.slotPick = (uint8_t)(k + 1); break; }
  }
  s_prevSlot = slotNow;
  // A landing on a hotbar cell picks it, as a tap on the browser's picture.
  if (!b.slotPick && tp.slotPick) b.slotPick = tp.slotPick;

  s_prevEnter = enter;
  s_prevPause = pause;
  s_prevCraft = crf;

  b.consoleEdge = typedUpdate(kb, st.fn, st.shift || st.ctrl || kb.capslocked());
  // CMD opens the console on its landing; with the console open it closes it,
  // as the browser pad's CMD does.
  if (tp.landed & touchpad::btnBit(touchpad::B_CMD)) {
    if (console::isOpen()) typedPush(console::T_ESCAPE);
    else b.consoleEdge = true;
  }
  b.anyEdge = s_anyDown || tp.landing;
  s_btn = b;
}

uint8_t typed() {
  if (s_typedTail == s_typedHead) return 0;
  const uint8_t c = s_typedRing[s_typedTail];
  s_typedTail = (uint8_t)((s_typedTail + 1) % TYPED_N);
  return c;
}

const Buttons& buttons() { return s_btn; }
const Caps&    caps()    { return s_caps; }

const char* boardName() {
  return (M5.getBoard() == m5::board_t::board_M5CardputerADV) ? "Cardputer ADV"
                                                              : "Cardputer";
}

// ---- sound ------------------------------------------------------------------

void beep(uint16_t freqHz, uint16_t ms) {
  M5Cardputer.Speaker.tone((float)freqHz, ms);
}

// The wavetables are in wavetables.h, shared with the browser build.
void voice(uint8_t channel, uint16_t freqHz, uint16_t ms, uint8_t wave, uint8_t vol) {
  if (channel > 7) channel = 7;
  if (wave > 3) wave = 3;
  M5Cardputer.Speaker.setChannelVolume(channel, vol);
  // stop_current_sound false: the other channels keep sounding.
  M5Cardputer.Speaker.tone((float)freqHz, ms, (int)channel, false,
                           kWave[wave], WAVE_LEN, false);
}

bool sample(uint8_t channel, const int8_t* pcm, size_t n, uint32_t rateHz,
            uint8_t vol) {
  if (channel > 7) channel = 7;
  M5Cardputer.Speaker.setChannelVolume(channel, vol);
  // stop_current_sound true: the per-channel queue is two deep and these are
  // whole sounds, so a cue that outranks the one playing must not wait behind
  // it. sfx.cpp has already decided this cue wins the channel.
  return M5Cardputer.Speaker.playRaw(pcm, n, rateHz, false, 1, (int)channel, true);
}

void silence() { M5Cardputer.Speaker.stop(); }

// True once the touch controller answered with a known ID (touch_ft6336.h);
// false for good with nothing on the Grove port.
bool touchReady() { return ft6336::ready(); }

// No file picker on the board.
bool canPickFiles() { return false; }
void pickPictures() {}
int  pictureCount() { return 0; }
void pickMusic() {}
int  musicCount() { return 0; }
void musicOff() {}
bool ownMusicOn() { return false; }

}  // namespace hal
