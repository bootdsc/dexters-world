// touch_ft6336.cpp — see touch_ft6336.h. Reads only; nothing is written to the chip.
#include "touch_ft6336.h"

#include <M5Cardputer.h>

namespace ft6336 {

namespace {

constexpr uint8_t ADDR = 0x38;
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
uint32_t s_rstUs = 0;    // micros() when reset went low
uint32_t s_relMs = 0;    // millis() when it was let go
uint32_t s_nextMs = 0;   // the next probe

// Where the chip is looked for, in order. Bus 0 is the internal bus on the EXT
// header (M5's In_I2C, port 1, SDA G8, SCL G9), the one the keyboard reader
// uses; nothing else there sits at 0x38 (TCA8418 0x34, ES8311 0x18, BMI270
// 0x68). The rest go through Ex_I2C on port 0: every pairing of the free
// header pins G6, G7 and G15 (G7 on the header is unverified), the Grove port last. Only an address check is sent
// until one ACKs.
struct Pins { int8_t sda, scl; };
constexpr Pins EX_PINS[] = { {15, 6}, {6, 15}, {2, 1} };
constexpr int  N_EX = sizeof(EX_PINS) / sizeof(EX_PINS[0]);

int8_t s_found = -1;   // 0 In_I2C, 1..N_EX an Ex_I2C pair; -1 not yet
int    s_ex = 0;       // the next Ex_I2C pair to try
bool   s_exOpen = false;

bool readRegs(uint8_t reg, uint8_t* buf, size_t n, uint32_t hz) {
  if (s_found == 0) return m5::In_I2C.readRegister(ADDR, reg, buf, n, hz);
  return m5::Ex_I2C.readRegister(ADDR, reg, buf, n, hz);
}

// One look: the internal bus, then the next Ex_I2C pair. True when found.
bool look() {
  if (m5::In_I2C.scanID(ADDR, HZ_SLOW)) { s_found = 0; return true; }
  const Pins pp = EX_PINS[s_ex];
  if (s_exOpen) m5::Ex_I2C.release();
  s_exOpen = m5::Ex_I2C.begin(I2C_NUM_0, pp.sda, pp.scl);
  if (s_exOpen && m5::Ex_I2C.scanID(ADDR, HZ_SLOW)) {
    s_found = (int8_t)(1 + s_ex);
    return true;
  }
  s_ex = (s_ex + 1) % N_EX;
  return false;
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
  if (s_exOpen) m5::Ex_I2C.release();
  s_exOpen = false;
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
  if (look()) probe();   // answers at once where the chip is already up
  s.bus = s_found;
  s_nextMs = s_relMs + TRSI_MS;
  s.bootUs = micros() - t0;
}

void service() {
  if (s.done) return;
  const uint32_t ms = millis();
  if ((int32_t)(ms - s_nextMs) < 0) return;
  // Until something ACKs, each turn looks on the internal bus and the next
  // Ex_I2C pair while the chip comes out of reset.
  if (s_found >= 0 || look()) probe();
  s.bus = s_found;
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
