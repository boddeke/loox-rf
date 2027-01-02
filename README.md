# Häfele Loox gateway: control Loox lights from an ESP32, over MQTT

Häfele's Loox kitchen and cabinet lighting comes with a 2.4 GHz remote and no way to automate it. This project
documents the radio protocol of the 4-channel remote and controls the lights from a Seeed XIAO ESP32-S3 with a small
A7105 radio module: over USB, or as a Wi-Fi/MQTT gateway with a daily schedule.

Use it to connect older Loox lights (the ones with the 2.4 GHz remote) to Home Assistant or anything else that speaks MQTT.

> **Which Loox do you have?** This is for the system with the **2.4 GHz radio remote**, such as 833.89.120. It is **not** for
> Bluetooth: Häfele Connect Mesh and Loox5 with Bluetooth use a different radio system.

*Deutsch: Häfele Loox (Haefele) Funk-Fernbedienung 2,4 GHz, LED-Küchenbeleuchtung per ESP32 und MQTT ins Smart Home einbinden.*<br>
*Nederlands: Häfele Loox keukenverlichting met 2,4 GHz afstandsbediening bedienen via ESP32 en MQTT.*

![board](pcb/render_angle.png)

**Works, on one real installation:** each lamp on/off, all lamps on/off, dimming up and down.
Tested with remote **833.89.120** (Basic 4-channel, FCC ID PW3-HAFELESZOH) and receiver **833.73.740**.
Other Loox models are untested. Reports are welcome.

| Folder | What |
|---|---|
| [PROTOCOL.md](PROTOCOL.md) | the radio protocol: modulation, frame, commands, checksum |
| [firmware/loox_tx](firmware/loox_tx) | the transmitter and gateway firmware (Arduino) |
| [tools](tools) | find the ID of your own remote with a HackRF |
| [pcb](pcb) | a small carrier board (KiCad), optional |
| [board_test](board_test) | solder test for that board |

## What you need

- Seeed **XIAO ESP32-S3** (with its Wi-Fi antenna if you want the gateway)
- **TNT-7105-QN** radio module (AMICCOM A7105), with a wire antenna of about 31 mm ([spares available](#spare-radios-and-boards-at-cost))
- the PCB in `pcb/`, or eight wires
- once: a **HackRF** (or a friend with one) to read the ID of your remote
- `arduino-cli` with the esp32 core; Python 3 with `pyserial`; for the tools `numpy` and `scipy`; for the gateway the
  Arduino library `PubSubClient`

## Spare radios and boards, at cost

The right radio module is hard to find, so I bought more than I need. I'm happy to send these to people who want to
build this, for what they cost me plus postage, while they last:

- **TNT-7105-QN radio modules.** Not tested one by one. They come from the same batch as the one that works on my board,
  so I expect them to work.
- **A couple of bare PCBs**, made by Aisler from the files in `pcb/`. To work, a board needs a radio module and a
  XIAO ESP32-S3 soldered on. I don't supply the XIAO.

Interested? [Open an issue](https://github.com/boddeke/loox-rf/issues/new?title=Spare%20parts) saying what you would like
and which country you are in. Issues are public, so **don't post your address there**.
For anything private, like your address, send a private message to
[boddeke on the Home Assistant forum](https://community.home-assistant.io/u/boddeke). If the forum doesn't let you send
messages yet (new accounts), open an issue with your forum name and I'll message you first.
No warranty.

## Getting started

1. **Find your remote's ID.** Every frame carries 52 fixed bits that identify the remote, and the receiver only
   listens to remotes it knows. Run `tools/find_remote_id.py` and tap the buttons. It prints two lines.
2. **Settings.** In `firmware/loox_tx`: `cp config.example.h config.h`, paste the two lines, and fill in Wi-Fi and MQTT
   if you want the gateway. **Keep `config.h` private:** anyone in radio range with your ID can switch your lights.
3. **Flash.** `./flash.sh PORT` for hand wiring, `--pcb` for the board, `--gateway` for the board with Wi-Fi/MQTT.
4. **Try it**, within a few metres of the receiver: `./term.py -c blast` makes the lights flash.

| Signal | Hand-wired (default) | PCB (`--pcb`, `--gateway`) |
|---|---|---|
| SCS | D0 | D10 |
| SCK | D8 | D9 |
| SDIO | D10 | D8 |
| GIO1 (data to the modulator) | D9 | D7 |
| GIO2 | D1 | D1 |
| CKO | D2 | D0 |

VDD goes to 3V3, with 100 nF and 10 µF close to the module.

## Commands (serial)

`1`..`4` lamp on, `ch <1-4> on|off`, `on`, `off`, `up [ms]`, `down [ms]`, `blast [n]`, `info`, `help`.
Use `term.py`, not `screen`: `screen` raises DTR, which can put this board in download mode.

## Gateway (MQTT)

Topics below the prefix `kitchen/lights/` (change it in `config.h`):

| Topic | Payload |
|---|---|
| `set`, `<1-4>/set` | `on` / `off` |
| `dim` | `up [ms]` / `down [ms]` |
| `schedule/set` | e.g. `07:00 on, 00:00 off`, or `none`. Runs on the board, also without network |
| `state`, `<n>/state`, `schedule`, `status`, `online` | published by the board, retained |

Home Assistant example (written from the topics above, not yet tried in Home Assistant). Repeat the block for lamps 2 to 4:

```yaml
mqtt:
  light:
    - name: "Kitchen lamp 1"
      unique_id: loox_rf_lamp_1
      command_topic: "kitchen/lights/1/set"
      state_topic: "kitchen/lights/1/state"
      payload_on: "on"
      payload_off: "off"
      availability_topic: "kitchen/lights/online"
      payload_available: "true"
      payload_not_available: "false"
```

After a power cut the board puts the lights in the state the schedule asks for. Later updates go over Wi-Fi with
`./ota.sh`.

## Good to know

- **One-way radio.** The receiver never answers, so `state` is the last command sent. The gateway does not hear the
  hand remote either.
- **No brightness value.** Dimming means transmitting "up" or "down" for a while. `on` returns to the last level.
- **All-on is not always enough.** After the hand remote had switched the lamps off, the receiver ignored all-on but obeyed
  the separate lamp commands. The gateway therefore sends both.
- **The hand remote may need two presses** after the gateway switched a lamp: it alternates on/off by itself.
- `ch 3 off` and `ch 4 off` were never captured from a remote; their checksum is calculated.
- It has only been tried with one remote. If the checksum tool reports a poor fit with yours, please open an issue.

## Credits

Project by Frank Boddeke, who provided the hardware, made the recordings, built the board and tested everything on a real
kitchen. The radio protocol was reverse-engineered by Claude (Anthropic's AI assistant) from those recordings. Claude also
wrote most of the firmware, tools and documentation.

## Disclaimer

Independent hobby project, made for interoperability with lights you own. Not affiliated with or endorsed by Häfele;
"Loox" and "Häfele" are their trademarks. No warranty. You are responsible for following the radio rules where you live.

## License

GPL-3.0-or-later, see [LICENSE](LICENSE). The A7105 register table comes from the
[DIY-Multiprotocol TX module](https://github.com/pascallanger/DIY-Multiprotocol-TX-Module) project (GPL-3.0).
