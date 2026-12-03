// Host tests for the board's touch layer (src/hal/touch_layout.h): the raw
// point to canvas mapping and its worked examples, the button layouts against
// the HUD they sit over, the hit test, a raw point through to its button under
// every orientation, and the finger rules the browser pad keeps (press on
// landing, slide follows, CMD only on landing, the hotbar tap, two fingers).
// Run with:  pio test -e native
#include <unity.h>

#include "hal/touch_layout.h"

using namespace touchpad;

void setUp(void) {}
void tearDown(void) {}

// ---- mapping ----------------------------------------------------------------

// The worked example in touch_layout.h, with the shipped ORIENT.
static void test_default_orientation_worked_example(void) {
  TEST_ASSERT_TRUE(ORIENT.swap);
  TEST_ASSERT_TRUE(ORIENT.flipX);
  TEST_ASSERT_FALSE(ORIENT.flipY);
  int x, y;
  toCanvas(0, 0, ORIENT, x, y);
  TEST_ASSERT_EQUAL_INT(479, x);
  TEST_ASSERT_EQUAL_INT(0, y);
  toCanvas(319, 479, ORIENT, x, y);
  TEST_ASSERT_EQUAL_INT(0, x);
  TEST_ASSERT_EQUAL_INT(319, y);
  // The middle: raw (160, 240) swaps to (240, 160), flipX makes it (239, 160).
  toCanvas(160, 240, ORIENT, x, y);
  TEST_ASSERT_EQUAL_INT(239, x);
  TEST_ASSERT_EQUAL_INT(160, y);
}

// No swap or flip: the portrait range stretched over the landscape canvas.
// Raw (319, 479): x = 319 * 480 / 320 = 478, y = 479 * 320 / 480 = 319.
static void test_plain_orientation_scales(void) {
  const Orient plain = { false, false, false };
  int x, y;
  toCanvas(0, 0, plain, x, y);
  TEST_ASSERT_EQUAL_INT(0, x);
  TEST_ASSERT_EQUAL_INT(0, y);
  toCanvas(319, 479, plain, x, y);
  TEST_ASSERT_EQUAL_INT(478, x);
  TEST_ASSERT_EQUAL_INT(319, y);
  // flipY alone mirrors top and bottom.
  const Orient fy = { false, false, true };
  toCanvas(0, 0, fy, x, y);
  TEST_ASSERT_EQUAL_INT(0, x);
  TEST_ASSERT_EQUAL_INT(319, y);
}

// Points off the raw range land on the canvas edge, never off it.
static void test_mapping_clamps(void) {
  int x, y;
  toCanvas(-5, 9999, ORIENT, x, y);   // clamped to (0, 479): swap (479, 0), flipX (0, 0)
  TEST_ASSERT_EQUAL_INT(0, x);
  TEST_ASSERT_EQUAL_INT(0, y);
  for (int o = 0; o < 8; ++o) {
    const Orient or_ = { (o & 1) != 0, (o & 2) != 0, (o & 4) != 0 };
    for (int rx = -40; rx <= 4095; rx += 37)
      for (int ry = -40; ry <= 4095; ry += 41) {
        toCanvas(rx, ry, or_, x, y);
        TEST_ASSERT_TRUE(x >= 0 && x < CANVAS_W && y >= 0 && y < CANVAS_H);
      }
  }
}

// ---- layouts ----------------------------------------------------------------

static void checkLayout(bool inPlay) {
  int n;
  const Box* b = layout(inPlay, n);
  TEST_ASSERT_TRUE(n > 0);
  for (int i = 0; i < n; ++i) {
    const Box& a = b[i];
    // Even columns: the board stores every other one.
    TEST_ASSERT_EQUAL_INT(0, a.x & 1);
    TEST_ASSERT_EQUAL_INT(0, a.w & 1);
    // On the canvas with the hit pad, under the top band, over the hearts and
    // the hotbar, and out of the middle columns (crosshair, mining bar).
    TEST_ASSERT_TRUE(a.x - HIT_PAD >= 0 && a.x + a.w + HIT_PAD <= CANVAS_W);
    TEST_ASSERT_TRUE(a.y - HIT_PAD >= 68);
    TEST_ASSERT_TRUE(a.y + a.h + HIT_PAD <= ui::HEART_Y);
    TEST_ASSERT_TRUE(a.y + a.h + HIT_PAD <= ui::BAR_Y - 2);
    TEST_ASSERT_TRUE(a.x + a.w + HIT_PAD <= 160 || a.x - HIT_PAD >= 320);
    // Big enough for a finger: 28 rows at the least.
    TEST_ASSERT_TRUE(a.w >= 28 && a.h >= 28);
    // No two padded boxes overlap, so every point has one answer.
    for (int j = i + 1; j < n; ++j) {
      const Box& c = b[j];
      const bool apart = a.x + a.w + HIT_PAD <= c.x - HIT_PAD || c.x + c.w + HIT_PAD <= a.x - HIT_PAD ||
                         a.y + a.h + HIT_PAD <= c.y - HIT_PAD || c.y + c.h + HIT_PAD <= a.y - HIT_PAD;
      TEST_ASSERT_TRUE_MESSAGE(apart, "two touch buttons overlap");
      TEST_ASSERT_TRUE(a.btn != c.btn);
    }
    // The middle of a box is that box's button, and so are its padded edges.
    TEST_ASSERT_EQUAL_INT(a.btn, hit(a.x + a.w / 2, a.y + a.h / 2, inPlay));
    TEST_ASSERT_EQUAL_INT(a.btn, hit(a.x - HIT_PAD, a.y - HIT_PAD, inPlay));
    TEST_ASSERT_EQUAL_INT(a.btn, hit(a.x + a.w + HIT_PAD - 1, a.y + a.h + HIT_PAD - 1, inPlay));
  }
}

static void test_play_layout(void) {
  checkLayout(true);
  TEST_ASSERT_EQUAL_INT(14, PLAY_N);
  // Every browser pad button is there once.
  uint16_t all = 0;
  for (int i = 0; i < PLAY_N; ++i) all |= btnBit(PLAY[i].btn);
  TEST_ASSERT_EQUAL_HEX16((uint16_t)(btnBit(B_BACK) - 1), all);
}

static void test_menu_layout(void) {
  checkLayout(false);
  uint16_t all = 0;
  for (int i = 0; i < MENU_N; ++i) {
    all |= btnBit(MENU[i].btn);
    // Beside the menu card (ui.cpp Menu::draw, card(96, top, 288, ...)), with
    // 2 px between a padded box and the card's outline.
    TEST_ASSERT_TRUE(MENU[i].x + MENU[i].w + HIT_PAD <= 96 - 2 || MENU[i].x - HIT_PAD >= 384 + 2);
  }
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_UP) | btnBit(B_DOWN) | btnBit(B_LEFT) | btnBit(B_RIGHT) |
                          btnBit(B_OK) | btnBit(B_BACK), all);
}

// The crosshair, the middle of the view and the hotbar are never a button.
static void test_middle_and_bar_are_not_buttons(void) {
  for (int inPlay = 0; inPlay < 2; ++inPlay) {
    TEST_ASSERT_EQUAL_INT(-1, hit(240, 160, inPlay));
    TEST_ASSERT_EQUAL_INT(-1, hit(200, 100, inPlay));
    TEST_ASSERT_EQUAL_INT(-1, hit(100, 300, inPlay));
    TEST_ASSERT_EQUAL_INT(-1, hit(400, 300, inPlay));
    TEST_ASSERT_EQUAL_INT(-1, hit(40, 20, inPlay));
  }
}

// ---- raw point to button ----------------------------------------------------

// The raw point toCanvas sends to canvas (x, y), within a pixel of scaling.
static void toRaw(int x, int y, const Orient& o, int& rx, int& ry) {
  if (o.flipX) x = CANVAS_W - 1 - x;
  if (o.flipY) y = CANVAS_H - 1 - y;
  const int uw = o.swap ? RAW_H : RAW_W, vh = o.swap ? RAW_W : RAW_H;
  const int u = x * uw / CANVAS_W, v = y * vh / CANVAS_H;
  rx = o.swap ? v : u;
  ry = o.swap ? u : v;
}

// Under every one of the eight orientations, a finger on the raw point under
// a button's middle reaches that button: changing ORIENT moves no button.
static void test_raw_to_button_every_orientation(void) {
  for (int o = 0; o < 8; ++o) {
    const Orient or_ = { (o & 1) != 0, (o & 2) != 0, (o & 4) != 0 };
    for (int inPlay = 0; inPlay < 2; ++inPlay) {
      int n;
      const Box* b = layout(inPlay, n);
      for (int i = 0; i < n; ++i) {
        int rx, ry, x, y;
        toRaw(b[i].x + b[i].w / 2, b[i].y + b[i].h / 2, or_, rx, ry);
        TEST_ASSERT_TRUE(rx >= 0 && rx < RAW_W && ry >= 0 && ry < RAW_H);
        toCanvas(rx, ry, or_, x, y);
        TEST_ASSERT_EQUAL_INT(b[i].btn, hit(x, y, inPlay));
      }
    }
  }
}

// The shipped ORIENT, by hand: OK's middle (442, 234) is raw (234, 37).
// toCanvas: swap (37, 234), scale (37, 234), flipX (442, 234).
static void test_raw_to_ok_by_hand(void) {
  int x, y;
  toCanvas(234, 37, ORIENT, x, y);
  TEST_ASSERT_EQUAL_INT(442, x);
  TEST_ASSERT_EQUAL_INT(234, y);
  TEST_ASSERT_EQUAL_INT(B_OK, hit(x, y, true));
  TEST_ASSERT_EQUAL_INT(B_OK, hit(x, y, false));
}

// ---- fingers ----------------------------------------------------------------

static Point at(int btn, bool inPlay, uint8_t id) {
  int n;
  const Box* b = layout(inPlay, n);
  for (int i = 0; i < n; ++i)
    if (b[i].btn == btn) return Point{ (int16_t)(b[i].x + b[i].w / 2), (int16_t)(b[i].y + b[i].h / 2), id };
  TEST_FAIL_MESSAGE("no such button");
  return Point{ 0, 0, id };
}

// Land, hold, slide, slide onto CMD, lift: as the browser pad.
static void test_one_finger(void) {
  Tracker t;
  Point p = at(B_UP, true, 0);
  Step s = t.step(&p, 1, true);
  TEST_ASSERT_TRUE(s.landing);
  TEST_ASSERT_EQUAL_INT(0, s.landIdx);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_UP), s.landed);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_UP), s.held);
  TEST_ASSERT_EQUAL_UINT32(1, t.taps);

  s = t.step(&p, 1, true);                       // held: no new landing
  TEST_ASSERT_FALSE(s.landing);
  TEST_ASSERT_EQUAL_HEX16(0, s.landed);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_UP), s.held);

  p = at(B_RIGHT, true, 0);                      // slide: the press follows
  s = t.step(&p, 1, true);
  TEST_ASSERT_FALSE(s.landing);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_RIGHT), s.held);

  p = at(B_CMD, true, 0);                        // slide onto CMD: nothing held
  s = t.step(&p, 1, true);
  TEST_ASSERT_EQUAL_HEX16(0, s.held);
  TEST_ASSERT_EQUAL_HEX16(0, s.landed);

  p = at(B_LEFT, true, 0);                       // and on to LEFT
  s = t.step(&p, 1, true);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_LEFT), s.held);

  s = t.step(nullptr, 0, true);                  // lift
  TEST_ASSERT_EQUAL_HEX16(0, s.held);
  TEST_ASSERT_FALSE(s.landing);
  TEST_ASSERT_EQUAL_UINT32(1, t.taps);
}

// CMD pressed by a landing is held until the finger lifts.
static void test_cmd_on_landing_only(void) {
  Tracker t;
  Point p = at(B_CMD, true, 3);
  Step s = t.step(&p, 1, true);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_CMD), s.landed);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_CMD), s.held);
  s = t.step(&p, 1, true);
  TEST_ASSERT_EQUAL_HEX16(0, s.landed);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_CMD), s.held);
}

// Move and turn at once, then one lifts and the other keeps its press.
static void test_two_fingers(void) {
  Tracker t;
  Point p[2] = { at(B_UP, true, 0), at(B_LUP, true, 1) };
  Step s = t.step(p, 2, true);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_UP) | btnBit(B_LUP), s.held);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_UP) | btnBit(B_LUP), s.landed);
  TEST_ASSERT_EQUAL_INT(1, s.landIdx);
  TEST_ASSERT_EQUAL_UINT32(2, t.taps);

  Point one = p[1];                              // the first finger lifts
  s = t.step(&one, 1, true);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_LUP), s.held);
  TEST_ASSERT_FALSE(s.landing);

  // It comes back on MINE while the other holds: the new one lands alone.
  Point q[2] = { p[1], at(B_MINE, true, 0) };
  s = t.step(q, 2, true);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_LUP) | btnBit(B_MINE), s.held);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_MINE), s.landed);
  TEST_ASSERT_EQUAL_INT(1, s.landIdx);
  TEST_ASSERT_EQUAL_UINT32(3, t.taps);

  // Both IDs change in one frame (two quick taps between polls): both land.
  Point r[2] = { at(B_JUMP, true, 5), at(B_BUILD, true, 6) };
  s = t.step(r, 2, true);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_JUMP) | btnBit(B_BUILD), s.held);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_JUMP) | btnBit(B_BUILD), s.landed);
  TEST_ASSERT_EQUAL_UINT32(5, t.taps);

  // More than two points: the controller reports two, the rest are ignored.
  Point many[3] = { r[0], r[1], at(B_OK, true, 7) };
  s = t.step(many, 3, true);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_JUMP) | btnBit(B_BUILD), s.held);
}

// A landing on a hotbar cell picks that slot; one anywhere else is a landing
// with no button.
static void test_hotbar_tap(void) {
  Tracker t;
  for (int k = 0; k < 10; ++k) {
    Point p{ (int16_t)(ui::BAR_X + ui::BAR_PITCH * k + ui::BAR_SLOT / 2),
             (int16_t)(ui::BAR_Y + ui::BAR_SLOT / 2), (uint8_t)k };
    Step s = t.step(&p, 1, true);
    TEST_ASSERT_TRUE(s.landing);
    TEST_ASSERT_EQUAL_UINT8(k + 1, s.slotPick);
    TEST_ASSERT_EQUAL_HEX16(0, s.held);
    s = t.step(&p, 1, true);                     // held: picks once
    TEST_ASSERT_EQUAL_UINT8(0, s.slotPick);
    t.step(nullptr, 0, true);
  }
  Point sky{ 240, 120, 0 };
  Step s = t.step(&sky, 1, true);
  TEST_ASSERT_TRUE(s.landing);
  TEST_ASSERT_EQUAL_UINT8(0, s.slotPick);
  TEST_ASSERT_EQUAL_HEX16(0, s.held | s.landed);
}

// The layout follows the screen: BACK's middle in a menu, (432, 102), is
// DROP in play.
static void test_menu_buttons(void) {
  Tracker t;
  Point p = at(B_BACK, false, 0);
  TEST_ASSERT_EQUAL_INT(432, p.x);
  TEST_ASSERT_EQUAL_INT(102, p.y);
  Step s = t.step(&p, 1, false);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_BACK), s.landed);
  t.step(nullptr, 0, false);
  s = t.step(&p, 1, true);
  TEST_ASSERT_EQUAL_HEX16(btnBit(B_DROP), s.landed);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_default_orientation_worked_example);
  RUN_TEST(test_plain_orientation_scales);
  RUN_TEST(test_mapping_clamps);
  RUN_TEST(test_play_layout);
  RUN_TEST(test_menu_layout);
  RUN_TEST(test_middle_and_bar_are_not_buttons);
  RUN_TEST(test_raw_to_button_every_orientation);
  RUN_TEST(test_raw_to_ok_by_hand);
  RUN_TEST(test_one_finger);
  RUN_TEST(test_cmd_on_landing_only);
  RUN_TEST(test_two_fingers);
  RUN_TEST(test_hotbar_tap);
  RUN_TEST(test_menu_buttons);
  return UNITY_END();
}
