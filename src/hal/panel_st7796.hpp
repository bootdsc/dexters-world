// =============================================================================
//  panel_st7796.hpp -- the 3.5" 480x320 SPI module (ST7796S, IPS)
//
//  The black "3.5 TFT SPI 480x320 V1.0 Capacitive Touch" board. lcdwiki lists
//  it as ST7796 with an FT6336U touch controller; the touch side is not wired.
//
//  M5GFX carries no ST7796 and upstream LovyanGFX cannot be linked beside it
//  (both define lgfx::v1), so the power-up sequence lives here on top of
//  Panel_LCD, which does everything else: address windows, MADCTL, DMA.
//
//  The init list is LovyanGFX's Panel_ST7796 (FreeBSD licence, lovyan03) with
//  one byte changed, see B6 below. Measured on the first unit, 2026-11-14:
//    - the ID read does not answer (04h FFFFFFFF, D3h 00BEFF00), so the part
//      is named here rather than probed;
//    - the glass is IPS and wants inversion on (cfg.invert in the HAL);
//    - rotation 7 is the right way up with SS clear.
// =============================================================================
#pragma once

#include <M5GFX.h>
#include <lgfx/v1/panel/Panel_LCD.hpp>

namespace hal {

struct Panel_ST7796 : public lgfx::v1::Panel_LCD {
  Panel_ST7796() {
    // Portrait, as the controller sees it. setRotation turns it landscape.
    _cfg.memory_width  = _cfg.panel_width  = 320;
    _cfg.memory_height = _cfg.panel_height = 480;
    _cfg.dummy_read_pixel = 8;
  }

  // 16-bit colour over SPI, always: 307,200 bytes a frame.
  void setColorDepth_impl(lgfx::color_depth_t) override {
    _write_depth = lgfx::rgb565_2Byte;
    _read_depth  = lgfx::rgb888_3Byte;
  }

 protected:
  const uint8_t* getInitCommands(uint8_t listno) const override {
    static constexpr uint8_t list[] = {
        0xF0, 1, 0xC3,                  // command set control: unlock part I
        0xF0, 1, 0x96,                  //                      unlock part II
        0xB4, 1, 0x01,                  // 1-dot inversion
        // LovyanGFX sends 0x22 here: SS set, source scan reversed. On this
        // module that mirrors the picture top to bottom at rotation 7, so SS
        // stays clear.
        0xB6, 3, 0x80, 0x02, 0x3B,      // display function control
        0xE8, 8, 0x40, 0x8A, 0x00, 0x00, 0x29, 0x19, 0xA5, 0x33,
        0xC1, 1, 0x06,                  // power control 2
        0xC2, 1, 0xA7,                  // power control 3
        0xC5, 1 + CMD_INIT_DELAY, 0x18, 120,   // VCOM
        0xE0, 14, 0xF0, 0x09, 0x0B, 0x06, 0x04, 0x15, 0x2F,
                  0x54, 0x42, 0x3C, 0x17, 0x14, 0x18, 0x1B,
        0xE1, 14 + CMD_INIT_DELAY,
                  0xE0, 0x09, 0x0B, 0x06, 0x04, 0x03, 0x2B,
                  0x43, 0x42, 0x3B, 0x16, 0x14, 0x17, 0x1B, 120,
        0xF0, 1, 0x3C,                  // lock part I
        0xF0, 1, 0x69,                  // lock part II
        CMD_SLPOUT, 0 + CMD_INIT_DELAY, 130,
        CMD_IDMOFF, 0,
        CMD_DISPON, 0 + CMD_INIT_DELAY, 120,
        0xFF, 0xFF,
    };
    return listno == 0 ? list : nullptr;
  }
};

}  // namespace hal
