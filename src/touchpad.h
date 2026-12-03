// =============================================================================
//  touchpad.h — the board's on-screen touch buttons
//
//  Ghost outlines of the touch buttons, drawn over the frame where the board's
//  touch controller answered at boot (hal::touchReady), and nothing anywhere
//  else: the browser draws its own pad in the page.
// =============================================================================
#pragma once

namespace touchpad {

// Called once a frame, after the screen and its HUD are drawn. inPlay picks the
// play layout (move, turn, act, build) over the menu one (arrows, OK, back).
void draw(bool inPlay);

}  // namespace touchpad
