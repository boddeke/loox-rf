/*
 * gateway.ino: Wi-Fi, MQTT, a daily schedule and updates over Wi-Fi. Built only with -DLOOX_GATEWAY
 * (./flash.sh --gateway over USB, ./ota.sh over Wi-Fi). The radio code is in loox_tx.ino, settings in config.h.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Topics, all below GW_BASE (default kitchen/lights/):
 *   set            on | off               all lamps
 *   <1-4>/set      on | off               one lamp
 *   dim            up [ms] | down [ms]    ramp all lamps, 100..10000 ms, default 1000
 *   schedule/set   "07:00 on, 00:00 off"  daily, local time, up to 8 entries; "none" clears. Kept in flash and run
 *                                         by the board itself (the clock needs one NTP sync after power-up)
 *   cmd            any serial command, for debugging; "sync" applies the schedule now
 * Published, retained:
 *   state, <n>/state   last command SENT. The receiver never answers and the hand remote is not heard, so
 *                      this can be out of date
 *   schedule, status   active schedule; JSON every 60 s
 *   online             true | false (last will)
 *
 * After a real power-up the board applies the most recent schedule entry.
 * Send commands WITHOUT retain. Anything arriving within 1.5 s of connecting is dropped, so a retained
 * command cannot switch the lights after every reconnect.
 */
#ifdef LOOX_GATEWAY
#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <PubSubClient.h>
#include <Preferences.h>
#include <time.h>

#define GW_LWT GW_BASE "online"

static WiFiClient gwNet;
static PubSubClient gwMqtt(gwNet);
static String gwQueue[8];       // commands wait here: transmitting inside the callback would block it
static int gwHead = 0, gwCount = 0;
static uint32_t gwConnectedAt = 0, gwLastTry = 0, gwLastStatus = 0, gwLastWifi = 0, gwSent = 0;
static bool gwOta = false;

// ---- schedule ----
struct GwEntry { int minute; bool on; };
static GwEntry gwSched[8];
static int gwSchedN = 0;
static String gwSchedText;

static bool gwParseSchedule(String s) {         // all or nothing: a typo keeps the old schedule
  GwEntry e[8]; int n = 0;
  s.trim(); s.toLowerCase();
  String norm;
  if (s != "none") {
    int from = 0;
    while (from <= (int)s.length()) {
      int comma = s.indexOf(',', from); if (comma < 0) comma = s.length();
      String part = s.substring(from, comma); part.trim();
      from = comma + 1;
      int h, m, used = 0; char act[4];
      if (n == 8 || sscanf(part.c_str(), "%2d:%2d %3s%n", &h, &m, act, &used) != 3 || used != (int)part.length()) return false;
      bool on = !strcmp(act, "on");
      if (h < 0 || h > 23 || m < 0 || m > 59 || (!on && strcmp(act, "off"))) return false;
      e[n++] = {h * 60 + m, on};
      char b[16]; snprintf(b, sizeof b, "%s%02d:%02d %s", n > 1 ? ", " : "", h, m, act);
      norm += b;
    }
  } else norm = "none";
  memcpy(gwSched, e, sizeof e); gwSchedN = n; gwSchedText = norm;
  return true;
}

// After power-up: put the lights in the state the schedule says they should have now. Only after a real
// power-up, not after OTA or a software restart, which would undo a manual switch. The flag sits in RTC
// memory so it survives the no-Wi-Fi restart while the router is still coming back after a power cut.
#define GW_CATCHUP_MAGIC 0x4C4F4F58
RTC_NOINIT_ATTR static uint32_t gwCatchup;
static String gwLast = "none";                  // last command handled since boot, for the status message

static void gwApplySchedule(const char *why) {
  time_t now = time(nullptr);
  if (now < 1700000000 || !gwSchedN) return;
  struct tm lt; localtime_r(&now, &lt);
  int cur = lt.tm_hour * 60 + lt.tm_min, best = 0, bestAge = 1441;
  for (int i = 0; i < gwSchedN; i++) {          // most recent entry, yesterday's included
    int age = (cur - gwSched[i].minute + 1440) % 1440;
    if (age <= bestAge) { bestAge = age; best = i; }
  }
  Serial.printf("SCHEDULE %s -> %s\n", why, gwSched[best].on ? "on" : "off");
  gwPush(gwSched[best].on ? "on" : "off");
}

static void gwScheduleTick() {
  static long lastMinute = -1;
  time_t now = time(nullptr);
  if (now < 1700000000) return;                 // clock not set yet
  if (gwCatchup == GW_CATCHUP_MAGIC) { gwCatchup = 0; gwApplySchedule("power-up"); }
  if (now / 60 == lastMinute) return;
  lastMinute = now / 60;
  struct tm lt; localtime_r(&now, &lt);
  for (int i = 0; i < gwSchedN; i++)
    if (gwSched[i].minute == lt.tm_hour * 60 + lt.tm_min) {
      Serial.printf("SCHEDULE %02d:%02d -> %s\n", lt.tm_hour, lt.tm_min, gwSched[i].on ? "on" : "off");
      gwPush(gwSched[i].on ? "on" : "off");
    }
}

static void gwPush(const String &c) {
  if (gwCount == 8) { Serial.println("MQTT: queue full, command dropped"); return; }
  gwQueue[(gwHead + gwCount++) % 8] = c;
}

static void gwOnMessage(char *topic, byte *payload, unsigned int len) {
  if (millis() - gwConnectedAt < 1500) { Serial.printf("MQTT: ignored early message on %s\n", topic); return; }
  if (len > 120) return;
  String p; for (unsigned i = 0; i < len; i++) p += (char)payload[i];
  p.trim();
  String t = String(topic).substring(strlen(GW_BASE));
  if (t == "cmd" && p == "sync") { gwApplySchedule("sync"); return; }
  if (t == "cmd") { gwPush(p); return; }
  p.toLowerCase();
  if (t == "schedule/set") {
    if (!gwParseSchedule(p)) { Serial.printf("MQTT: bad schedule '%s', keeping the old one\n", p.c_str()); return; }
    Preferences pr; pr.begin("loox", false); pr.putString("sched", gwSchedText); pr.end();
    Serial.printf("SCHEDULE set: %s\n", gwSchedText.c_str());
    gwMqtt.publish(GW_BASE "schedule", gwSchedText.c_str(), true);
    return;
  }
  bool sw = p == "on" || p == "off";
  if (t == "set" && sw) gwPush(p);
  else if (t.length() == 5 && t[0] >= '1' && t[0] <= '4' && t.endsWith("/set") && sw)
    gwPush(String("ch ") + t[0] + " " + p);
  else if (t == "dim" && (p == "up" || p == "down" || p.startsWith("up ") || p.startsWith("down "))) {
    int sp = p.indexOf(' ');
    long ms = sp < 0 ? 1000 : constrain(p.substring(sp + 1).toInt(), 100L, 10000L);
    gwPush((p[0] == 'u' ? "up " : "down ") + String(ms));
  }
  else Serial.printf("MQTT: bad payload '%s' on %s\n", p.c_str(), topic);
}

static void gwState(const String &c) {          // publish what was just sent
  if (c == "on" || c == "off") {
    gwMqtt.publish(GW_BASE "state", c.c_str(), true);
    for (const char *n = GW_LAMPS; *n; n++) gwMqtt.publish((String(GW_BASE) + *n + "/state").c_str(), c.c_str(), true);
  } else if (c.startsWith("ch ")) {
    gwMqtt.publish((String(GW_BASE) + c[3] + "/state").c_str(), c.endsWith("off") ? "off" : "on", true);
  }
}

static void gwStatus() {
  char b[400], ts[24] = "not set";
  time_t now = time(nullptr);
  if (now > 1700000000) { struct tm lt; localtime_r(&now, &lt); strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &lt); }
  snprintf(b, sizeof b, "{\"time\":\"%s\",\"uptime_s\":%lu,\"rssi\":%d,\"ip\":\"%s\",\"sent\":%lu,\"last\":\"%s\",\"reset\":%d,\"dry\":%s,\"if_cal\":%u,\"vco_cal\":%u,\"build\":\"%s %s\"}",
           ts, (unsigned long)(millis() / 1000), WiFi.RSSI(), WiFi.localIP().toString().c_str(), (unsigned long)gwSent,
           gwLast.c_str(), (int)esp_reset_reason(), dryRun ? "true" : "false", a7105_read_reg(REG_IF_CALIB1), a7105_read_reg(REG_VCO_SB_CAL1), __DATE__, __TIME__);
  gwMqtt.publish(GW_BASE "status", b, true);
}

static void gwConnect() {
  if (millis() - gwLastTry < 5000) return;
  gwLastTry = millis();
  IPAddress ip;
  String host = MQTT_HOST;
  if (host.endsWith(".local")) ip = MDNS.queryHost(host.substring(0, host.length() - 6), 1000);
  else if (!ip.fromString(host)) WiFi.hostByName(MQTT_HOST, ip);
  if (ip == IPAddress(0, 0, 0, 0)) { Serial.println("MQTT: cannot find " MQTT_HOST); return; }
  gwMqtt.setServer(ip, MQTT_PORT);
  const char *user = *MQTT_USER ? MQTT_USER : nullptr, *pass = *MQTT_PASS ? MQTT_PASS : nullptr;
  if (!gwMqtt.connect(GW_HOST, user, pass, GW_LWT, 0, true, "false")) {
    Serial.printf("MQTT: %s failed, rc=%d\n", ip.toString().c_str(), gwMqtt.state());
    return;
  }
  gwConnectedAt = millis();
  gwMqtt.publish(GW_LWT, "true", true);
  gwMqtt.subscribe(GW_BASE "set");
  gwMqtt.subscribe(GW_BASE "+/set");            // lamps 1-4 and schedule/set
  gwMqtt.subscribe(GW_BASE "dim");
  gwMqtt.subscribe(GW_BASE "cmd");
  Serial.printf("MQTT: connected to %s\n", ip.toString().c_str());
  gwMqtt.publish(GW_BASE "schedule", gwSchedText.c_str(), true);
  gwStatus();
}

void gatewaySetup() {
  if (esp_reset_reason() == ESP_RST_POWERON) gwCatchup = GW_CATCHUP_MAGIC;
  tapBursts = 100;              // 1.5 s per command; the 0.3 s default was sometimes ignored
  Serial.setTxTimeoutMs(10);    // on a charger nobody reads the USB port: don't wait for it
  gwMqtt.setBufferSize(512);
  gwMqtt.setSocketTimeout(3);
  gwMqtt.setCallback(gwOnMessage);
  { Preferences pr; pr.begin("loox", true);
    if (!gwParseSchedule(pr.getString("sched", GW_DEFAULT_SCHEDULE))) gwParseSchedule(GW_DEFAULT_SCHEDULE);
    pr.end(); }
  configTzTime(GW_TZ, "pool.ntp.org", "time.google.com");
  WiFi.setHostname(GW_HOST);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);         // mains powered; faster reaction
  WiFi.setAutoReconnect(true);
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);         // several APs share the SSID: take the strongest
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  gwLastWifi = millis();
}

void gatewayLoop() {
  gwScheduleTick();             // first, so the schedule does not depend on the network
  if (gwCount) {
    String c = gwQueue[gwHead]; gwHead = (gwHead + 1) % 8; gwCount--;
    Serial.printf("MQTT> %s\n", c.c_str());
    handle(c);
    // After an "off" from the hand remote, all-on was seen to be ignored while the separate lamp
    // commands worked. So always send the lamps one by one as well.
    if (c == "on" || c == "off") {
      int keep = tapBursts; tapBursts = min(keep, 60);
      for (const char *n = GW_LAMPS; *n; n++) handle(String("ch ") + *n + " " + c);
      tapBursts = keep;
    }
    gwSent++; gwLast = c.substring(0, 24);
    if (!dryRun) gwState(c);
    gwStatus(); gwLastStatus = millis();
  }
  if (WiFi.status() != WL_CONNECTED) {
    if (millis() - gwLastWifi > 300000UL) ESP.restart();   // no Wi-Fi for 5 min
    // Auto-reconnect does not recover when the first join fails (e.g. AP not up yet after a power
    // cut), so start over every 10 s.
    static uint32_t lastBegin = millis();
    if (millis() - lastBegin > 10000) {
      Serial.printf("WiFi: not connected (status %d), retrying\n", WiFi.status());
      WiFi.disconnect(); delay(200);
      WiFi.begin(WIFI_SSID, WIFI_PASS);
      lastBegin = millis();
    }
    return;
  }
  gwLastWifi = millis();
  if (!gwOta) {
    gwOta = true;
    Serial.printf("WiFi: %s, %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
    ArduinoOTA.setHostname(GW_HOST);
    if (*GW_OTA_PASS) ArduinoOTA.setPassword(GW_OTA_PASS);
    ArduinoOTA.begin();         // also starts mDNS
  }
  ArduinoOTA.handle();
  if (!gwMqtt.connected()) { gwConnect(); return; }
  gwMqtt.loop();
  if (millis() - gwLastStatus > 60000UL) { gwLastStatus = millis(); gwStatus(); }
}
#endif
