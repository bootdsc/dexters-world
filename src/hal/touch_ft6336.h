// =============================================================================
//  touch_ft6336.h — the 3.5" module's capacitive touch controller, on Grove
//
//  A FocalTech FT6336U at I2C 0x38 (the panel vendor's wiki; UNVERIFIED on this
//  unit), on the ADV's Grove port: CTP_SDA to G2, CTP_SCL to G1, CTP_RST to G6
//  on the EXT header (docs/HARDWARE.md has the table). CTP_INT is not used: the
//  points are polled once a frame. The bus is M5Unified's Ex_I2C, I2C_NUM_0;
//  the keyboard's bus (G8, G9, I2C_NUM_1) is never touched.
//
//  Registers, from FocalTech's "Application Note for CTPM" (AN_CTPM_Standard,
//  v0.7): 02h TD_STATUS (touch count in bits 3:0), 03h..06h point 1 (event in
//  03h bits 7:6, X[11:8] in 03h bits 3:0, X low in 04h, touch ID in 05h bits
//  7:4, Y[11:8] in 05h bits 3:0, Y low in 06h), 09h..0Ch point 2 the same way,
//  A3h ID_G_CIPHER (chip ID), A6h FIRMID, A8h ID_G_FT5201ID (vendor ID). Only
//  those are read, and nothing is ever written.
//
//  Boot: G6 low for at least 5 ms (the FT6336U datasheet's Trst), then high,
//  then one probe. The datasheet gives the chip 300 ms after reset (Trsi), so
//  service() probes again every 100 ms until 1.5 s after the release. With
//  nothing wired each probe is one address NACK; after the window it stops.
// =============================================================================
#pragma once

#include <stdint.h>

namespace ft6336 {

struct Raw {
  uint16_t x, y;   // the controller's own axes, 12 bits
  uint8_t  id;     // touch ID, 0..15
};

struct Stats {
  bool     ready = false;    // answered with a known ID
  bool     done = false;     // the probe window is over, ready or not
  bool     answered = false; // something ACKed at 0x38, known ID or not
  int8_t   bus = -1;         // -1 none; 0 G8/G9; 1..7 EX_PINS (SDA,SCL): 15,6 6,15 15,7 7,15 6,7 7,6, Grove 2,1
  uint8_t  chip = 0, firm = 0, vendor = 0;
  uint32_t hz = 0;           // the bus clock kept for polling
  uint16_t probes = 0;       // probes sent
  uint32_t bootUs = 0;       // begin()'s own time, reset and first probe
  uint32_t probeUs = 0;      // every probe together, boot's included
  uint32_t pollUs = 0;       // the last poll
  uint32_t pollMaxUs = 0;    // the worst poll since boot
  uint8_t  points = 0;       // fingers in the last poll

  // Landings, noted by hal_cardputer.cpp's finger tracker, for the dev build's
  // [tap] line: the count since boot and the last one, raw and on the canvas.
  uint32_t taps = 0;
  uint16_t landRawX = 0, landRawY = 0;
  int16_t  landX = 0, landY = 0;
  int8_t   landBtn = -1;     // touch_layout.h's Btn, -1 for none
};

// The ADV only: G6 is a keyboard line on the first Cardputer. holdReset()
// right after M5Cardputer.begin(), begin() once the panel is up.
void holdReset();
void begin();
void service();                 // from hal::update(), before poll()
bool ready();
int  poll(Raw out[2]);          // this frame's fingers, 0..2
const Stats& stats();
void noteLanding(const Raw& raw, int x, int y, int btn, uint32_t taps);

}  // namespace ft6336
