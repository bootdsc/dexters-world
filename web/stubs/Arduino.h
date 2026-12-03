// Browser stand-in for the Arduino core: the clock, and the random number the
// app seeds a new world from.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <emscripten.h>

inline uint32_t micros() { return (uint32_t)(uint64_t)(emscripten_get_now() * 1000.0); }
inline uint32_t millis() { return (uint32_t)(uint64_t)emscripten_get_now(); }
inline void delay(uint32_t) {}
inline uint32_t esp_random() { return (uint32_t)(emscripten_random() * 4294967296.0); }
