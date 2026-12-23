# CLAUDE.md

Guidance for Claude (and other AI assistants) working in this repository. Read this first, then
`README.md`, `docs/architecture.md` and `docs/hardware.md`.

## What this project is

**C0M4T Ignition** is a small carrier board for an **ESP32 DevKit V1** that sits inside a DIY
"Steam Machine" style PC. It:

1. Senses the PC's state from the motherboard **PWR LED** header (on / sleeping / off).
2. Presses the motherboard **PWR SW** header (power on, sleep/wake, force off). The case power
   button and power LED are passed through in hardware.
3. Wakes the PC when a paired **game controller** is switched on, by impersonating (spoofing) the
   PC's Bluetooth address while the PC is off or asleep.
4. Runs **ESPHome**, so Home Assistant sees the PC's state and can control it. Home
   Assistant discovers it and every setting is on its device page; the Device Builder is optional.
5. Drives an **ARGB LED bar** on the front of the case, from Home Assistant or by letting
   **SteamOS** control it as if it were the real Steam Machine light bar, without OpenRGB.

The hardware is finished. This repo is **software only**: ESPHome config, ESPHome external
components (C++), and Linux code for the PC side.

## Where the project is

Release 26.12.1 (v1.0) is out, and both halves are built: Home Assistant, power and controller wake
(`firmware/`), and the light bar from HA and SteamOS (`firmware/` + `linux/`). What's left is fixes,
hardware checks and a few ideas on hold: see the roadmap in `README.md`. Don't start on-hold items
without being asked, and don't document something as working on hardware until Mat has confirmed it.

## Git workflow

Early development with two people: **commit straight to `main`**, no feature branches or pull
requests unless asked. Every push to `main` builds the firmware in CI; keep it green.

## Repository layout

```
CLAUDE.md                  This file
README.md                  Overview, status, roadmap
docs/
  hardware.md              Board, pinout, electrical notes (source of truth for GPIOs)
  architecture.md          How each feature works and why
home-assistant/
  light-bar-card.yaml      Dashboard card for users to paste into HA; uses the entity ids of the firmware
  settings-dashboard.yaml  Optional dashboard with the settings in groups. No comments in it: HA asks about them on paste
firmware/                  ESPHome
  README.md                Install, Home Assistant setup, developer notes
  c0m4t-ignition.yaml      Core config (every board runs this)
  c0m4t-ignition.factory.yaml  Core + local components + update checks; releases
  c0m4t-ignition.adopt.yaml    Core + components from GitHub; target of Device Builder "Take Control"
  components/              ESPHome external components (C++): bar_effects, bar_status, controller_wake, lightbar_link
  reference/               Earlier configs kept for reference only. Never edit these.
static/                    Install web page (GitHub Pages, ESP Web Tools)
.github/workflows/         Release pipeline (esphome/workflows); see RELEASING.md
linux/                     PC-side code for SteamOS
  README.md                How the light bar bridge works, install, test
  c0m4t-lightbar.py        The bridge (stdlib Python, systemd service, no kernel module)
  reference/               Earlier scripts, reference only
```

## Hardware facts that code must respect

Full detail is in `docs/hardware.md`. The ones that bite:

- MCU is the **original ESP32 (ESP32-D0WD, WROOM-32)**, not an S3/C3. It has **Classic BT
  (BR/EDR) and BLE**, but **no native USB**. The DevKit's USB port is a USB-UART bridge
  (CP2102 or CH340), so the PC sees it as `/dev/ttyUSB*`, which is wired to `UART0` (GPIO1/3).
  UART0 carries the SteamOS light bar link, so the logger is off on UART0 (logs over Wi-Fi) and
  there is no Improv serial.
- **GPIO34-39 are input only and have no internal pull-ups or pull-downs.** GPIO34 (PWR LED
  sense) relies on the pull-up on the carrier board.
- **Opening the serial port from the PC can reset the ESP32**: the DevKit's auto-reset circuit is
  driven by DTR/RTS. Any PC-side code must open the port with DTR and RTS held low and with
  `HUPCL` off. Never assume the port is safe to open with defaults.
- Pins (board Rev H): PWR SW press = **GPIO25** (opto U2), PWR LED sense = **GPIO34** (opto U3,
  active low, so `inverted: true`), ARGB data = **GPIO4**. Spare on J4: GPIO26, 27, 32, 33.
  The case button and case LED are wired in hardware; the ESP32 can't see or drive them.
  Keep pins in `substitutions:`.
- **Power:** the ESP32 runs from its USB socket (motherboard USB header, needs 5 V standby with
  ErP off). The light bar runs from SATA 5 V, so it is **dark whenever the PC is off**.

## Firmware conventions (ESPHome)

- Framework: **ESP-IDF** (`esp32.framework.type: esp-idf`). Not Arduino.
- Keep every GPIO, timing and MAC address in `substitutions:` at the top of the YAML.
- `firmware/c0m4t-ignition.yaml` is **one generic firmware for every board**: `name_add_mac_suffix`,
  no Wi-Fi details (setup hotspot), API encryption with no built-in key (HA provisions
  a per-board key on Add, `provisioning: timeout: 30min`), so HA discovers each board and the user
  only picks a name and area. **Users never have to edit YAML**: they install from the web page
  and get updates in HA. Device Builder users can "Take Control", which writes a wrapper with
  `!secret` Wi-Fi around `c0m4t-ignition.adopt.yaml`. The core file has no `external_components`;
  the factory and adopt files each add their own (local vs GitHub). Per-user settings are HA entities, nothing else.
  Never commit `secrets.yaml`. MAC addresses of a user's PC and controllers are personal: don't hard-code them
  in committed configs; expose them as Home Assistant config entities (`text`) or substitutions
  with placeholder values.
- Anything Home Assistant should change at run time (controller MACs, wake enabled, LED mode)
  is a `text`, `switch`, `select` or `number` entity with `restore_value` / `restore_mode`, so
  the device is fully configurable from HA after adoption.
- **Entity names and pages:** settings are grouped into HA child devices (`esphome: devices:`):
  Controller, Light Bar and Night Mode; the PC and general ones stay on the board's page. HA puts the page's
  name in front of the entity's in the entity id, so don't repeat it: `name: "Speed"` with
  `device_id: page_light_bar` is `..._light_bar_speed`. Avoid renaming or moving between pages: the id can
  change, and the saved value is lost unless `on_boot` carries it over. If you must, add it there, to the
  table in `firmware/README.md` if the id changes and, if used, to the files in `home-assistant/`. Those
  are optional extras: the device pages alone must always be enough.
- The power switch output must never be left asserted. Pulses go through one script with a
  fixed maximum length, and the output has `restore_mode: ALWAYS_OFF`.
- Custom C++ lives in `firmware/components/<name>/` as ESPHome external components with a
  `__init__.py` schema. Prefer stock ESPHome components when one does the job.
- Bluetooth: only one owner of the BT controller. Don't mix ESPHome's `esp32_ble_tracker` with a
  custom component that also initialises Bluedroid unless the custom one is built on top of it.

### Build and check

```bash
pip install esphome            # or use the ESPHome Device Builder add-on in Home Assistant
cd firmware
esphome config c0m4t-ignition.factory.yaml     # validate
esphome compile c0m4t-ignition.factory.yaml    # full build (downloads the ESP-IDF toolchain)
esphome run c0m4t-ignition.factory.yaml        # flash over USB or OTA
```

Always run at least `esphome config` after editing YAML, and `esphome compile` after touching C++.

## Linux conventions

- When you change `linux/c0m4t-lightbar.py` in a way users should install, bump `BRIDGE_VERSION`
  in it. The firmware reads that number at build time, so HA then shows "Light Bar Bridge
  Update" on PCs with the older bridge. No firmware edit needed.

- Target is **SteamOS 3.x** (Arch based, read-only root, `linux-neptune` kernel), but keep the
  code working on Bazzite / other Arch and Fedora based distros.
- **No kernel modules** if at all possible: rebuilding one after every SteamOS kernel update is
  what we are avoiding. Install into `/etc` and `/var` (kept by SteamOS updates); never need
  `steamos-readonly disable`.
- Userspace daemon: Python 3 standard library only (no pip installs on SteamOS), run as a
  systemd service.
- Never require OpenRGB.

## Things not to do

- Don't redesign the hardware or suggest board changes unless asked. Report pin conflicts instead.
- Don't edit files in `firmware/reference/`. Copy what you need into the real config.
- Don't leave the ESP32 spoofing the PC's Bluetooth address while the PC is on. Two radios with
  one address break the PC's Bluetooth.
- Don't commit secrets, `secrets.yaml`, `.esphome/` build folders, or personal MAC addresses.
