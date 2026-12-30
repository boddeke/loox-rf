# Häfele Loox remote: radio protocol

Reverse-engineered by Claude (Anthropic's AI assistant) from Frank Boddeke's recordings; see [Credits](README.md#credits).

Worked out in August 2026 from HackRF recordings of one remote: Loox 833.89.120 (Basic 4-channel), PCB QZ15021V2, FCC ID
PW3-HAFELESZOH, with receiver 833.73.740. Transmitted frames were compared bit for bit on air and tested on the real lights.

## Physical layer

| Parameter | Value | Source |
|---|---|---|
| Centre frequency | **2450.0162 MHz**, no hopping | measured; the FCC filing says 2450 MHz, one channel |
| A7105 channel | **100 (0x64)** | (2450.0162 - 2400.001) / 0.5 |
| Modulation | 2-FSK, deviation **±187.5 kHz** | measured; the A7105 default (register 0x15 = 0x2B) |
| Bit rate | **12.5 kbps** (80 µs per bit) | measured |
| Encoding | NRZ, no whitening, no FEC | |
| Burst | 122 bits, 9.82 ms | |
| Repeat | every **14.88 ms** while a button is held | |

A7105 settings: channel `0x64`, `DATA_RATE (0x0E) = 0x27`, clock `0x0D = 0x05`. The frame is not a whole number of bytes, so
the firmware uses the chip's direct mode and feeds the modulator bit by bit.

## Frame, 122 bits

| Bits | Content |
|---|---|
| 0-31 | preamble `0101...` (0x55555555) |
| 32-83 | 52 fixed bits: the identity of the remote. Probably a 4-byte A7105 ID plus 20 more bits |
| 84-87 | counter, MSB first; one step per four bursts (about 60 ms) while held, wraps 15 to 0. Not a rolling code |
| 88-89 | gesture |
| 90-93 | channel, one-hot, channel 1 first; `0000` for the power button |
| 94-103 | payload |
| 104-121 | checksum |

The ID in use is not printed here. Find your own with [tools/find_remote_id.py](tools/find_remote_id.py).

## Commands

- **bit 88:** 0 = tap, 1 = held. **bit 89:** 0 = channel button, 1 = power button.
- **bits 97-103:** a bitmap of the channels that must be **on**, not a brightness. Bit 98 = channel 1, 99 = 2, 100 = 3,
  101 = 4. The power button sets all seven bits, or none. Bits 97, 102 and 103 are presumably for the 6-channel remote.
- **bits 94-96:** always 0.

| Gesture | 88-89 | 90-93 | 97-103 |
|---|---|---|---|
| lamp N on | `00` | one-hot N | bit of N |
| lamp N off | `00` | one-hot N | `0000000` |
| all on | `01` | `0000` | `1111111` |
| all off | `01` | `0000` | `0000000` |
| dim up, as long as it is sent | `11` | `0000` | `1111111` |
| dim down, as long as it is sent | `11` | `0000` | `0000000` |

Holding a channel button (`10`) was captured too, but it does not dim here.

- The commands are absolute. The remote keeps the on/off state itself and alternates at every press.
- The receiver does the ramping. How far the lights dim depends on how long you transmit.
- `on` returns to the last level, not to full brightness.
- Payloads the remote never sends, such as "level 64", are ignored. There is no direct brightness command.

## Checksum

Each of the 18 bits is an XOR of counter and command bits (84-103). `^` is XOR:

```
b104 = b84^b85^b93^b97
b105 = b85^b86
b106 = b84^b86^b87^b89^b90^b91^b92^b93^b97^b98
b107 = b85^b87^b88^b97^b99
b108 = b84^b85^b86^b88^b89^b92^b93^b97
b109 = b85^b86^b87^b91^b92^b98
b110 = b86^b87^b88^b90^b91^b99
b111 = b84^b87^b88^b90^b92^b93^b97
b112 = b84^b85^b88^b91^b93
b113 = b85^b86^b89^b90^b91^b93^b98
b114 = b84^b86^b87^b89^b93^b97^b98^b99
b115 = b87^b88^b89^b90^b92^b93^b99
b116 = b88^b89^b97
b117 = b89^b90
b118 = b89^b92^b93^b97^b98
b119 = b84^b89^b90^b93^b97^b99
b120 = b89^b92^b93^b97^b98
b121 = b89^b92^b93^b97^b98
```

This reproduces all 194 distinct frames captured from one remote exactly. Two limits:

- **The ID may play a part.** All data came from one remote, whose ID never changes. If the checksum also covers the ID,
  another remote has the same rule with some of the 18 bits inverted. The firmware supports that with
  `LOOX_CRC_OFFSET`, which `find_remote_id.py` measures. For the remote used here it is 0.
- **Not every command is covered.** The captured inputs have rank 13 of 21. Commands outside that span, among them
  `ch 3 off` and `ch 4 off`, are extrapolations.

## Capturing: a trap to avoid

Record every button both **tapped** and **held**; they are different commands. The first checksum was fitted on held buttons only.
Some bits then always changed together, so their effects could not be separated: the rule was exact on all that data and wrong
for new commands.

## Open questions

- Whether other remotes use the same checksum constant.
- How pairing (receiver button about 2 s, then buttons 1 and 2 together) stores the ID. It might allow pairing the
  transmitter as an extra remote, with an ID of its own.
- Whether the receiver checks the counter.
- What the 6-channel remote (FCC ID PW3-HAFELESZOI) sends.
