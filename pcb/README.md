# Carrier board v1: XIAO ESP32-S3 + TNT-7105-QN

![top](render_top.png)

Both modules are soldered flat, side by side, and powered from the XIAO's USB-C. 39.5 × 26.1 mm, 2 layers, 1.6 mm.
One board has been built and works. Maximum range has not been measured.

**Parts:** U1 XIAO ESP32-S3, U2 TNT-7105-QN, C1 100 nF 0603, C2 10 µF 0805.

| Module pad | Signal | XIAO pin | GPIO |
|---|---|---|---|
| 1 | GND | GND | |
| 2 | CKO (TX data clock, only for the `clk` experiment) | D0 | 1 |
| 3 | SCS | D10 | 9 |
| 4 | SCK | D9 | 8 |
| 5 | SDIO | D8 | 7 |
| 6 | GIO1 (modulator data) | D7 | 44 |
| 7 | GIO2 | D1 | 2 |
| 8 | VDD | 3V3 | |

## Assembly

1. C1 and C2 first.
2. The module: flat in its outline. The pads stick out 1.4 mm past its edge, so both half-holes and plain pads can be
   soldered. Pad 1 is the end with the small circle.
3. The antenna wire leaves the module at the corner marked ANT. Keep it about 31 mm, straight, pointing away from the
   board. There is no copper under that corner on purpose.
4. The XIAO last: tack two opposite corners, then solder the edge pads.
5. Test with `../board_test/run.sh PORT` (does not transmit), then flash `../firmware/loox_tx`.

## Files

`gen_board.py` generates `loox_tx.kicad_pcb` and the footprints with KiCad 10's own Python; edit the script, not the board.
Its paths are for macOS. There is no schematic: the table above is the whole circuit. Aisler accepts the `.kicad_pcb` as is.
