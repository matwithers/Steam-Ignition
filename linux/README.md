# Linux (phase 2): SteamOS light bar

Lets SteamOS drive the C0M4T Ignition LED bar as if it were the light bar on Valve's Steam
Machine. **No kernel module, no OpenRGB, nothing to rebuild after a SteamOS update.**

> **Status: prototype, not yet tested on a PC.** The open question is whether Steam accepts
> the stand-in light bar files (see "How it works"). Try `--watch` first.

## Files

| File | What |
|---|---|
| `c0m4t-lightbar.py` | The bridge. Python 3 standard library only, runs as root. |
| `c0m4t-lightbar.service` | systemd service that starts it before the desktop / Game Mode. |
| `install.sh` / `uninstall.sh` | Copy the bridge to `/var/lib/c0m4t-ignition/` and the service to `/etc/systemd/system/`. |
| `reference/` | Earlier scripts, kept for reference only. |

## Try it first (no install, no board needed)

From Desktop Mode, in a terminal in this folder:

```bash
sudo python3 c0m4t-lightbar.py --watch
```

Leave it running, then switch to Game Mode (or restart Steam) and change the light bar in
Steam's settings. Each change should print a line such as
`enabled=1 effect=rainbow delay=8 brightness_scale=56 led0=(255, 128, 0)`.
Ctrl+C removes the stand-in light bar again.

## Install

```bash
sudo ./install.sh
```

Then restart the PC. Logs: `journalctl -u c0m4t-lightbar -f`. Remove with `sudo ./uninstall.sh`.

On SteamOS both folders survive updates: `/etc` and `/var` are kept, only the read-only system
partition is replaced. Nothing needs `steamos-readonly disable`.

## How it works

1. **Stand-in light bar.** On a real Steam Machine, Valve's `leds-valve` driver creates
   `/sys/class/leds/valve-leds[0..16]/`, and Steam (running as the desktop user) drives the bar
   by writing plain text files there: `multi_intensity`, `brightness`, `effect`, `enabled`,
   `delay`, `brightness_scale` and so on. Bazzite does nothing more than make those files
   writable. So at start the bridge builds a copy of `/sys/class/leds` in memory (tmpfs) with the
   PC's real LEDs as links plus `valve-leds[0..16]` as ordinary writable files, with the same
   names and starting values as the driver, and mounts it over `/sys/class/leds`. When it stops
   it unmounts it again. If a real driver (or `leds-valve-shim`) is loaded, it leaves it alone
   and reads that instead.
2. **Watching.** About 30 times a second it checks whether any of those files changed. Settings
   that every LED folder has (effect, delay, ...) are taken from whichever was written last.
3. **Finding the board.** It looks only at USB-serial ports with the chips used on ESP32 DevKit
   V1 boards (CP2102 `10c4:ea60`, CH340 `1a86:7523`/`55d4`), and picks the one that sends the
   board's hello line, `C0M4T Ignition leds=<n>`, every 2 seconds. If the board goes away
   (reflash, unplug) it searches again every 5 seconds.
4. **Sending.** On every change, and every 2 seconds anyway, it sends one line:
   `LB <enabled 0|1> <effect> <delay 0-20> <brightness_scale 0-255> <17 colours as RRGGBB>`.
   The board draws the effect itself (`firmware/components/lightbar_link`) and remembers the last
   settings in flash, so the bar lights up as it was the moment the PC powers on, before SteamOS
   has loaded.

The serial port is opened with `HUPCL` off and DTR/RTS cleared, and kept open, because the
DevKit's auto-reset circuit restarts the ESP32 when those lines change. Linux raises them once
on the very first open, which may restart the board once per boot; that is harmless (the power
button output is off by default).

## Things to check on a real PC

- Does Steam show the light bar settings with the stand-in files, and do `--watch` lines appear?
  If Steam looks the light bar up through udev rather than just the folder, it will not see it,
  and we need another approach.
- Does Steam replace each file's contents when writing (normal), rather than writing into it?
- Does opening the port restart the board? (Watch Home Assistant's uptime when the service starts.)
- Light bar LED count: the board says how many LEDs it drives (`lightbar_leds` in the firmware,
  24 now); your old JGINYUE script used 28.
