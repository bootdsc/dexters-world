// Host stand-in for the Arduino core: a clock and nothing else.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <chrono>

inline uint32_t micros() {
  using namespace std::chrono;
  return (uint32_t)duration_cast<microseconds>(
      steady_clock::now().time_since_epoch()).count();
}
inline uint32_t millis() { return micros() / 1000u; }
inline void delay(uint32_t) {}
