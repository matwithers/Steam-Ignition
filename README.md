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
| PC state (on / asleep / off) in Home Assistant | Reads the motherboard PWR LED header through an optocoupler. If the LED is dark in sleep, the light bar bridge on the PC says which one it is | Working on hardware, including telling sleep from off on a PC whose LED is dark in sleep |
| Power on, power off, sleep and wake hooks | **PC Event** in Home Assistant for automations | Working on hardware |
| Light bar looks for those four moments | Optional, off by default | Working on hardware |
| Power on, sleep, wake, force off from Home Assistant | Pulses the motherboard PWR SW header through an optocoupler | Power press working on hardware; sleep and force off from HA not yet checked |
| Case power button and power LED | Wired through the board in hardware, so they work even with the ESP32 off | Done (hardware) |
| Wake on controller | While the PC is off or asleep the ESP32 takes the PC's Bluetooth address, so a paired controller that tries to reconnect reaches the ESP32 instead, which then presses power. Classic BT and BLE (Xbox). | Working on hardware with two 8BitDo Ultimate 2C (Classic BT). BLE (Xbox) not yet tested |
| Configure from Home Assistant | Every setting is on the device page, grouped by name. No YAML | Working |
| ARGB light bar from Home Assistant | 13 effects, with colour, speed and brightness, with or without the SteamOS bridge. A [dashboard card](firmware/README.md#dashboard-card) puts them in one place | Effects working on hardware |
| Night mode | Dims or darkens the bar on a schedule, from sunset to sunrise, or by automation, whoever controls it | Working on hardware |
| Status animations | Waking, controller refused, failed boot | Working on hardware |
| SteamOS controls the light bar like a real Steam Machine | A user-space service gives Steam the same `valve-leds` light bar files it drives on a real Steam Machine (no kernel module) and forwards Steam's settings to the board over USB. The board draws the effects and remembers them | Working on a real PC, including remembering the last look at power-on |

## How it fits together

```
          Home Assistant  <── Wi-Fi (ESPHome API) ──┐
                                                    │
 Case PWR SW ──┐  (wired straight through)    ┌──────┴──────────┐
 Case PWR LED <┤                             │ ESP32 DevKitC V4 │
               ├── C0M4T Ignition carrier ───┤  (ESPHome)       │── ARGB ──> front LED bar (SATA 5 V)
 MB PWR SW  <──┤   (optocouplers U2, U3)     └──────┬──────────┘
 MB PWR LED ──>┘                                    │ USB (DevKit USB-UART) to MB USB header, powers ESP32
                                                    ▼
                                         SteamOS: c0m4t-lightbar service

 Game controller ── Bluetooth ──> PC (when on)  /  ESP32 spoofing the PC address (when off/asleep)
```

More detail: [docs/architecture.md](docs/architecture.md). Pinout and electrical notes:
[docs/hardware.md](docs/hardware.md).

## Repository layout

| Path | What |
|---|---|
| [`firmware/`](firmware/README.md) | ESPHome config and external components for the board |
| [`firmware/reference/`](firmware/reference/) | The first working prototype config, kept for reference |
| [`linux/`](linux/README.md) | PC-side light bar bridge for SteamOS |
| [`home-assistant/`](home-assistant/light-bar-card.yaml) | Optional [light bar card](firmware/README.md#dashboard-card) and [settings dashboard](firmware/README.md#settings-dashboard) |
| [`docs/`](docs/) | Hardware and architecture documents |
| [`static/`](static/) | Install web page (GitHub Pages) |
| [`.github/workflows/`](.github/workflows/) | Firmware build and release pipeline ([RELEASING.md](RELEASING.md)) |
| [`CLAUDE.md`](CLAUDE.md) | Rules and context for AI assistants working on this repo |

## Getting started

Install from the web page (<https://matwithers.github.io/Steam-Ignition/>), then add the board in Home Assistant. No YAML, no ESPHome Device Builder.
Step by step: [firmware/README.md](firmware/README.md). Making a release: [RELEASING.md](RELEASING.md).

To let SteamOS drive the light bar, also install the bridge on the PC: [linux/README.md](linux/README.md).

## Roadmap

The first release was 26.12.1 (v1.0). Everything planned since then is built; what's left is below.

### Still to check on hardware
- [x] **PC Event** for all four changes, with **PC Sleep Detection** on Inferred, on a PC whose LED is dark in sleep
- [x] The light bar at power on, power off and wake
- [x] The sleep look follows Steam's colour without a dark gap
- [ ] Sleep and force off from Home Assistant
- [ ] A BLE (Xbox) controller

### On hold
Mat isn't convinced how useful these are (December 2026).
- [ ] **Wake from HA or voice:** a "wake and launch Big Picture" button, e.g. "Hey Google, turn on the Steam Machine"
- [ ] **Stuck PC safety:** notice a PC with no USB link some time after power-on and offer a force restart from HA

### Optional
- [ ] The PC tells the board its Bluetooth address and paired controllers over the USB link, so they needn't be typed in

### Ideas
- [ ] **Clearer settings in Home Assistant**, more so with several boards in one house. Parked in December 2026
  - **Group pages:** Controller, Light Bar and Night Mode each get a page under the board's own, instead of one
    long Configuration list. Built on the branch `claude/project-thread-xra86o` (commit `ed835ea`): it compiles, and
    saved settings and entity ids carried over with simulated boards, three in one HA. Not tried on a real board.
  - **Settings dashboard:** the [optional one](firmware/README.md#settings-dashboard) works, but covers one
    board, so each board needs its own copy with its own entity ids.
- [ ] **Firmware without Home Assistant:** an alternative build for people who don't use HA, set up and
  controlled from a web page the board serves itself. Not started. The groundwork, from a look at the
  code and ESPHome 2026.12:
  - **Unaffected:** power, PC state, controller wake, the light bar and its effects, the SteamOS bridge and
    the Wi-Fi setup hotspot. None of the C++ components need HA, and settings are saved on the board.
  - **Web page:** ESPHome's `web_server` can show the existing settings and buttons, in groups, and
    install the updates the board already finds on GitHub.
  - **To replace:** the clock for scheduled night mode (HA today; internet time plus a time zone
    setting), and HA's sun for **Sunset to Sunrise** (ESPHome's `sun` plus a location setting).
  - **To remove:** the HA connection (`api:`), which by default restarts a board that HA has stopped
    connecting to after 15 minutes. HA automations on **PC Event** have no equivalent.
  - **To build:** a second factory file with its own update manifest, a choice on the install page, and
    wording that doesn't mention HA.
  - **Open questions:** a separate build, or one firmware for everyone with the web page as an option? Is
    ESPHome's stock page good enough, or does it need our own? How does each user set a password (ESPHome
    fixes it at build time, and the page can press power)? Is there enough free memory with Bluetooth and
    the web page both running (to measure on a board)?

### Done
- [x] **Home Assistant, power and controller wake:** PC state, power and force off buttons, wake from
  Classic Bluetooth and BLE controllers with a guard time, up to 4 allowed controllers
- [x] **One firmware for every board:** install from a web page, set up on the device page, updates in HA
- [x] **SteamOS light bar:** the bridge, Steam's effects drawn on the board, the last look remembered,
  recovery of the USB link after sleep, no kernel module
- [x] **Light bar from HA:** 13 effects, speed and brightness sliders, any bar length (**Light Bar LEDs**),
  use without the bridge, and Steam's colour mirrored in HA
- [x] **Night mode:** scheduled, sunset to sunrise, or by automation
- [x] **Status animations:** waking, controller refused, failed boot
- [x] **Bridge version check:** HA says when the PC needs the newer bridge
- [x] **Debug Logging** switch in HA
- [x] **Tidier Configuration panel** and a **dashboard card** for the light bar

## Licence

This project is licensed under the [GNU General Public License v3.0 or later](LICENSE) (GPL-3.0-or-later). You are
free to use, study, change and share it. If you distribute a modified version or anything built
on it, you must release that under GPL-3.0 too, with its source code.
