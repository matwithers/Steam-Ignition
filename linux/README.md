# Linux: SteamOS light bar

Lets SteamOS drive the C0M4T Ignition LED bar as if it were the light bar on Valve's Steam
Machine. **No kernel module, no OpenRGB, nothing to rebuild after a SteamOS update.**

> **Status: working on a real PC.** With no kernel module loaded, Steam (Big Picture) drives the
> stand-in files, and its colours and effects show on the bar through the service and the board.
> The install was still in place and running after a SteamOS update (to 3.9.10). The looks for sleep
> and wake (bridge v5) are not confirmed on hardware yet, see
> [the firmware README](../firmware/README.md#power-and-sleep-hooks).

## Files

| File | What |
|---|---|
| `c0m4t-lightbar.py` | The bridge. Python 3 standard library only, runs as root. |
| `c0m4t-lightbar.service` | systemd service that starts it before the desktop / Game Mode. |
| `c0m4t-lightbar-sleep.service` | Runs just before the PC sleeps, so the bridge can tell the board. |
| `install.sh` / `uninstall.sh` | Copy the bridge to `/var/lib/c0m4t-ignition/` and the services to `/etc/systemd/system/`. |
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

To update, pull this repository again and run `sudo ./install.sh` again. Home Assistant tells you
when it's needed: **Light Bar Bridge Update** turns on when the board's firmware goes with a
newer bridge than the one on the PC. The log says the same when the bridge finds the board.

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
   and reads that instead. Steam only writes what changes, so the bridge saves the last settings
   in `/var/lib/c0m4t-ignition/last-settings.json` and starts the files from those.
2. **Watching.** About 30 times a second it checks whether any of those files changed. Settings
   that every LED folder has (effect, delay, ...) are taken from whichever was written last.
3. **Finding the board.** It looks only at USB-serial ports with the chips used on ESP32 DevKit
   V1 boards (CP2102 `10c4:ea60`, CH340 `1a86:7523`/`55d4`), and picks the one that sends the
   board's hello line, `C0M4T Ignition leds=<n>`, every 2 seconds. If the board goes away
   (reflash, unplug) it searches again every 5 seconds. If it can't read a hello for 8 seconds,
   or the board stops understanding its messages, it reopens the port.
4. **Sending.** On every change, and every 2 seconds anyway, it sends one line:
   `LB <enabled 0|1> <effect> <delay 0-20> <brightness_scale 0-255> <17 colours as RRGGBB> v=<n>`.
   `v=` is the bridge's `BRIDGE_VERSION`; the board's hello adds `bridge=<n>`, the version its
   firmware goes with, so each side can tell when the other is out of date.
   The board draws the effect itself (`firmware/components/lightbar_link`) and remembers the last
   settings in flash, so the bar lights up as it was the moment the PC powers on, before SteamOS
   has loaded.

5. **Shutdown and sleep.** When it is stopped, the bridge sends `BYE off` (the PC is shutting down),
   `BYE reboot` or `BYE stop` (only the bridge). Before sleep, `c0m4t-lightbar-sleep.service` runs the
   script with `--going-to-sleep`: the running bridge sends `SLEEP`, then stays quiet until the PC wakes
   (or 30 s, if it doesn't sleep after all). The service holds up sleep for as long as the board's hello
   asks (`hold=<ms>`, 2 s with a sleep look, 5 s at most). This is how the board tells sleep from off.
   Steam fades the bar to brightness 0 on its way to sleep or shutdown and undoes that afterwards. So
   after `SLEEP`, `BYE off` or `BYE reboot` the bridge sends the look from before the fade, as `NEXT` and
   the rest of an `LB` line. The bar stays dark, and the board shows that look when the PC is next on.
   After waking, the bridge keeps to it until Steam writes again (30 s at most).

The serial port is opened with `HUPCL` off and DTR/RTS cleared, and kept open, because the
DevKit's auto-reset circuit restarts the ESP32 when those lines change. Linux raises them once
on the very first open, which may restart the board once per boot; that is harmless (the power
button output is off by default).

## Worth knowing

Steam writes C strings (`0 255 59\0`) over a file's old contents without truncating it, so the bridge
reads up to the first NUL.

## Still to check on a real PC

- Does the board hear `SLEEP` and `BYE off`? `journalctl -u c0m4t-lightbar -b -1` after a shutdown should end
  with "Told the board: stopping (off)".
- Does opening the port restart the board? (Watch Home Assistant's uptime when the service starts.)
