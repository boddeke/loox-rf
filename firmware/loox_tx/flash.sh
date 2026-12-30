#!/usr/bin/env bash
# flash.sh: build and flash the XIAO ESP32-S3 over USB.
#   ./flash.sh PORT [--pcb | --gateway]
#     (no option)  hand-wired pin order      --pcb  pin order of ../../pcb      --gateway  --pcb plus Wi-Fi/MQTT
# PORT is e.g. /dev/cu.usbmodem1101 (macOS) or /dev/ttyACM0 (Linux). Needs arduino-cli with the esp32 core.
#
# The ESP32-S3's native USB does not like the RTS reset arduino-cli uses: it can leave the board in download
# mode, silent. So this writes with esptool and boots the app with its watchdog reset. If a board does not
# respond at all: hold BOOT, tap RESET, release BOOT and run this again.
set -euo pipefail
cd "$(dirname "$0")"
PORT="${1:-}"; [ -n "$PORT" ] || { sed -n 3,5p "$0"; exit 1; }
[ -f config.h ] || { echo "config.h is missing: cp config.example.h config.h and fill it in"; exit 1; }
case "${2:-}" in
  "")        FLAGS="" ;;
  --pcb)     FLAGS="-DBOARD_PCB_V1" ;;
  --gateway) FLAGS="-DBOARD_PCB_V1 -DLOOX_GATEWAY" ;;
  *)         echo "unknown option $2"; exit 1 ;;
esac
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32S3 --build-property "compiler.cpp.extra_flags=$FLAGS" --output-dir "$W" .
DATA=$(arduino-cli config get directories.data)
ESPTOOL=$(ls "$DATA"/packages/esp32/tools/esptool_py/*/esptool | tail -1)
"$ESPTOOL" --chip esp32s3 -p "$PORT" -b 921600 --before default-reset --after watchdog-reset write-flash \
  0x0 "$W/loox_tx.ino.bootloader.bin" 0x8000 "$W/loox_tx.ino.partitions.bin" 0x10000 "$W/loox_tx.ino.bin"
echo "Flashed. Try: ./term.py --port $PORT -c info"
