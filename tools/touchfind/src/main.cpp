// Touch finder. The four EXT header lines the 3.5" panel leaves free are G6,
// G8, G9 and G15 (M5Stack Cardputer-Adv PinMap; G8 and G9 are also the
// internal bus: keyboard 0x34, ES8311 0x18, BMI270 0x68). The CTP's SDA, SCL,
// RST and INT go on those four in some order.
//
// Every 3 s, for each ordered SDA/SCL pair of the four, the other two are
// pulled up (a floating RST lets go) and every address 0x08..0x77 gets an
// address-only check. Nothing is written to any chip. Once 0x38 answers, its
// ID registers are read and touches are printed as they come.
#include <M5Cardputer.h>

namespace {

constexpr int PINS[] = { 6, 8, 9, 15 };
constexpr int GROVE_SDA = 2, GROVE_SCL = 1;
bool s_drive = false;   // second pass: G6 and G15 driven as a reset line
constexpr uint8_t FT = 0x38;
constexpr uint32_t HZ = 100000;

int  s_sda = -1, s_scl = -1;   // the pair the chip answered on
bool s_open = false;

void pullOthers(int sda, int scl) {
  for (int p : PINS) {
    if (p == sda || p == scl || p == 8 || p == 9) continue;
    if (s_drive) { pinMode(p, OUTPUT); digitalWrite(p, HIGH); }
    else pinMode(p, INPUT_PULLUP);
  }
}

void levels() {
  Serial.print("[levels]");
  for (int p : PINS) {
    if (p == 8 || p == 9) continue;   // the internal bus, held by its pull-ups
    pinMode(p, INPUT_PULLDOWN);
    delay(2);
    const int dn = digitalRead(p);
    pinMode(p, INPUT_PULLUP);
    delay(2);
    const int up = digitalRead(p);
    // 1/1 driven high, 0/0 driven low, 0/1 floating
    Serial.printf(" G%d=%d/%d", p, dn, up);
  }
  Serial.println();
}

bool openPair(int sda, int scl) {
  if (s_open) m5::Ex_I2C.release();
  pullOthers(sda, scl);
  s_open = m5::Ex_I2C.begin(I2C_NUM_0, sda, scl);
  return s_open;
}

bool scanPair(int sda, int scl) {
  bool hit = false;
  Serial.printf("[scan] SDA G%d SCL G%d:", sda, scl);
  if (!openPair(sda, scl)) { Serial.println(" begin failed"); return false; }
  int n = 0;
  for (uint8_t a = 0x08; a <= 0x77; ++a) {
    if (m5::Ex_I2C.scanID(a, HZ)) {
      Serial.printf(" 0x%02x", a);
      ++n;
      if (a == FT) hit = true;
    }
  }
  Serial.println(n ? "" : " none");
  return hit;
}

void readIds() {
  uint8_t chip = 0, firm = 0, vendor = 0;
  m5::Ex_I2C.readRegister(FT, 0xA3, &chip, 1, HZ);
  m5::Ex_I2C.readRegister(FT, 0xA6, &firm, 1, HZ);
  m5::Ex_I2C.readRegister(FT, 0xA8, &vendor, 1, HZ);
  Serial.printf("[found] SDA G%d SCL G%d chip=0x%02x firm=0x%02x vendor=0x%02x\n",
                s_sda, s_scl, chip, firm, vendor);
}

}  // namespace

void setup() {
  auto cfg = M5.config();
  M5Cardputer.begin(cfg, false);   // power and boards up; keyboard left alone
  Serial.begin(115200);
  delay(1500);
  Serial.println("[touchfind] start");
  // The internal bus is driven by M5's In_I2C on port 1; let it go so Ex_I2C
  // on port 0 can take G8 and G9 for their turn.
  m5::In_I2C.release();
}

void loop() {
  if (s_sda < 0) {
    s_drive = !s_drive;
    if (s_drive) {
      // Both read floating, so nothing drives them: safe to pulse as RST.
      pinMode(6, OUTPUT); pinMode(15, OUTPUT);
      digitalWrite(6, LOW); digitalWrite(15, LOW); delay(10);
      digitalWrite(6, HIGH); digitalWrite(15, HIGH); delay(300);
      Serial.println("[pass] G6 and G15 pulsed low, held high");
    } else {
      levels();
      Serial.println("[pass] G6 and G15 pulled up");
    }
    if (scanPair(GROVE_SDA, GROVE_SCL)) { s_sda = GROVE_SDA; s_scl = GROVE_SCL; }
    for (int a : PINS)
      for (int b : PINS) {
        if (a == b) continue;
        if (scanPair(a, b)) { s_sda = a; s_scl = b; }
      }
    if (s_sda >= 0) {
      openPair(s_sda, s_scl);
      readIds();
      Serial.println("[touchfind] tap the four corners, then the middle");
    } else {
      Serial.println("[touchfind] no 0x38 on any pair; again in 3 s");
      delay(3000);
    }
    return;
  }
  static uint32_t nextId = 0;
  if (millis() >= nextId) { readIds(); nextId = millis() + 5000; }
  uint8_t st = 0;
  if (!m5::Ex_I2C.readRegister(FT, 0x02, &st, 1, HZ)) {
    Serial.println("[err] read failed");
    delay(200);
    return;
  }
  const int count = st & 0x0F;
  for (int i = 0; i < count && i < 2; ++i) {
    uint8_t q[4];
    if (!m5::Ex_I2C.readRegister(FT, i ? 0x09 : 0x03, q, 4, HZ)) break;
    const int ev = q[0] >> 6;
    if (ev == 3) continue;
    Serial.printf("[touch] id=%d ev=%d x=%d y=%d\n", q[2] >> 4, ev,
                  ((q[0] & 0x0F) << 8) | q[1], ((q[2] & 0x0F) << 8) | q[3]);
  }
  delay(30);
}
