// =============================================================================
//  main.cpp — boot, and the frame loop
//
//  Dexter's World: a first-person survival raycaster on the M5Stack Cardputer
//  ADV and a 3.5" 480x320 panel. Built on Card Craft by REZOR (MIT).
//
//    app.cpp                the screens and one frame of the game
//    game.cpp, world.cpp    the simulation, host-tested
//    raycast.cpp            the column walker, host-tested
//    render/*.cpp           every pixel, and the panel output
//    hal/hal_cardputer.cpp  the board
//    devtools.cpp           the dev build's USB instruments
// =============================================================================
#include <Arduino.h>

#include "app.h"
#include "devtools.h"
#include "hal/hal.h"
#include "raycast.h"
#include "render.h"

namespace {

// Heap left to the libraries once the frame tail has taken what it can: NVS
// writes and the USB stack allocate as they run.
constexpr size_t KEEP_FREE = 16 * 1024;

uint32_t s_prevFrame = 0;

}  // namespace

void setup() {
  // Before anything else: the framebuffer is the largest block in the program,
  // and the display and keyboard libraries have not fragmented the heap yet.
  const bool got = render::reserve();

  hal::begin();
  raycast::init();
  if (!got) hal::fatal("NO MEMORY FOR THE FRAMEBUFFER");

  dev::begin();
  render::startTasks();
  app::begin();

  // Last: whatever the heap can spare once everything else is up.
  render::claimTail(KEEP_FREE);
  dev::reportBoot();
}

void loop() {
  const uint32_t t0 = micros();
  render::beginFrame();   // the other field, on the board
  app::frame();
  const uint32_t cpuUs = micros() - t0;

  dev::poll();          // before present: a screenshot reads the framebuffer
  if (!app::frameChanged()) {
    // A still screen already on the glass: nothing to send and no frame to
    // time. The sleep keeps the keyboard read about a hundred times a second
    // without spinning the core.
    s_prevFrame = 0;
    delay(10);
    return;
  }
  render::present();

  const uint32_t now = micros();
  if (s_prevFrame) dev::frameDone(now - s_prevFrame, cpuUs);
  s_prevFrame = now;
}
