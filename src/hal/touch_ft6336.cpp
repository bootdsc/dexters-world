// touch_ft6336.cpp — see touch_ft6336.h. Reads only; nothing is written to the chip.
#include "touch_ft6336.h"

#include <M5Cardputer.h>

namespace ft6336 {

namespace {

constexpr uint8_t ADDR = 0x38;
constexpr int PIN_SDA = 2, PIN_SCL = 1;   // Grove yellow G2, white G1; pull-ups unverified
constexpr int PIN_RST = 6;                // EXT G6

constexpr uint8_t REG_STATUS = 0x02;      // TD_STATUS
constexpr uint8_t REG_P1     = 0x03;      // point 1, 03h..06h
constexpr uint8_t REG_P2     = 0x09;      // point 2, 09h..0Ch
constexpr uint8_t REG_CHIP   = 0xA3;      // ID_G_CIPHER
constexpr uint8_t REG_FIRM   = 0xA6;      // FIRMID
constexpr uint8_t REG_VENDOR = 0xA8;      // ID_G_FT5201ID

// The FT6336U datasheet's SCL range is 10 to 400 kHz. Probes go at 100; polls
// at 400 when the chip ID reads back the same at it.
constexpr uint32_t HZ_SLOW = 100000, HZ_FAST = 400000;

constexpr uint32_t TRST_US   = 5000;   // reset low, at least
constexpr uint32_t TRSI_MS   = 300;    // reset release to the first reply
constexpr uint32_t RETRY_MS  = 100;
constexpr uint32_t WINDOW_MS = 1500;   // probing stops this long after release

// What counts as an FT6x36 answering. Chip IDs at A3h from Adafruit_FT6206:
// 0x06 FT6206, 0x36 FT6236, 0x64 FT6236U and FT6336U; FocalTech's vendor ID
// at A8h is 0x11 there too. Some modules carry another chip ID (an Elecrow
// FT6336 failed an FT6X36 driver's ID check), which the vendor ID covers. A
// chip that answers with neither is reported by the dev build and left alone.
constexpr uint8_t KNOWN_CHIP[] = { 0x06, 0x36, 0x64 };
constexpr uint8_t VENDOR_FOCALTECH = 0x11;

Stats    s;
bool     s_adv = false;
bool     s_bus = false;
uint32_t s_rstUs = 0;    // micros() when reset went low
uint32_t s_relMs = 0;    // millis() when it was let go
uint32_t s_nextMs = 0;   // the next probe

bool readRegs(uint8_t reg, uint8_t* buf, size_t n, uint32_t hz) {
  return m5::Ex_I2C.readRegister(ADDR, reg, buf, n, hz);
}

bool known(uint8_t chip, uint8_t vendor) {
  if (chip == 0x00 || chip == 0xFF) return false;
  for (uint8_t k : KNOWN_CHIP)
    if (chip == k) return true;
  return vendor == VENDOR_FOCALTECH;
}

// One probe: chip ID, firmware, vendor ID. With nothing on the bus the first
// read ends at the address NACK.
void probe() {
  const uint32_t t0 = micros();
  ++s.probes;
  uint8_t chip = 0, firm = 0, vendor = 0;
  if (readRegs(REG_CHIP, &chip, 1, HZ_SLOW) && readRegs(REG_FIRM, &firm, 1, HZ_SLOW) &&
      readRegs(REG_VENDOR, &vendor, 1, HZ_SLOW)) {
    s.answered = true;
    s.chip = chip;
    s.firm = firm;
    s.vendor = vendor;
    if (known(chip, vendor)) {
      uint8_t again = 0;
      s.hz = (readRegs(REG_CHIP, &again, 1, HZ_FAST) && again == chip) ? HZ_FAST : HZ_SLOW;
      s.ready = true;
      s.done = true;
    }
  }
  s.probeUs += micros() - t0;
}

// The window closed with no known chip: the port is let go and never polled.
void giveUp() {
  s.done = true;
  if (s_bus) m5::Ex_I2C.release();
  s_bus = false;
}

}  // namespace

void holdReset() {
  s_adv = M5.getBoard() == m5::board_t::board_M5CardputerADV;
  if (!s_adv) return;
  pinMode(PIN_RST, OUTPUT);
  digitalWrite(PIN_RST, LOW);
  s_rstUs = micros();
}

void begin() {
  if (!s_adv) {
    s.done = true;
    return;
  }
  const uint32_t t0 = micros();
  // The panel's init takes far longer than Trst, so this wait is normally none.
  while ((uint32_t)(micros() - s_rstUs) < TRST_US) {}
  digitalWrite(PIN_RST, HIGH);
  s_relMs = millis();
  s_bus = m5::Ex_I2C.begin(I2C_NUM_0, PIN_SDA, PIN_SCL);
  if (s_bus) {
    probe();   // answers at once where CTP_RST is not wired and the chip is up
    s_nextMs = s_relMs + TRSI_MS;
  } else {
    s.done = true;
  }
  s.bootUs = micros() - t0;
}

void service() {
  if (s.done) return;
  const uint32_t ms = millis();
  if ((int32_t)(ms - s_nextMs) < 0) return;
  probe();
  s_nextMs = ms + RETRY_MS;
  if (!s.ready && (uint32_t)(ms - s_relMs) >= WINDOW_MS) giveUp();
}

bool ready() { return s.ready; }

int poll(Raw out[2]) {
  if (!s.ready) return 0;
  const uint32_t t0 = micros();
  int n = 0;
  uint8_t st = 0;
  if (readRegs(REG_STATUS, &st, 1, s.hz)) {
    const int count = st & 0x0F;
    for (int i = 0; i < count && i < 2; ++i) {
      uint8_t q[4];
      if (!readRegs(i ? REG_P2 : REG_P1, q, 4, s.hz)) break;
      // Event, bits 7:6: 00 down, 01 up, 10 contact, 11 none. An up still
      // counts this frame, so a tap shorter than a frame is one press.
      if ((q[0] >> 6) == 3) continue;
      out[n].x  = (uint16_t)(((q[0] & 0x0F) << 8) | q[1]);
      out[n].y  = (uint16_t)(((q[2] & 0x0F) << 8) | q[3]);
      out[n].id = (uint8_t)(q[2] >> 4);
      ++n;
    }
  }
  s.points = (uint8_t)n;
  s.pollUs = micros() - t0;
  if (s.pollUs > s.pollMaxUs) s.pollMaxUs = s.pollUs;
  return n;
}

const Stats& stats() { return s; }

void noteLanding(const Raw& raw, int x, int y, int btn, uint32_t taps) {
  s.taps = taps;
  s.landRawX = raw.x;
  s.landRawY = raw.y;
  s.landX = (int16_t)x;
  s.landY = (int16_t)y;
  s.landBtn = (int8_t)btn;
}

}  // namespace ft6336
