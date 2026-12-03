// touchpad.cpp — see touchpad.h. Draws nothing where hal::touchReady() is false.
#include "touchpad.h"

#include "hal/hal.h"
#include "hal/touch_layout.h"
#include "render.h"
#include "ui.h"

namespace touchpad {

namespace {

bool     s_play = true;
uint16_t s_pressed = 0;

inline int even(int v) { return v & ~1; }

const char* label(int b) {
  switch (b) {
    case B_PAUSE: return "PAUSE";
    case B_CMD:   return "CMD";
    case B_CRAFT: return "CRAFT";
    case B_DROP:  return "DROP";
    case B_LUP:   return "\x18LOOK";
    case B_LDOWN: return "\x19LOOK";
    case B_MINE:  return "MINE";
    case B_BUILD: return "BUILD";
    case B_JUMP:  return "JUMP";
    case B_OK:    return "OK";
    case B_BACK:  return "BACK";
    default:      return nullptr;
  }
}

// An arrow 16 across, centered in the box, with a dark copy 2 right and 1 down
// so it reads over sky and snow alike.
void arrow(const Box& b, uint16_t c) {
  const int cx = b.x + b.w / 2, cy = b.y + b.h / 2;
  for (int pass = 0; pass < 2; ++pass) {
    const uint16_t col = pass ? c : ui::theme::SHADOW;
    const int dx = pass ? 0 : 2, dy = pass ? 0 : 1;
    switch (b.btn) {
      case B_UP:    ui::triUp(even(cx - 8) + dx, cy - 5 + dy, 16, col); break;
      case B_DOWN:  ui::triDown(even(cx - 8) + dx, cy - 5 + dy, 16, col); break;
      case B_LEFT:  ui::triLeft(even(cx - 4) + dx, cy - 8 + dy, 16, col); break;
      case B_RIGHT: ui::triRight(even(cx - 4) + dx, cy - 8 + dy, 16, col); break;
      default: break;
    }
  }
}

// Up: a one-row gray outline and a light gray label, the view showing through.
// Pressed: the inside darkened, a two-row outline in the bright green and a
// near-white label, so brightness and weight say it, not the hue alone.
void button(const Box& b, bool on) {
  using namespace ui::theme;
  if (on) ui::roundDim(b.x, b.y, b.w, b.h, 128);
  ui::roundFrame(b.x, b.y, b.w, b.h, on ? GREEN_GLOW : GRAY, 4, on ? 2 : 1);
  const uint16_t c = on ? TEXT_HI : GRAY_LT;
  const char* s = label(b.btn);
  if (!s) {
    arrow(b, c);
    return;
  }
  const int tw = render::textWidth(s);
  render::textShadow(even(b.x + (b.w - tw) / 2), b.y + (b.h - 14) / 2, s, c);
}

}  // namespace

bool playLayout() { return s_play; }
void setPressed(uint16_t mask) { s_pressed = mask; }

void draw(bool inPlay) {
  s_play = inPlay;
  if (!hal::touchReady()) return;
  const int u = render::unit();
  render::setUnit(1);   // logical pixels, as the HUD lays out
  int n;
  const Box* b = layout(inPlay, n);
  for (int i = 0; i < n; ++i) button(b[i], (s_pressed & btnBit(b[i].btn)) != 0);
  render::setUnit(u);
}

}  // namespace touchpad
