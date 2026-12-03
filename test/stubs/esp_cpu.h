// Host stand-in for the cycle counter: the x86 time stamp counter, so a
// measure run built with DEV_SERIAL can split the world pass the way the
// board's telemetry does. Only the shares mean anything; the rates differ.
#pragma once

#include <stdint.h>
#include <x86intrin.h>

inline uint32_t esp_cpu_get_cycle_count() { return (uint32_t)__rdtsc(); }
