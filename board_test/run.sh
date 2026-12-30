#!/usr/bin/env bash
# run.sh: test a freshly soldered board (../pcb). Overwrites whatever is on the XIAO; never transmits.
#   ./run.sh PORT          afterwards install the real firmware with ../firmware/loox_tx/flash.sh
set -euo pipefail
cd "$(dirname "$0")"
PORT="${1:-}"; [ -n "$PORT" ] || { sed -n 3p "$0"; exit 1; }
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32S3 --output-dir "$W" .
ESPTOOL=$(ls "$(arduino-cli config get directories.data)"/packages/esp32/tools/esptool_py/*/esptool | tail -1)
"$ESPTOOL" --chip esp32s3 -p "$PORT" -b 921600 --before default-reset --after watchdog-reset write-flash \
  0x0 "$W/board_test.ino.bootloader.bin" 0x8000 "$W/board_test.ino.partitions.bin" 0x10000 "$W/board_test.ino.bin"
sleep 2
python3 - "$PORT" <<'PY'
import serial, sys, time
s = serial.Serial(); s.port = sys.argv[1]; s.baudrate = 115200; s.timeout = 0.2
s.dtr = False; s.rts = False; s.open()          # DTR/RTS are boot straps on native USB: keep them low
end = time.time() + 15; b = ""
while time.time() < end and not ("RESULT" in b and b.endswith("\n")):
    b += s.read(512).decode(errors="replace")
print("\n".join(x for x in b.splitlines() if x.startswith(("PASS", "FAIL", "RESULT"))))
sys.exit("RESULT ALL PASS" not in b)
PY
