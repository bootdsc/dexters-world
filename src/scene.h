// =============================================================================
//  scene.h — the world as it stands, drawn into the framebuffer
//
//  The play screen draws it live; the pause, craft, book and death cards draw
//  it frozen behind themselves. The host render tests draw it too, which is
//  why it lives here rather than inside the app.
// =============================================================================
#pragma once

#include "game.h"

namespace scene {

// Terrain, sky, mobs, drops, particles, the hand and the hurt border. Not the
// crosshair or the HUD: the caller decides those per screen.
// hand false leaves out the held item, for a card drawn over the scene.
// live false is the world frozen behind a card or the console: no screen
// shake (a frozen shake would bob forever), and the frame is not one the
// frame-time governor learns from.
void draw(const game::State& s, bool hand = true, bool live = true);

}  // namespace scene
