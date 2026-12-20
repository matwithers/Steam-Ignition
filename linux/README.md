# Linux (phase 2): SteamOS light bar

Not written yet. This folder will hold the PC-side code that lets SteamOS drive the
C0M4T Ignition LED bar as if it were the light bar on Valve's Steam Machine, without OpenRGB.

## Planned parts

| Part | What |
|---|---|
| `kernel/` | `c0m4t-leds` kernel module (GPL-2.0, DKMS). Registers `/sys/class/leds/valve-leds[0..16]` with the same attributes as Valve's `leds-valve` driver, so Steam drives it. Exposes the state on a pollable character device. |
| `bridge/` | Python 3 service (standard library only). Waits for light bar changes, renders Steam's effects, sends frames to the board over `/dev/ttyUSB*`. Also tells the board when the PC is about to sleep or shut down. |
| `udev/` | Rule that gives the board's serial port a stable name (`/dev/c0m4t-ignition`). |
| `systemd/` | Service unit and sleep/shutdown hooks. |
| `install.sh` | Installer that handles SteamOS's read-only root and DKMS. |

See [../docs/architecture.md](../docs/architecture.md#5-the-led-bar-phase-2) for how it works and
the open questions.

## Notes for whoever writes it

- Open the serial port with DTR and RTS deasserted and `HUPCL` off, or the ESP32 resets.
- Ignore bytes until a valid frame header: the ESP32 prints a ROM banner on every reset.
- SteamOS: `steamos-readonly disable` is needed to install kernel headers and the module, and a
  SteamOS update may undo it. Keep the installer re-runnable.
