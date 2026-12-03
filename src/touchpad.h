// =============================================================================
//  touchpad.h — the board's on-screen touch buttons
//
//  Ghost outlines of the touch buttons, drawn over the frame where the board's
//  touch controller answered at boot (hal::touchReady), and nothing anywhere
//  else: the browser draws its own pad in the page. Where the buttons are and
//  what a finger on one does is hal/touch_layout.h, shared with the board's hal.
// =============================================================================
#pragma once

#include <stdint.h>

namespace touchpad {

// Called once a frame, after the screen and its HUD are drawn. inPlay picks the
// play layout (move, turn, act, build) over the menu one (arrows, OK, back).
void draw(bool inPlay);

// The layout the last draw() picked, so the next frame's taps are hit-tested
// against the buttons on the glass. Play until the first draw.
bool playLayout();

// The buttons under a finger, touch_layout.h's btnBit(Btn) mask, from the board's
// hal after each poll. A pressed button draws brighter and thicker.
void setPressed(uint16_t mask);

}  // namespace touchpad
