// =============================================================================
//  app.h — the screens, the fixed timestep, and one frame of the game
//
//  The simulation runs at a fixed 60 Hz and the picture runs as fast as the
//  panel takes it. They are separate on purpose: letting the physics inherit
//  the frame's jitter would make mining speed and mob speed depend on how much
//  of the world is on screen. game::tick() is handed a count, never a delta.
// =============================================================================
#pragma once

namespace app {

// Settings out of NVS, and the title caption. After hal::begin.
void begin();

// One frame: input, catch-up ticks, the screen drawn into the framebuffer,
// sound. Does not present; main.cpp does that, so the timing around it stays
// in one place.
void frame();

// False when the last frame() drew nothing: a still screen (title, credits,
// controls, a card with nothing moving behind it) whose two fields are already
// on the glass. main.cpp then sends nothing; the browser may ignore it, since
// the framebuffer still holds the picture.
bool frameChanged();

}  // namespace app
