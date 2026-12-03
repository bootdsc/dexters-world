// =============================================================================
//  hal/wavetables.h — the single-cycle waves hal::voice plays
//
//  Unsigned and centred on 128: the format M5's Speaker_Class::tone takes for
//  raw data. Signed is playRaw's, and mixing the two up is a silent distortion
//  rather than an error. Shared by every board so a tone sounds the same on the
//  Cardputer and in the browser.
// =============================================================================
#pragma once

#include <stdint.h>

namespace hal {

constexpr int WAVE_LEN = 16;

inline constexpr uint8_t kSquare[WAVE_LEN] = { 255,255,255,255,255,255,255,255,
                                                 0,  0,  0,  0,  0,  0,  0,  0 };
inline constexpr uint8_t kSaw[WAVE_LEN]    = {   0, 17, 34, 51, 68, 85,102,119,
                                               136,153,170,187,204,221,238,255 };
inline constexpr uint8_t kTri[WAVE_LEN]    = {   0, 32, 64, 96,128,160,192,224,
                                               255,224,192,160,128, 96, 64, 32 };
// A fixed cycle, so a "noise" burst is reproducible.
inline constexpr uint8_t kNoise[WAVE_LEN]  = {  17,203, 61,250,  8,144,231, 92,
                                               178, 35,255,119,  4,167, 76,212 };

inline constexpr const uint8_t* kWave[4] = { kSquare, kSaw, kTri, kNoise };

}  // namespace hal
