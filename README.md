# C0M4T Ignition

Power, wake and light bar control for DIY Steam Machines, built on an ESP32 and ESPHome.

The C0M4T Ignition board sits between the case and the motherboard. It sees whether the PC is
on, asleep or off, presses the power button for you, wakes the PC when you switch on a game
controller, and drives the ARGB light bar on the front of the case. It shows up in
Home Assistant as an ESPHome device.

![C0M4T Ignition board](docs/img/board.png)

## Features

| Feature | How | Status |
|---|---|---|
| PC state (on / asleep / off) in Home Assistant | Reads the motherboard PWR LED header through an optocoupler. If the LED is dark in sleep, the light bar bridge on the PC says which one it is | On and off work on hardware; telling sleep from off is not yet checked |
| Power on, power off, sleep and wake hooks | **PC Event** in Home Assistant for automations, and an optional light bar look for each | Tested off the board only |
| Power on, sleep, wake, force off from Home Assistant | Pulses the motherboard PWR SW header through an optocoupler | Power press working on hardware; sleep and force off from HA not yet checked |
| Case power button and power LED | Wired through the board in hardware, so they work even with the ESP32 off | Done (hardware) |
| Wake on controller | While the PC is off or asleep the ESP32 takes the PC's Bluetooth address, so a paired controller that tries to reconnect reaches the ESP32 instead, which then presses power. Classic BT and BLE (Xbox). | Working on hardware with two 8BitDo Ultimate 2C (Classic BT). BLE (Xbox) not yet tested |
| Configure from Home Assistant | ESPHome entities for controller addresses, wake on/off, guard time | Written |
| ARGB light bar | ESPHome addressable light on the ARGB header. 13 effects, with colour, speed and brightness set in Home Assistant, with or without the SteamOS bridge | Light works on hardware; the new effects are tested off the board only |
| SteamOS controls the light bar like a real Steam Machine | A user-space service gives Steam the same `valve-leds` light bar files it drives on a real Steam Machine (no kernel module) and forwards Steam's settings to the board over USB. The board draws the effects and remembers them | Working on a real PC, including sleep/wake and remembering the last look at power-on |

## How it fits together

```
          Home Assistant  <── Wi-Fi (ESPHome API) ──┐
                                                    │
 Case PWR SW ──┐  (wired straight through)    ┌──────┴──────────┐
 Case PWR LED <┤                             │  ESP32 DevKit V1 │
               ├── C0M4T Ignition carrier ───┤  (ESPHome)       │── ARGB ──> front LED bar (SATA 5 V)
 MB PWR SW  <──┤   (optocouplers U2, U3)     └──────┬──────────┘
 MB PWR LED ──>┘                                    │ USB (DevKit USB-UART) to MB USB header, powers ESP32
                                                    ▼
                                         SteamOS: c0m4t-lightbar service (phase 2)

 Game controller ── Bluetooth ──> PC (when on)  /  ESP32 spoofing the PC address (when off/asleep)
```

More detail: [docs/architecture.md](docs/architecture.md). Pinout and electrical notes:
[docs/hardware.md](docs/hardware.md).

## Repository layout

| Path | What |
|---|---|
| [`firmware/`](firmware/README.md) | ESPHome config and external components for the board |
| [`firmware/reference/`](firmware/reference/) | The first working prototype config, kept for reference |
| [`linux/`](linux/README.md) | PC-side light bar code for SteamOS (phase 2) |
| [`docs/`](docs/) | Hardware and architecture documents |
| [`static/`](static/) | Install web page (GitHub Pages) |
| [`.github/workflows/`](.github/workflows/) | Firmware build and release pipeline ([RELEASING.md](RELEASING.md)) |
| [`CLAUDE.md`](CLAUDE.md) | Rules and context for AI assistants working on this repo |

## Getting started

Install from the web page (<https://matwithers.github.io/Steam-Ignition/>, once the repository is
public), then add the board in Home Assistant. No YAML, no ESPHome Device Builder.
Step by step: [firmware/README.md](firmware/README.md). Making a release: [RELEASING.md](RELEASING.md).

## Roadmap

### Phase 0: understand and document (now)
- [x] CLAUDE.md, READMEs, hardware and architecture docs
- [x] Keep the prototype config as a reference
- [x] Pinout and jumpers from the board renders (Rev H)
- [ ] Prototype external components (`classic_bt_scanner`, `steam_bar_composer`): source not available yet, so phase 1 writes its own Bluetooth wake component

### Phase 1: Home Assistant, power and controller wake
- [x] New `firmware/c0m4t-ignition.yaml` built from the prototype, with all pins in `substitutions`
- [x] PC state as On / Sleeping / Off, using LED blink detection (not just a long `delayed_off`)
- [x] Buttons in HA: Power (short press), Force off (long press), plus a `switch` that turns the PC on/off by state
- [x] Controller wake for Classic BT controllers (DualSense, DualShock 4, Switch Pro, 8BitDo) with the PC address spoofed only while the PC is off or asleep
- [x] Controller wake for BLE controllers (Xbox Series, newer 8BitDo) by passive scanning for their address
- [x] PC Bluetooth address and controller addresses set from Home Assistant, not hard-coded
- [x] One generic firmware for every board: shows up in HA's Discovered list, user picks name and area
- [x] Install from a web page, updates offered in Home Assistant, no YAML for users
- [x] **Before the first release, undo the dev-phase setup** in `firmware/c0m4t-ignition.yaml`: name back to `c0m4t-ignition` with `name_add_mac_suffix: true`, remove the `!secret` Wi-Fi, move `external_components` back out of the core into the factory file, delete the dummy `firmware/secrets.yaml` and its `.gitignore` exception
- [x] Make the repository public and do the first release ([RELEASING.md](RELEASING.md)): 26.12.1 (v1.0)
- [x] Guard time after shutdown so a controller turning itself off does not turn the PC back on
- [x] Hardware test: two 8BitDo Ultimate 2C controllers (Classic BT) wake the PC
- [ ] Still to check on hardware: sleep and force off from HA, sleep detection, a BLE (Xbox) controller
- [x] **Debug Logging** switch in HA (Mat's idea): VERBOSE logs for controller wake, the light bar link and PC state, off by default, kept across restarts

### Phase 2: LED bar
- [x] Stand-in `/sys/class/leds/valve-leds[0..16]` from user space (tmpfs + bind mount), no kernel module
- [x] Bridge service: finds the board on USB by itself, sends Steam's settings when they change
- [x] Firmware: `lightbar_link` draws Steam's effects, remembers the last ones for the next power-on; **Light Bar Control** picks SteamOS or HA
- [x] Installer that needs no `steamos-readonly disable` and survives SteamOS updates
- [x] Tested on the PC: Steam (Big Picture) writes colour changes to the stand-in files (`--watch`), with no kernel module loaded
- [x] Whole chain tested on the PC: Steam's colours and effects show on the bar through the service and board
- [x] Sleep and wake: the bar comes back almost straight away (bridge and board recover the USB link by themselves)
- [x] Power off and on: the bar starts with Steam's last look (rainbow) as soon as the PC powers on
- [ ] Optional: the PC tells the board its Bluetooth address and paired controllers over the same link
- [x] **Power on, power off, sleep and wake hooks** (Mat's idea): **PC Event** triggers HA automations, and each has an optional light bar look with its own colour, brightness and effect. **Sleep Detection** (Mat's idea) picks how sleep is told from off: Inferred (from the bridge's goodbye at shutdown) or Power LED. Built and tested off the board; still to check on hardware
- [x] **Effects from HA** (Mat's idea), overriding the bridge or without it installed: Steam's kinds (breathe, rainbow, patrol) and our own (Comet, Heartbeat, Reactor, Lava Lamp, Ember, Aurora, Ocean, Synthwave and more), with **Light Bar Speed**. **Use Light Bar Bridge** off tells the board not to expect a bridge. Built and tested off the board; still to check on hardware
- [x] **Light Bar LEDs** number in HA (Mat's idea): set the bar's LED count (1 to 120) without editing the YAML, for bars of other lengths. The firmware is built for 120 and only drives the first N; Steam's 17 zones stretch across them
- [x] **Night mode:** dim the bar or switch it off at set times from HA (or by an automation), even while Steam is in control. **Night Mode** (Off / Scheduled / Sunset to Sunrise / On; Mat's idea: follow HA's sun), **Night Mode Start** and **End**, **Night Mode Brightness** (0 % = off)
- [x] **Bridge version check:** **Light Bar Bridge Update** in HA turns on when the bridge on the PC is older than the one the board's firmware goes with (details in **Light Bar Bridge**). The firmware reads the version from `linux/c0m4t-lightbar.py` when it's built, so the two can't drift apart
- [x] **Status animations:** a blue pulse while a controller wakes the PC, amber flashes when a controller is refused (shown at the next power-on, as the bar has no power before that), a red pulse if the PC is on but hasn't finished booting after 3 minutes. Built and tested off the board; still to check on hardware
- [x] **Mirror the bar in HA:** with Light Bar Control "SteamOS", the **Light Bar** light in HA follows what Steam sets (on/off, colour, brightness), so automations (e.g. room lights matching the game) can follow it. Rainbow keeps the last colour, since it has no single one

### Later ideas (not started)
- [ ] **Tidier Configuration panel in HA** (Mat's idea): group related settings (controller wake, light bar, power) so they sit together, for example with name prefixes (HA sorts each section by name) and by moving items between Configuration and Diagnostic. Also (Mat): show **Night Mode Start** and **End** only when **Night Mode** is "Scheduled". ESPHome can't hide entities at run time, so this needs a dashboard card: one card to paste into a dashboard with the light bar's effect, colour, speed and brightness together (HA's own light window can't show the speed), which also hides the Night Mode times unless "Scheduled" is picked
- [ ] **On hold** (Mat, Dec 2026: not convinced how useful it is). **Wake from HA or voice:** a "wake and launch Big Picture" button, e.g. "Hey Google, turn on the Steam Machine"
- [ ] **On hold** (same). **Stuck PC safety:** notice a PC with no USB link some time after power-on and offer a force restart from HA

## Licence

This project is licensed under the [GNU General Public License v3.0 or later](LICENSE) (GPL-3.0-or-later). You are
free to use, study, change and share it. If you distribute a modified version or anything built
on it, you must release that under GPL-3.0 too, with its source code.
