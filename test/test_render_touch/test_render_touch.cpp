// The board's touch buttons drawn over real frames (touchpad.cpp), through the
// same render and ui code the board runs, both fields composed into the 480x320
// panel image as test_render does. Not golden: test_render's hashes stay as they
// are. What is checked: with touch not ready the frame is untouched; with it
// ready every changed pixel lies inside a button's box, a pressed button
// changes the picture, nothing draws at an odd x or width, and the drawing
// unit comes back as it was.
//
//   pio test -e native-render
//   DW_DUMP=dir   writes each scene as a PNG of what the panel would show
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

#include <vector>

#include "game.h"
#include "hal/hal.h"
#include "hal/touch_layout.h"
#include "hud.h"
#include "raycast.h"
#include "render.h"
#include "scene.h"
#include "touchpad.h"
#include "ui.h"
#include "world.h"

size_t g_hostHeapLimit = 0;

static bool s_touch = false;   // what hal::touchReady() answers

namespace hal {
static const Caps kCaps = {
  "\x1B\x1A", "\x18\x19", "W", "A", "ENTER", "ESC", "TAB", "Q", "E S", "ENTER", "SPACE",
  "F", "Z", "SHIFT",
};
const Caps& caps() { return kCaps; }
const char* boardName() { return "Cardputer ADV"; }
bool touchReady() { return s_touch; }
bool canPickFiles() { return false; }
void pickPictures() {}
int  pictureCount() { return 0; }
void pickMusic() {}
int  musicCount() { return 0; }
void musicOff() {}
bool ownMusicOn() { return false; }
void saveGame() {}
void loadGame() {}
// Nothing here is presented: the picture is composed from the build buffer.
void     panelOpen() {}
void     panelWindow(int, int, int, int) {}
void     panelWrite(const uint16_t*, uint32_t) {}
void     panelDepth(int) {}
void     panelWriteBytes(const uint8_t*, uint32_t) {}
bool     panelBusy() { return false; }
void     panelWait() {}
uint32_t panelHz() { return 40000000; }
}  // namespace hal

namespace render { int oddCalls(); void resetOddCalls(); }

void setUp(void) {}
void tearDown(void) {}

static game::State s_g;

static void bringUp() {
  static bool up = false;
  if (up) return;
  up = true;
  TEST_ASSERT_TRUE(render::reserve());
  raycast::init();
  render::startTasks();
  TEST_ASSERT_TRUE(render::setTailRows(render::FB_ROWS));
}

// ---- both fields of one picture (test_render.cpp's model) --------------------

static std::vector<uint16_t> s_comp((size_t)render::OUT_W * render::OUT_H, 0);

static void composeField(int f) {
  const uint16_t* fb = render::buildBuffer();
  for (int r = 0; r < render::FB_ROWS; ++r) {
    const int y = (r << render::YSHIFT) + (render::YSHIFT ? f : 0);
    const uint16_t* src = fb + (size_t)r * render::FB_W;
    uint16_t* dst = s_comp.data() + (size_t)y * render::OUT_W;
    for (int x = 0; x < render::OUT_W; ++x) dst[x] = src[x >> render::XSHIFT];
  }
}

template <class F> static void fields(F body) {
  for (int f = 0; f < (render::YSHIFT ? 2 : 1); ++f) {
    render::setField(f);
    body();
    composeField(f);
  }
  render::setField(0);
}

static void fresh(uint32_t seed) {
  render::clearParticles();
  game::begin(s_g, seed);
  ui::hudReset();
}

static void noon(game::State& s) {
  s.phase = game::PH_DAY;
  s.phaseTick = game::DAY_TICKS / 3;
  for (int i = 0; i < game::MAX_MOBS; ++i) s.mobs[i].alive = false;
}

static void playFrame(const game::State& s) {
  scene::draw(s);
  ui::crosshair(s);
  ui::hud(s);
}

static ui::MenuItem s_items[6];
static ui::Menu     s_menu;

static void pauseFrame() {
  scene::draw(s_g);   // the app draws no HUD under the pause card
  s_menu.draw("\x18\x19 MOVE  ENTER OK  ESC BACK");
}

static void openPause() {
  s_items[0] = ui::MenuItem{ "Resume", nullptr, true, nullptr };
  s_items[1] = ui::MenuItem{ "Controls", nullptr, true, nullptr };
  s_items[2] = ui::MenuItem{ "Sound", nullptr, true, "On" };
  s_items[3] = ui::MenuItem{ "Diagnostics", nullptr, true, "Off" };
  s_items[4] = ui::MenuItem{ "New world", nullptr, true, nullptr };
  s_items[5] = ui::MenuItem{ "Quit to title", nullptr, true, nullptr };
  s_menu.open("Paused", s_items, 6);
  s_menu.move(1);
}

// touchpad::draw over a frame, counting odd calls and checking the unit.
static int s_odd = 0, s_unitMoved = 0;

static void pad(bool inPlay) {
  const int u = render::unit();
  render::resetOddCalls();
  touchpad::draw(inPlay);
  s_odd += render::oddCalls();
  if (render::unit() != u) ++s_unitMoved;
}

// ---- PNG (test_render.cpp's stored-block writer) ----------------------------

static uint32_t crc32(const uint8_t* p, size_t n, uint32_t c = 0) {
  c = ~c;
  for (size_t i = 0; i < n; ++i) {
    c ^= p[i];
    for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
  }
  return ~c;
}

static void writePng(const char* path, const uint16_t* swapped, int w, int h) {
  std::vector<uint8_t> raw;
  raw.reserve((size_t)h * (w * 3 + 1));
  for (int y = 0; y < h; ++y) {
    raw.push_back(0);
    for (int x = 0; x < w; ++x) {
      const uint16_t sw = swapped[(size_t)y * w + x];
      const uint16_t v = (uint16_t)((sw >> 8) | (sw << 8));
      const int r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
      raw.push_back((uint8_t)((r << 3) | (r >> 2)));
      raw.push_back((uint8_t)((g << 2) | (g >> 4)));
      raw.push_back((uint8_t)((b << 3) | (b >> 2)));
    }
  }
  std::vector<uint8_t> z = { 0x78, 0x01 };
  uint32_t a = 1, bsum = 0;
  for (uint8_t c : raw) { a = (a + c) % 65521; bsum = (bsum + a) % 65521; }
  for (size_t off = 0; off < raw.size();) {
    const size_t n = raw.size() - off > 65535 ? 65535 : raw.size() - off;
    z.push_back(off + n == raw.size() ? 1 : 0);
    z.push_back((uint8_t)(n & 0xFF)); z.push_back((uint8_t)(n >> 8));
    z.push_back((uint8_t)(~n & 0xFF)); z.push_back((uint8_t)((~n >> 8) & 0xFF));
    z.insert(z.end(), raw.begin() + off, raw.begin() + off + n);
    off += n;
  }
  const uint32_t adler = (bsum << 16) | a;
  for (int s = 24; s >= 0; s -= 8) z.push_back((uint8_t)(adler >> s));

  FILE* f = fopen(path, "wb");
  if (!f) return;
  auto be32 = [&](uint32_t v) { uint8_t b[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v }; fwrite(b, 1, 4, f); };
  auto chunk = [&](const char* tag, const std::vector<uint8_t>& d) {
    be32((uint32_t)d.size());
    std::vector<uint8_t> td(tag, tag + 4);
    td.insert(td.end(), d.begin(), d.end());
    fwrite(td.data(), 1, td.size(), f);
    be32(crc32(td.data(), td.size()));
  };
  static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
  fwrite(sig, 1, 8, f);
  std::vector<uint8_t> ihdr = { (uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
                                (uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h,
                                8, 2, 0, 0, 0 };
  chunk("IHDR", ihdr);
  chunk("IDAT", z);
  chunk("IEND", {});
  fclose(f);
}

static void dump(const char* name) {
  const char* dir = getenv("DW_DUMP");
  if (!dir) return;
  char path[512];
  snprintf(path, sizeof path, "%s/touch-%s.png", dir, name);
  writePng(path, s_comp.data(), render::OUT_W, render::OUT_H);
  printf("wrote %s\n", path);
}

// ---- checks -----------------------------------------------------------------

// Pixels that differ between two pictures, and how many of them lie outside
// every button box of the layout.
static void diff(const std::vector<uint16_t>& a, const std::vector<uint16_t>& b, bool inPlay,
                 int& changed, int& outside) {
  int n;
  const touchpad::Box* box = touchpad::layout(inPlay, n);
  changed = outside = 0;
  for (int y = 0; y < render::OUT_H; ++y)
    for (int x = 0; x < render::OUT_W; ++x) {
      const size_t i = (size_t)y * render::OUT_W + x;
      if (a[i] == b[i]) continue;
      ++changed;
      bool in = false;
      for (int k = 0; k < n && !in; ++k)
        in = x >= box[k].x && x < box[k].x + box[k].w && y >= box[k].y && y < box[k].y + box[k].h;
      if (!in) ++outside;
    }
}

// ---- tests ------------------------------------------------------------------

constexpr uint32_t SEED_A = 0xCA2DC4A7u;
constexpr uint32_t SEED_B = 4242u;

// Nothing wired: the board's frame is the same picture it was before touch.
static void test_touch_off_draws_nothing(void) {
  bringUp();
  fresh(SEED_A); noon(s_g);
  game::Input none;
  game::tick(s_g, none);
  s_touch = false;
  fields([] { playFrame(s_g); });
  const std::vector<uint16_t> plain = s_comp;
  touchpad::setPressed(touchpad::btnBit(touchpad::B_UP));
  s_odd = s_unitMoved = 0;
  fields([] { playFrame(s_g); pad(true); });
  touchpad::setPressed(0);
  TEST_ASSERT_TRUE_MESSAGE(plain == s_comp, "touch not ready, yet the frame changed");
  TEST_ASSERT_EQUAL_INT(0, s_unitMoved);
}

// Play, nothing pressed and then three pressed (move, mine and look at once).
static void test_play_outlines(void) {
  bringUp();
  fresh(SEED_A); noon(s_g);
  game::Input none;
  game::tick(s_g, none);
  s_touch = false;
  fields([] { playFrame(s_g); });
  const std::vector<uint16_t> plain = s_comp;

  s_touch = true;
  s_odd = s_unitMoved = 0;
  touchpad::setPressed(0);
  fields([] { playFrame(s_g); pad(true); });
  dump("play");
  const std::vector<uint16_t> up = s_comp;
  int changed, outside;
  diff(plain, up, true, changed, outside);
  printf("play: %d pixels changed, %d outside the boxes\n", changed, outside);
  TEST_ASSERT_TRUE(changed > 0);
  TEST_ASSERT_EQUAL_INT(0, outside);
  TEST_ASSERT_TRUE(touchpad::playLayout());

  using touchpad::btnBit;
  touchpad::setPressed(btnBit(touchpad::B_UP) | btnBit(touchpad::B_MINE) | btnBit(touchpad::B_LUP));
  fields([] { playFrame(s_g); pad(true); });
  touchpad::setPressed(0);
  dump("play-pressed");
  diff(plain, s_comp, true, changed, outside);
  TEST_ASSERT_EQUAL_INT(0, outside);
  diff(up, s_comp, true, changed, outside);
  printf("play pressed: %d pixels differ from nothing pressed\n", changed);
  TEST_ASSERT_TRUE(changed > 0);

  s_touch = false;
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_odd, "a touch button draws at an odd x or width");
  TEST_ASSERT_EQUAL_INT(0, s_unitMoved);
}

// A menu: the arrows, BACK and OK over the pause card, BACK and OK pressed.
static void test_menu_outlines(void) {
  bringUp();
  fresh(SEED_B); noon(s_g);
  openPause();
  s_touch = false;
  fields([] { pauseFrame(); });
  const std::vector<uint16_t> plain = s_comp;

  s_touch = true;
  s_odd = s_unitMoved = 0;
  touchpad::setPressed(0);
  fields([] { pauseFrame(); pad(false); });
  dump("menu");
  int changed, outside;
  diff(plain, s_comp, false, changed, outside);
  printf("menu: %d pixels changed, %d outside the boxes\n", changed, outside);
  TEST_ASSERT_TRUE(changed > 0);
  TEST_ASSERT_EQUAL_INT(0, outside);
  TEST_ASSERT_FALSE(touchpad::playLayout());

  touchpad::setPressed(touchpad::btnBit(touchpad::B_BACK) | touchpad::btnBit(touchpad::B_OK));
  fields([] { pauseFrame(); pad(false); });
  touchpad::setPressed(0);
  dump("menu-pressed");
  diff(plain, s_comp, false, changed, outside);
  TEST_ASSERT_EQUAL_INT(0, outside);

  s_touch = false;
  touchpad::draw(true);   // back to the play layout for whatever runs next
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_odd, "a touch button draws at an odd x or width");
  TEST_ASSERT_EQUAL_INT(0, s_unitMoved);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_touch_off_draws_nothing);
  RUN_TEST(test_play_outlines);
  RUN_TEST(test_menu_outlines);
  return UNITY_END();
}
