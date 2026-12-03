// touchpad.cpp — see touchpad.h. Draws nothing until the board's touch is wired.
#include "touchpad.h"

#include "hal/hal.h"

namespace touchpad {

void draw(bool inPlay) {
  (void)inPlay;
  if (!hal::touchReady()) return;
}

}  // namespace touchpad
