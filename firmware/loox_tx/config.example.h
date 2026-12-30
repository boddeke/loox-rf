// Copy this file to config.h and fill it in. config.h is in .gitignore: keep it private, because anyone
// within radio range who knows your remote's ID can operate your lights.
#pragma once

// ---- your remote (print these two lines with tools/find_remote_id.py) ----
#define LOOX_DEVICE_HDR "PUT-THE-52-BITS-OF-YOUR-REMOTE-HERE"
#define LOOX_CRC_OFFSET 0x00000

// ---- only for the Wi-Fi/MQTT gateway (./flash.sh --gateway) ----
#define WIFI_SSID     "your-network"
#define WIFI_PASS     "your-password"
#define GW_HOST       "loox-gateway"          // reachable as loox-gateway.local
#define GW_OTA_PASS   ""                      // password for updates over Wi-Fi, "" = none
#define MQTT_HOST     "192.168.1.10"          // IP address, DNS name or name.local
#define MQTT_PORT     1883
#define MQTT_USER     ""                      // "" = no login
#define MQTT_PASS     ""
#define GW_BASE       "kitchen/lights/"       // topic prefix, ends with a slash
#define GW_LAMPS      "1234"                  // channels that have a lamp, e.g. "123"
#define GW_TZ         "CET-1CEST,M3.5.0,M10.5.0/3"   // POSIX time zone, used by the schedule
#define GW_DEFAULT_SCHEDULE "none"            // e.g. "07:00 on, 00:00 off"
