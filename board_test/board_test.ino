/*
 * board_test: bring-up test for a freshly soldered board (XIAO ESP32-S3 + TNT-7105-QN, see ../pcb).
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Never transmits. Prints PASS/FAIL per check, repeating every 5 s. Run it with ./run.sh PORT.
 *
 * GIO1/GIO2/CKO continuity: the A7105 is told to drive each pin low, then high (output inverted),
 * with the ESP32's pull resistor set AGAINST the expected level, so an open joint fails. While one
 * pin moves the other two are held still, so a solder bridge between them fails too.
 * Register 0x15 (deviation) is not used for readback: it always reads 0x00.
 */
#define PIN_GIO1 44
#define PIN_SDIO  7
#define PIN_SCK   8
#define PIN_SCS   9
#define PIN_GIO2  2
#define PIN_CKO   1

void wb(uint8_t v) {
  pinMode(PIN_SDIO, OUTPUT);
  for (int i = 7; i >= 0; i--) {
    digitalWrite(PIN_SDIO, (v >> i) & 1);
    digitalWrite(PIN_SCK, HIGH); delayMicroseconds(1);
    digitalWrite(PIN_SCK, LOW);  delayMicroseconds(1);
  }
}
uint8_t rb() {
  pinMode(PIN_SDIO, INPUT);
  uint8_t v = 0;
  for (int i = 7; i >= 0; i--) {
    digitalWrite(PIN_SCK, HIGH); delayMicroseconds(1);
    v |= (digitalRead(PIN_SDIO) & 1) << i;
    digitalWrite(PIN_SCK, LOW);  delayMicroseconds(1);
  }
  return v;
}
void wr(uint8_t r, uint8_t v) { digitalWrite(PIN_SCS, LOW); wb(r); wb(v); digitalWrite(PIN_SCS, HIGH); }
uint8_t rd(uint8_t r) { digitalWrite(PIN_SCS, LOW); wb(0x40 | r); uint8_t v = rb(); digitalWrite(PIN_SCS, HIGH); return v; }
void strobe(uint8_t c) { digitalWrite(PIN_SCS, LOW); wb(c); digitalWrite(PIN_SCS, HIGH); }

static const uint8_t REGS[0x32] = {   // same table as loox_tx.ino
  0xFF,0x42,0x00,0x14,0x00,0xFF,0xFF,0x00,0x00,0x00,0x00,0x01,0x21,0x05,0x00,0x50,
  0x9E,0x4B,0x00,0x02,0x16,0x2B,0x12,0x00,0x62,0x80,0x80,0x00,0x0A,0x32,0xC3,0x0F,
  0x13,0xC3,0x00,0xFF,0x00,0x00,0x3B,0x00,0x17,0x47,0x80,0x03,0x01,0x45,0x18,0x00,
  0x01,0x0F
};
bool all;
void res(const char *n, bool ok, const String &d) {
  all &= ok; Serial.printf("%s  %-10s %s\n", ok ? "PASS" : "FAIL", n, d.c_str());
}

void spiTest() {
  int bad = 0, n = 2000; uint32_t first = 0, got = 0;
  for (int k = 0; k < n; k++) {
    uint32_t w = esp_random(), r = 0;
    digitalWrite(PIN_SCS, LOW); wb(0x06); for (int i = 3; i >= 0; i--) wb(w >> (8 * i)); digitalWrite(PIN_SCS, HIGH);
    digitalWrite(PIN_SCS, LOW); wb(0x46); for (int i = 0; i < 4; i++) r = (r << 8) | rb(); digitalWrite(PIN_SCS, HIGH);
    if (r != w && !bad++) { first = w; got = r; }
  }
  char b[90]; snprintf(b, sizeof b, "%d random ID write/reads, %d wrong (first %08lX read %08lX)", n, bad, (unsigned long)first, (unsigned long)got);
  res("SPI", bad == 0, b);
}

void calTest(uint8_t ch) {
  strobe(0xA0); delay(1);
  wr(0x02, 0x01); int t1 = 0; while ((rd(0x02) & 1) && t1 < 200) { delay(1); t1++; }
  wr(0x0F, ch);
  wr(0x02, 0x02); int t2 = 0; while ((rd(0x02) & 2) && t2 < 200) { delay(1); t2++; }
  uint8_t f = rd(0x22), v = rd(0x25);
  char b[90]; snprintf(b, sizeof b, "ch 0x%02X IF 0x%02X VCO 0x%02X, %d/%d ms", ch, f, v, t1, t2);
  // FBCF = 0x22 bit 4, VBCF = 0x25 bit 3: calibration-failed flags
  res("CAL", t1 < 200 && t2 < 200 && f && v && !(f & 0x10) && !(v & 0x08), b);
}

const uint8_t P[3] = {PIN_GIO1, PIN_GIO2, PIN_CKO};
const char *PN[3] = {"GIO1", "GIO2", "CKO"};
// WTR is low in standby; bit 1 inverts, bit 0 enables. CKO has its own layout (invert bit 2, enable bit 1).
void drive(int i, bool hi) {
  if (i == 0) wr(0x0B, hi ? 0x03 : 0x01);
  if (i == 1) wr(0x0C, hi ? 0x03 : 0x01);
  if (i == 2) wr(0x0A, hi ? 0x0E : 0x0A);
}
void pinTest() {
  strobe(0xA0);
  for (int i = 0; i < 3; i++) {
    int ok = 0, still = 0;
    for (int k = 0; k < 50; k++) for (int hi = 0; hi < 2; hi++) {
      for (int j = 0; j < 3; j++) if (j != i) { drive(j, !hi); pinMode(P[j], INPUT); }
      drive(i, hi); pinMode(P[i], hi ? INPUT_PULLDOWN : INPUT_PULLUP); delayMicroseconds(100);
      ok += digitalRead(P[i]) == hi;
      for (int j = 0; j < 3; j++) if (j != i) still += digitalRead(P[j]) == !hi;
    }
    char b[80]; snprintf(b, sizeof b, "follows chip %d/100, neighbours opposite %d/200", ok, still);
    res(PN[i], ok == 100 && still == 200, b);
  }
  for (int i = 0; i < 3; i++) pinMode(P[i], INPUT);
}

void rssiTest() {
  wr(0x0A, 0); wr(0x0B, 1); strobe(0xA0); strobe(0xC0); delay(5);
  int lo = 255, hi = 0; long sum = 0;
  for (int i = 0; i < 1000; i++) { int r = rd(0x1D); lo = min(lo, r); hi = max(hi, r); sum += r; delay(1); }
  strobe(0xA0);
  char b[90]; snprintf(b, sizeof b, "min 0x%02X max 0x%02X mean 0x%02X (lower = stronger)", lo, hi, (int)(sum / 1000));
  res("RSSI", lo != hi && lo > 0 && lo < 0xF0, b);
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_SCS, OUTPUT); digitalWrite(PIN_SCS, HIGH);
  pinMode(PIN_SCK, OUTPUT); digitalWrite(PIN_SCK, LOW);
  delay(1500);
}
void loop() {
  Serial.println("\n=== board_test: Loox PCB v1 ===");
  all = true;
  wr(0x00, 0); delay(10);
  for (uint8_t r = 0; r <= 0x31; r++) if (r != 0 && r != 5 && r != 6 && REGS[r] != 0xFF) wr(r, REGS[r]);
  wr(0x0E, 0x27);
  spiTest();
  calTest(0x01); calTest(0x64); calTest(0xA0);
  pinTest();
  wr(0x0F, 0x64);
  rssiTest();
  Serial.printf("RESULT %s\n", all ? "ALL PASS" : "FAILED");
  delay(5000);
}
