/*
 * Häfele Loox transmitter: Seeed XIAO ESP32-S3 + TNT-7105-QN (AMICCOM A7105)
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Speaks the protocol of the Loox 4-channel remote, see ../../PROTOCOL.md. Type a word on the serial
 * port and press Enter; `help` lists them. Your remote's ID goes in config.h (see config.example.h).
 *
 * 2-FSK on 2450.0162 MHz (A7105 channel 0x64), 12.5 kbps, +/-187 kHz deviation, 122-bit frames repeated
 * every 14.88 ms while a button is held. The frame is not byte-aligned, so this uses the A7105's DIRECT
 * mode and bit-bangs the modulator input instead of using the packet engine.
 *
 * Wiring, picked at compile time:
 *   hand-wired (default):           SCS=D0, SCK=D8, SDIO=D10, GIO1=D9, GIO2=D1, CKO=D2
 *   ../../pcb/ (-DBOARD_PCB_V1):    GIO1=D7, SDIO=D8, SCK=D9, SCS=D10, GIO2=D1, CKO=D0
 */
#include "config.h"
static_assert(sizeof(LOOX_DEVICE_HDR) == 53, "config.h: LOOX_DEVICE_HDR must be the 52 bits of your own remote, see tools/find_remote_id.py");

#ifdef BOARD_PCB_V1
#define PIN_GIO1 44   // D7 (U0RXD — input at boot, so no glitch) — modulator data input in direct-mode TX
#define PIN_SDIO  7   // D8
#define PIN_SCK   8   // D9
#define PIN_SCS   9   // D10
#define PIN_GIO2  2   // D1
#define PIN_CKO   1   // D0
#else
#define PIN_SCS   1   // D0
#define PIN_SCK   7   // D8
#define PIN_SDIO  9   // D10
#define PIN_GIO1  8   // D9   — modulator data input during direct-mode TX
#define PIN_GIO2  2   // D1
#define PIN_CKO   3   // D2
#endif

#define REG_MODE          0x00
#define REG_MODE_CONTROL  0x01
#define REG_CALIB         0x02
#define REG_FIFO          0x05
#define REG_ID            0x06
#define REG_CKO           0x0A
#define REG_GPIO1         0x0B
#define REG_CLOCK         0x0D
#define REG_DATA_RATE     0x0E
#define REG_PLL1          0x0F
#define REG_TX_TEST       0x28
#define REG_IF_CALIB1     0x22
#define REG_VCO_SB_CAL1   0x25

#define REG_RSSI          0x1D
#define STROBE_STANDBY    0xA0
#define STROBE_PLL        0xB0
#define STROBE_RX         0xC0
#define STROBE_TX         0xD0

// --- measured PHY (see PROTOCOL.md) ---
#define LOOX_CHANNEL   0x64   // 2400.001 + 0.5*100 = 2450.0 MHz
#define LOOX_DATA_RATE 0x27   // 500/(39+1) = 12.5 kbps
#define BIT_US         80     // 12.5 kbps
#define FRAME_BITS     122
#define BURST_PERIOD_US 14880 // remote repeats every 14.88 ms while held
#define CTR_EVERY      4      // counter advances every 4th burst

#define A7105_CLOCK_REG  0x05 // stock: FSYCK 16 MHz, 0.5 MHz channel step from 2400.001 MHz
#define A7105_MODE_CTRL  0x42 // Flysky table value (FMS=1 = FIFO mode; TX clears it)

// 52-bit device header, the same in every packet of one remote
static const char DEVICE_HDR[] = LOOX_DEVICE_HDR;

// Checksum: each trailer bit is an XOR of frame bits 84..103 (bit i of a mask selects frame bit 84 + i),
// plus a constant per remote (LOOX_CRC_OFFSET). Fitted on 194 distinct packets of one remote and exact on all
// of them. The inputs in that data have rank 13 of 21, so not every imaginable command is covered:
// `ch 3 off` and `ch 4 off` are extrapolations.
static const uint32_t CRC_MASK[18] = {
  0x02203, 0x00006, 0x063ED, 0x0A01A, 0x02337, 0x0418E,
  0x080DC, 0x02359, 0x00293, 0x042E6, 0x0E22D, 0x08378,
  0x02030, 0x00060, 0x06320, 0x0A261, 0x06320, 0x06320,
};

// command field = frame bits 88..103 = gesture(2) | channel(4) | 000 | channel bitmap(7)
static const char *CMD_PWR_OFF  = "0100000000000000";  // tap -> jump to 0
static const char *CMD_PWR_ON   = "0100000001111111";  // tap -> jump to full
static const char *CMD_DIM_DOWN = "1100000000000000";  // hold -> ramp to 0
static const char *CMD_DIM_UP   = "1100000001111111";  // hold -> ramp to full

static uint8_t counter = 0;
static bool    dryRun = false;     // `dry` command: print transmissions but do not key the radio
static bool    txInvert = false;   // flip if the receiver ignores us (FSK polarity)
static int     tapBursts = 20;     // ~300 ms, closer to a real finger tap

// Direct-mode TX details that can be changed at runtime for experiments. The defaults were checked on air
// with an SDR: every bit of the frame correct.
static bool usePinTXD  = false;    // GIO1S: false = TRXD [0111], true = TXD [1001]
static bool useDck     = false;    // shift bits on the chip's TX data clock vs free-run at 80us
static bool dckRising  = true;     // which DCK edge to update data on
static bool lastDckOk  = true;     // did DCK actually toggle during the last burst?
// Carrier keyed before the first data bit. The remote keys about 60 us early. Much more unmodulated carrier
// would bias the receiver's DC estimator, which trains on the preamble.
static int rampUs = 40;

// ---------------- SPI (bit-banged, same as the sniffer) ----------------

void spi_write_byte(uint8_t val) {
  pinMode(PIN_SDIO, OUTPUT);
  for (int i = 7; i >= 0; i--) {
    digitalWrite(PIN_SDIO, (val >> i) & 1);
    digitalWrite(PIN_SCK, HIGH);
    delayMicroseconds(1);
    digitalWrite(PIN_SCK, LOW);
    delayMicroseconds(1);
  }
}

uint8_t spi_read_byte() {
  pinMode(PIN_SDIO, INPUT);
  uint8_t val = 0;
  for (int i = 7; i >= 0; i--) {
    digitalWrite(PIN_SCK, HIGH);
    delayMicroseconds(1);
    val |= (digitalRead(PIN_SDIO) & 1) << i;
    digitalWrite(PIN_SCK, LOW);
    delayMicroseconds(1);
  }
  return val;
}

void a7105_write_reg(uint8_t reg, uint8_t val) {
  digitalWrite(PIN_SCS, LOW);
  spi_write_byte(reg);
  spi_write_byte(val);
  digitalWrite(PIN_SCS, HIGH);
}

uint8_t a7105_read_reg(uint8_t reg) {
  digitalWrite(PIN_SCS, LOW);
  spi_write_byte(0x40 | reg);
  uint8_t val = spi_read_byte();
  digitalWrite(PIN_SCS, HIGH);
  return val;
}

void a7105_strobe(uint8_t cmd) {
  digitalWrite(PIN_SCS, LOW);
  spi_write_byte(cmd);
  digitalWrite(PIN_SCS, HIGH);
}

// Flysky base table from DIY-Multiprotocol. Its deviation (0x15=0x2B = 186 kHz) and RX
// bandwidth already match the Loox; only the clock, rate and channel needed correcting.
static const uint8_t FLYSKY_REGS[0x32] = {
  0xFF,0x42,0x00,0x14,0x00,0xFF,0xFF,0x00,0x00,0x00,0x00,0x01,0x21,0x05,0x00,0x50,
  0x9E,0x4B,0x00,0x02,0x16,0x2B,0x12,0x00,0x62,0x80,0x80,0x00,0x0A,0x32,0xC3,0x0F,
  0x13,0xC3,0x00,0xFF,0x00,0x00,0x3B,0x00,0x17,0x47,0x80,0x03,0x01,0x45,0x18,0x00,
  0x01,0x0F
};

void a7105_init() {
  a7105_write_reg(REG_MODE, 0x00);
  delay(10);
  for (uint8_t r = 0; r <= 0x31; r++) {
    if (r == REG_MODE || r == REG_FIFO || r == REG_ID) continue;
    if (FLYSKY_REGS[r] == 0xFF) continue;
    a7105_write_reg(r, FLYSKY_REGS[r]);
  }
  a7105_write_reg(REG_CLOCK, A7105_CLOCK_REG);
  delay(2);
  a7105_write_reg(REG_MODE_CONTROL, A7105_MODE_CTRL);
  a7105_write_reg(REG_DATA_RATE, LOOX_DATA_RATE);

  a7105_strobe(STROBE_STANDBY);
  delay(1);
  a7105_write_reg(REG_CALIB, 0x01);                       // IF filter calibration
  for (int i = 0; i < 500; i++) { delay(1); if (!(a7105_read_reg(REG_CALIB) & 0x01)) break; }
  a7105_write_reg(REG_PLL1, LOOX_CHANNEL);
  a7105_write_reg(REG_CALIB, 0x02);                       // VCO calibration on our channel
  for (int i = 0; i < 500; i++) { delay(1); if (!(a7105_read_reg(REG_CALIB) & 0x02)) break; }
}

// ---------------- frame construction ----------------

// cmd16 = 16 chars of '0'/'1' for frame bits 88..103
void buildFrame(const char *cmd16, uint8_t ctr, uint8_t *bits) {
  for (int i = 0; i < 32; i++) bits[i] = i & 1;                 // preamble 0x55555555
  for (int i = 0; i < 52; i++) bits[32 + i] = DEVICE_HDR[i] - '0';
  for (int i = 0; i < 4;  i++) bits[84 + i] = (ctr >> (3 - i)) & 1;
  for (int i = 0; i < 16; i++) bits[88 + i] = cmd16[i] - '0';

  uint32_t v = 0;                                               // frame bits 84..103
  for (int i = 0; i < 20; i++) v |= (uint32_t)bits[84 + i] << i;
  for (int k = 0; k < 18; k++) {
    bits[104 + k] = __builtin_parity(v & CRC_MASK[k]) ^ ((LOOX_CRC_OFFSET >> k) & 1);
  }
}

// ---------------- transmit ----------------

// Wait for an edge on CKO/DCK. Returns false if the clock never moved.
static inline bool waitDckEdge(bool rising, uint32_t timeoutUs) {
  uint32_t t0 = micros();
  int prev = digitalRead(PIN_CKO);
  while ((uint32_t)(micros() - t0) < timeoutUs) {
    int cur = digitalRead(PIN_CKO);
    if (rising ? (!prev && cur) : (prev && !cur)) return true;
    prev = cur;
  }
  return false;
}

void txBurst(const uint8_t *bits) {
  // Direct mode: clear FMS so the FIFO is bypassed and the data pin drives the modulator.
  // OE must be 0 — the datasheet is explicit that GIO1OE [0] is High Z, [1] Enable, and in
  // direct-mode TX this pin is an INPUT to the A7105. Writing 0x1D (OE=1) makes the chip drive
  // the pin too; two push-pull outputs fight and the modulator never sees our bits.
  a7105_write_reg(REG_GPIO1, usePinTXD ? 0x24 : 0x1C);   // GIO1S 1001=TXD / 0111=TRXD, OE=0
  a7105_write_reg(REG_MODE_CONTROL, A7105_MODE_CTRL & ~0x02);
  // CKO = DCK, the chip's own TX data clock (CKOS=0001 + CKOE). The A7105 samples our data
  // pin on this clock, so free-running at 80 us drifts against it and slips bits.
  a7105_write_reg(REG_CKO, 0x0A);
  pinMode(PIN_CKO, INPUT);
  pinMode(PIN_GIO1, OUTPUT);
  digitalWrite(PIN_GIO1, txInvert ? HIGH : LOW);

  a7105_strobe(STROBE_STANDBY);
  a7105_strobe(STROBE_PLL);
  delayMicroseconds(200);
  a7105_strobe(STROBE_TX);
  delayMicroseconds(rampUs);

  if (useDck) {
    lastDckOk = true;
    for (int i = 0; i < FRAME_BITS; i++) {
      if (!waitDckEdge(dckRising, 4 * BIT_US)) { lastDckOk = false; break; }
      digitalWrite(PIN_GIO1, txInvert ? !bits[i] : bits[i]);
    }
  } else {
    uint32_t t = micros();
    for (int i = 0; i < FRAME_BITS; i++) {
      digitalWrite(PIN_GIO1, txInvert ? !bits[i] : bits[i]);
      t += BIT_US;
      while ((int32_t)(micros() - t) < 0) { /* spin to the next bit boundary */ }
    }
  }

  a7105_strobe(STROBE_STANDBY);
  pinMode(PIN_GIO1, INPUT);
  a7105_write_reg(REG_MODE_CONTROL, A7105_MODE_CTRL);
}

// Send `nBursts` repeats, advancing the counter the way the real remote does.
void sendCommand(const char *cmd16, int nBursts, const char *what) {
  uint8_t bits[FRAME_BITS];
  Serial.printf("TX %s  (%d bursts, %.0f ms, counter from %u)\n",
                what, nBursts, nBursts * BURST_PERIOD_US / 1000.0, counter);
  if (dryRun) { Serial.println("   dry run, nothing transmitted"); return; }
  uint32_t next = micros();
  for (int b = 0; b < nBursts; b++) {
    buildFrame(cmd16, counter, bits);
    txBurst(bits);
    if ((b % CTR_EVERY) == (CTR_EVERY - 1)) counter = (counter + 1) & 0x0F;
    next += BURST_PERIOD_US;
    while ((int32_t)(micros() - next) < 0) { }
  }
  if (useDck && !lastDckOk) Serial.println("   ! DCK never toggled — chip is not clocking TX data");
  Serial.println("   done");
}

int burstsForMs(long ms) {
  int n = (int)((ms * 1000L) / BURST_PERIOD_US);
  return n < 1 ? 1 : n;
}

// Listen on our TX channel and report RSSI. Press the REAL remote next to the board: if RSSI
// dives, then the A7105, the antenna and the channel are all confirmed good and any fault is
// purely on the transmit side. Separates "we are not transmitting" from "we are on the wrong
// frequency" — which is otherwise indistinguishable when the lights simply do nothing.
void rssiMonitor(long ms) {
  a7105_write_reg(REG_MODE_CONTROL, A7105_MODE_CTRL);
  a7105_write_reg(REG_GPIO1, 0x01);
  pinMode(PIN_GIO1, INPUT);
  a7105_strobe(STROBE_STANDBY);
  a7105_strobe(STROBE_RX);

  Serial.println("RSSI monitor — hold the REAL remote next to the board and press a button.");
  Serial.println("lower value = stronger. Loox should reach 0x00-0x20; idle noise is 0x50-0x90.");
  uint32_t end = millis() + ms, lastPrint = 0;
  uint8_t mn = 0xFF;
  while ((int32_t)(millis() - end) < 0) {
    uint8_t r = a7105_read_reg(REG_RSSI);
    if (r < mn) mn = r;
    if (millis() - lastPrint > 300) {
      Serial.printf("  RSSI=0x%02X  min=0x%02X\n", r, mn);
      lastPrint = millis();
    }
  }
  a7105_strobe(STROBE_STANDBY);
  Serial.printf("min RSSI 0x%02X — %s\n", mn,
                mn < 0x30 ? "STRONG signal heard: radio, antenna and channel are all GOOD,"
                            " so the fault is on the TX side"
                          : "nothing strong heard: check the antenna, or hold the remote closer");
}

// Channel command. bit 88 = hold flag, bit 89 = power button. Bits 97-103 are a bitmap of the channels that
// must be on, not a brightness: channel 1 = bit 98, 2 = bit 99, 3 = bit 100, 4 = bit 101.
static void makeChanCmd(char *out, int chan, bool on, bool hold) {
  out[0] = hold ? '1' : '0';
  out[1] = '0';                                     // 0 = channel button
  for (int i = 0; i < 4; i++) out[2 + i] = (i == chan - 1) ? '1' : '0';
  for (int i = 0; i < 10; i++) out[6 + i] = '0';
  if (on) out[6 + 3 + chan] = '1';                  // payload index 4..7 = channels 1..4
  out[16] = 0;
}

// ---------------- serial UI ----------------

void help() {
  Serial.println();
  Serial.println("Loox transmitter — type a command and press Enter");
  Serial.println("  1 | 2 | 3 | 4      turn lamp 1..4 ON");
  Serial.println("  on                 lights on   (power button tap)");
  Serial.println("  off                lights off  (power button tap)");
  Serial.println("  up [ms]            dim UP   while transmitting (default 1000)");
  Serial.println("  down [ms]          dim DOWN while transmitting (default 1000)");
  Serial.println("  raw <16 bits> [n]  send an arbitrary command field");
  Serial.printf ("  rep <n>            bursts per tap (now %d)\n", tapBursts);
  Serial.println("  pol                flip data polarity");
  Serial.println("  pin                data pin function: TRXD <-> TXD");
  Serial.println("  clk                shift on the chip's TX data clock <-> free-run 80us");
  Serial.println("  edge               DCK edge: rising <-> falling");
  Serial.println("  ch <1-4> on|off    switch one lamp");
  Serial.println("  blast [n]          alternate ON/OFF n times — lights should FLASH");
  Serial.println("  ramp <us>          carrier keyed before the first bit (now 40)");
  Serial.println("  dev <hex>          TX deviation reg 0x15 (0x2B = 186 kHz)");
  Serial.println("  rssi [ms]          LISTEN: press the REAL remote nearby (default 8000)");
  Serial.println("  dry                dry run on/off: print but do not transmit");
  Serial.println("  info               show radio config");
  Serial.println("  help               this list");
  Serial.println();
}

void info() {
  Serial.println();
  Serial.printf("channel   0x%02X  = %.4f MHz\n", LOOX_CHANNEL, 2400.001 + 0.5 * LOOX_CHANNEL);
  Serial.printf("data rate 0x%02X  = %.1f kbps (%d us/bit)\n",
                LOOX_DATA_RATE, 500.0 / (LOOX_DATA_RATE + 1), BIT_US);
  Serial.printf("frame     %d bits, burst every %.2f ms\n", FRAME_BITS, BURST_PERIOD_US / 1000.0);
  Serial.printf("counter   %u\n", counter);
  Serial.printf("polarity  %s\n", txInvert ? "INVERTED" : "normal");
  Serial.printf("data pin  %s\n", usePinTXD ? "TXD [1001] 0x24" : "TRXD [0111] 0x1C");
  Serial.printf("clocking  %s\n", useDck ? "DCK (chip TX data clock)" : "free-run 80us");
  Serial.printf("DCK edge  %s\n", dckRising ? "rising" : "falling");
  Serial.printf("last DCK  %s\n", lastDckOk ? "toggled OK" : "NEVER TOGGLED");
  Serial.printf("ramp      %d us of carrier before the first bit\n", rampUs);
  Serial.printf("deviation reg 0x15 = 0x%02X\n", a7105_read_reg(0x15));
  Serial.printf("tap len   %d bursts\n", tapBursts);
  Serial.printf("IF cal 0x%02X  VCO cal 0x%02X  (both should be non-zero)\n",
                a7105_read_reg(REG_IF_CALIB1), a7105_read_reg(REG_VCO_SB_CAL1));
  Serial.println();
}

void handle(String line) {
  line.trim();
  if (!line.length()) return;
  String tok[4];
  int nt = 0;
  {
    String rest = line;
    while (nt < 4 && rest.length()) {
      rest.trim();
      int sp = rest.indexOf(' ');
      if (sp < 0) { tok[nt++] = rest; break; }
      tok[nt++] = rest.substring(0, sp);
      rest = rest.substring(sp + 1);
    }
  }
  String cmd = tok[0];
  String arg = nt > 1 ? tok[1] : "";
  String arg2 = nt > 2 ? tok[2] : "";
  String arg3 = nt > 3 ? tok[3] : "";
  cmd.toLowerCase();

  if (cmd == "help" || cmd == "?")      { help(); }
  else if (cmd == "info")               { info(); }
  else if (cmd == "rssi")               { rssiMonitor(arg.length() ? arg.toInt() : 8000); }
  else if (cmd == "dry")                { dryRun = !dryRun;
                                          Serial.printf("dry run %s\n", dryRun ? "ON" : "off"); }
  else if (cmd == "pol")                { txInvert = !txInvert;
                                          Serial.printf("polarity now %s\n",
                                            txInvert ? "INVERTED" : "normal"); }
  else if (cmd == "pin")                { usePinTXD = !usePinTXD;
                                          Serial.printf("data pin now %s\n",
                                            usePinTXD ? "TXD 0x24" : "TRXD 0x1C"); }
  else if (cmd == "clk")                { useDck = !useDck;
                                          Serial.printf("clocking now %s\n",
                                            useDck ? "DCK" : "free-run"); }
  else if (cmd == "ch") {
    int n = arg.toInt();
    arg2.toLowerCase();
    bool on = !(arg2 == "off" || arg2 == "0");
    if (n < 1 || n > 4) { Serial.println("usage: ch <1-4> on|off [ms]"); return; }
    char c[17]; makeChanCmd(c, n, on, false);
    char what[32]; snprintf(what, sizeof(what), "channel %d %s", n, on ? "ON" : "OFF");
    sendCommand(c, arg3.length() ? burstsForMs(arg3.toInt()) : tapBursts, what);
  }
  else if (cmd == "blast") {
    // Alternate full-on and full-off repeatedly. A single tap is easy to miss or to confuse
    // with the lights already being in that state; flashing lights are not.
    int n = arg.length() ? arg.toInt() : 8;
    Serial.printf("BLAST: %d on/off cycles — the lights should flash\n", n);
    for (int i = 0; i < n; i++) {
      sendCommand(CMD_PWR_ON, tapBursts, "ON");
      delay(700);
      sendCommand(CMD_PWR_OFF, tapBursts, "OFF");
      delay(700);
    }
    Serial.println("blast done");
  }
  else if (cmd == "ramp")               { int v = arg.toInt();
                                          if (v >= 0 && v <= 2000) rampUs = v;
                                          Serial.printf("ramp %d us\n", rampUs); }
  else if (cmd == "dev")                { int v = (int)strtol(arg.c_str(), NULL, 16);
                                          a7105_write_reg(0x15, (uint8_t)v);
                                          Serial.printf("reg 0x15 = 0x%02X\n", v); }
  else if (cmd == "edge")               { dckRising = !dckRising;
                                          Serial.printf("DCK edge now %s\n",
                                            dckRising ? "rising" : "falling"); }
  else if (cmd == "rep")                { int n = arg.toInt(); if (n > 0) tapBursts = n;
                                          Serial.printf("tap length %d bursts\n", tapBursts); }
  else if (cmd == "1")  { char c[17]; makeChanCmd(c, 1, true, false);
                          sendCommand(c, tapBursts, "channel 1 ON"); }
  else if (cmd == "2")  { char c[17]; makeChanCmd(c, 2, true, false);
                          sendCommand(c, tapBursts, "channel 2 ON"); }
  else if (cmd == "3")  { char c[17]; makeChanCmd(c, 3, true, false);
                          sendCommand(c, tapBursts, "channel 3 ON"); }
  else if (cmd == "4")  { char c[17]; makeChanCmd(c, 4, true, false);
                          sendCommand(c, tapBursts, "channel 4 ON"); }
  else if (cmd == "on")  sendCommand(CMD_PWR_ON,  tapBursts, "power ON");
  else if (cmd == "off") sendCommand(CMD_PWR_OFF, tapBursts, "power OFF");
  else if (cmd == "up")   sendCommand(CMD_DIM_UP,
                            burstsForMs(arg.length() ? arg.toInt() : 1000), "dim UP");
  else if (cmd == "down") sendCommand(CMD_DIM_DOWN,
                            burstsForMs(arg.length() ? arg.toInt() : 1000), "dim DOWN");
  else if (cmd == "raw") {
    if (arg.length() != 16) { Serial.println("raw needs exactly 16 bits, e.g. raw 1100000001111111"); return; }
    char c[17];
    for (int i = 0; i < 16; i++) {
      if (arg[i] != '0' && arg[i] != '1') { Serial.println("raw: only 0 and 1"); return; }
      c[i] = arg[i];
    }
    c[16] = 0;
    sendCommand(c, arg2.length() ? burstsForMs(arg2.toInt()) : tapBursts, "raw");
  }
  else Serial.printf("? '%s' — type help\n", cmd.c_str());
}

void setup() {
  Serial.begin(115200);
  delay(2500);

  pinMode(PIN_SCS, OUTPUT);  digitalWrite(PIN_SCS, HIGH);
  pinMode(PIN_SCK, OUTPUT);  digitalWrite(PIN_SCK, LOW);
  pinMode(PIN_SDIO, OUTPUT);
  pinMode(PIN_GIO1, INPUT);
  pinMode(PIN_GIO2, INPUT);
  pinMode(PIN_CKO, INPUT);

  Serial.println("\n=== Hafele Loox transmitter ===");
  a7105_init();
  info();
  help();
  Serial.println("Ready.");
#ifdef LOOX_GATEWAY
  gatewaySetup();
#endif
}

void loop() {
#ifdef LOOX_GATEWAY
  gatewayLoop();
#endif
  static String line;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (line.length()) { handle(line); line = ""; Serial.print("> "); }
    } else if (line.length() < 80) {
      line += c;
    }
  }
}
