#!/usr/bin/env bash
# ota.sh: build the gateway firmware and update the board over Wi-Fi.
#   ./ota.sh [host] [password]     default loox-gateway.local, no password
set -euo pipefail
cd "$(dirname "$0")"
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32S3 \
  --build-property "compiler.cpp.extra_flags=-DBOARD_PCB_V1 -DLOOX_GATEWAY" --output-dir "$W" .
ESPOTA=$(ls "$(arduino-cli config get directories.data)"/packages/esp32/hardware/esp32/*/tools/espota.py | tail -1)
python3 "$ESPOTA" -i "${1:-loox-gateway.local}" -p 3232 ${2:+-a "$2"} -f "$W/loox_tx.ino.bin"
