// =============================================================================
//  devtools.h — the dev build's instruments, over USB
//
//  Frame-time telemetry, the screenshot responder, a fixed-seed benchmark and
//  single-key commands that pose scenes, so a frame rate can be measured the
//  same way twice and every screen photographed without anyone at the
//  keyboard. Built only with -D DEV_SERIAL (env dexter-dev); everywhere else
//  these are empty and cost nothing.
// =============================================================================
#pragma once

#include <stdint.h>

#include "game.h"

namespace dev {

#ifdef DEV_SERIAL

void begin();                       // the serial port, before anything prints
void reportBoot();                  // [mem] and [board], once setup is done
bool benching();                    // the benchmark is driving the player
void steer(game::Input& in);        // bench and held-look overrides
void poll();                        // one command off the wire, if one came
void musicChanged(bool on, int phase);
void frameDone(uint32_t frameUs, uint32_t cpuUs);

extern uint32_t g_usSfx;            // the mixer's slice of the frame

#else

inline void begin() {}
inline void reportBoot() {}
inline bool benching() { return false; }
inline void steer(game::Input&) {}
inline void poll() {}
inline void musicChanged(bool, int) {}
inline void frameDone(uint32_t, uint32_t) {}

#endif

}  // namespace dev
