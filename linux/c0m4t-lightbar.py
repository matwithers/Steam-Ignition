#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""C0M4T Ignition light bar bridge for SteamOS (no kernel module).

On a real Steam Machine, Steam drives the front light bar by writing plain text files under
/sys/class/leds/valve-leds[0..16]/ (multi_intensity, brightness, effect, delay, ...). This
daemon makes those files exist on any PC, without a kernel driver:

  1. At start it builds a copy of /sys/class/leds in memory (tmpfs): the PC's real LEDs as
     links, plus valve-leds[0..16] as ordinary files that anyone may write. It then mounts
     that copy over /sys/class/leds, so Steam finds a light bar.
  2. It watches those files.
  3. It finds the C0M4T Ignition board on USB by itself and sends it Steam's settings
     whenever they change. The board draws the effects (rainbow, breath, ...) and remembers
     the last settings, so the bar lights up as soon as the PC powers on.
  4. It tells the board when the PC is about to shut down or sleep, so the board can tell the
     two apart once the power LED goes dark, and can show a light bar look for each.

Nothing is built against the kernel, so kernel and SteamOS updates don't break it.
Python 3 standard library only. Runs as root (it mounts), normally as a systemd service.

  sudo python3 c0m4t-lightbar.py            run the bridge
  sudo python3 c0m4t-lightbar.py --watch    no board needed: print what Steam writes
  sudo python3 c0m4t-lightbar.py --undo     remove the stand-in light bar
  c0m4t-lightbar.py --going-to-sleep        run by c0m4t-lightbar-sleep.service before sleep

The file layout follows the Steam Machine driver as reproduced by leds-valve-shim
(steamos-led-wled, MIT), which Steam Machine light bar owners already use.
"""

import argparse
import errno
import fcntl
import glob
import json
import os
import select
import shutil
import signal
import struct
import subprocess
import sys
import termios
import time

# ---------------------------------------------------------------------------------------------
# Settings

# Bump this whenever the bridge changes in a way users should install. It is sent to the board
# with every message; the firmware is built with the same number (read from this file), so
# Home Assistant can show "Light Bar Bridge: Out of date" when the PC has an older copy.
BRIDGE_VERSION = 7

LEDS_DIR = "/sys/class/leds"
STAGE_DIR = "/run/c0m4t-ignition/leds"   # tmpfs copy that is mounted over LEDS_DIR
SAVE_FILE = "/var/lib/c0m4t-ignition/last-settings.json"
RUN_FILE = "/run/c0m4t-ignition/bridge"  # "<pid> <ms>": the running bridge, for --going-to-sleep
MAX_SLEEP_HOLD_MS = 5000                 # never hold up sleep for longer than this
STEADY_S = 3.0                           # unchanged this long: a look, not a step in a fade
SLEEP_FADE_S = 10.0                      # a fade this close to sleep is Steam's, not the user's
SHUTDOWN_FADE_S = 30.0                   # the same for shutdown, which can take a while
WAKE_WAIT_S = 30.0                       # how long to wait for Steam to undo it after waking
SLEEP_WAIT_S = 30.0                      # told to sleep but still awake after this: carry on
SAVE_AFTER_S = 5.0                       # save once unchanged this long (skips Steam's fades)
SRC_LEDS = 17                            # Steam's light bar has 17 RGB LEDs
LED_NAME = "valve-leds[{}]"
POLL_S = 0.03                            # how often to check Steam's files (about 33 per second)
KEEPALIVE_S = 2.0                        # resend the settings this often even if unchanged
DEFAULT_TARGET_LEDS = 28                 # only for the log; the board knows its own LED count

# USB-serial chips used on ESP32 DevKit V1 boards: CP2102 and CH340/CH341.
USB_IDS = {("10c4", "ea60"), ("1a86", "7523"), ("1a86", "55d4")}
BAUD = termios.B115200
HELLO = b"C0M4T Ignition"                # the board sends "C0M4T Ignition leds=28 ..." every 2 s
HELLO_WAIT_S = 3.0
DEAF_S = 8.0                             # no hello, or its ok= count stuck, this long: reopen

EFFECTS = ["off", "manual", "normal", "rainbow", "breath", "patrol", "factory", "demo"]

# Files in each valve-leds[N] folder and their starting values, as the Steam Machine driver
# (and leds-valve-shim) report them. "rw" files can be written by Steam.
FILES = {
    # standard multicolour LED class files
    "brightness": ("rw", "255"),
    "max_brightness": ("ro", "255"),
    "multi_index": ("ro", "red green blue"),
    "multi_intensity": ("rw", "0 0 0"),
    "trigger": ("rw", "[none]"),
    # light bar files (shared by all 17 LEDs)
    "enabled": ("rw", "1"),
    "effect": ("rw", "off"),
    "effect_index": ("ro", " ".join(EFFECTS)),
    "delay": ("rw", "0x08"),
    "delay_range": ("ro", "0-20"),
    "breath_offset": ("rw", "0x04"),
    "breath_level": ("rw", "0x20"),
    "patrol_num": ("rw", "0x03"),
    "color_shift": ("rw", "0x05"),
    "brightness_scale": ("rw", "0x38"),
    "brightness_startup": ("rw", "0x38"),
    "multi_intensity_startup": ("rw", "0 0 255"),
    "uevent": ("ro", ""),
}
SHARED = ["enabled", "effect", "delay", "breath_offset", "breath_level", "patrol_num",
          "color_shift", "brightness_scale"]


def log(*args):
    print(*args, flush=True)


# ---------------------------------------------------------------------------------------------
# Stand-in light bar files (tmpfs mounted over /sys/class/leds)

def is_mounted(path):
    path = os.path.realpath(path)
    with open("/proc/self/mountinfo") as f:
        return any(line.split()[4] == path for line in f)


def real_lightbar_present():
    """A real Steam Machine (or leds-valve / leds-valve-shim) already provides the files."""
    return (not is_mounted(LEDS_DIR)) and os.path.exists(
        os.path.join(LEDS_DIR, LED_NAME.format(0)))


def build_stage(leds_dir=LEDS_DIR, stage_dir=STAGE_DIR, mount=True, saved=None):
    """Make the stand-in /sys/class/leds. Returns the folder Steam will see.
    saved: starting values from load_settings(), one {file: value} per LED."""
    if mount and is_mounted(leds_dir):
        log(f"{leds_dir} already replaced; reusing it")
        return leds_dir
    os.makedirs(stage_dir, exist_ok=True)
    if mount and not is_mounted(stage_dir):
        subprocess.run(["mount", "-t", "tmpfs", "-o", "mode=0755,size=8m",
                        "c0m4t-leds", stage_dir], check=True)
    # The PC's own LEDs (keyboard Caps Lock etc.) stay reachable through links.
    for name in os.listdir(leds_dir):
        if name.startswith("valve-leds"):
            continue
        link = os.path.join(stage_dir, name)
        if not os.path.lexists(link):
            os.symlink(os.path.realpath(os.path.join(leds_dir, name)), link)
    for i in range(SRC_LEDS):
        d = os.path.join(stage_dir, LED_NAME.format(i))
        os.makedirs(d, exist_ok=True)
        os.chmod(d, 0o755)
        for fname, (mode, value) in FILES.items():
            p = os.path.join(d, fname)
            if saved and mode == "rw":
                value = saved[i].get(fname, value)
            with open(p, "w") as f:
                f.write(value + "\n")
            # Writable for everyone, like Bazzite's udev rule does for the real driver,
            # because Steam runs as the desktop user, not root.
            os.chmod(p, 0o666 if mode == "rw" else 0o444)
    if mount:
        subprocess.run(["mount", "--bind", stage_dir, leds_dir], check=True)
        log(f"Stand-in light bar mounted on {leds_dir} (valve-leds[0..{SRC_LEDS - 1}])")
        return leds_dir
    return stage_dir


def undo():
    for path in (LEDS_DIR, STAGE_DIR):
        while is_mounted(path):
            subprocess.run(["umount", "-l", path], check=False)
    shutil.rmtree(os.path.dirname(STAGE_DIR), ignore_errors=True)
    log("Stand-in light bar removed")


def load_settings(path=SAVE_FILE):
    """Steam's settings from before the bridge last stopped, or None. Steam only writes what
    changes, so starting from the defaults would leave a plain colour black until it is
    picked again."""
    try:
        with open(path) as f:
            leds = json.load(f)
    except (OSError, ValueError):
        return None
    if (isinstance(leds, list) and len(leds) == SRC_LEDS
            and all(isinstance(led, dict) and all(isinstance(v, str) for v in led.values())
                    for led in leds)):
        return leds
    return None


def save_settings(leds, path=SAVE_FILE):
    """Written to a new file first, so a power cut can't leave half a file."""
    tmp = path + ".new"
    try:
        with open(tmp, "w") as f:
            json.dump(leds, f)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, path)
    except OSError as e:
        log(f"Couldn't save the light bar settings ({e.strerror})")


# ---------------------------------------------------------------------------------------------
# Reading what Steam wrote

def _read(path):
    """A value as Steam wrote it. Steam ends each value with a NUL byte (C string) and
    does not always truncate the file, so stop at the first NUL or newline."""
    try:
        with open(path, "rb") as f:
            data = f.read(256)
    except OSError:
        return ""
    data = data.split(b"\x00", 1)[0].split(b"\n", 1)[0]
    return data.decode("ascii", "replace").strip()


def _num(text, default=0):
    try:
        return int(text.split()[0], 0)
    except (ValueError, IndexError):
        return default


def _on(text, default=True):
    """An on/off value: Steam writes "true" or "false", the driver's own values are 1 and 0."""
    text = text.lower()
    if text in ("true", "false"):
        return text == "true"
    return _num(text, int(default)) != 0


class LightBarState:
    """Steam's current light bar settings, read from the valve-leds files."""

    def __init__(self, root):
        self.root = root
        self.dirs = [os.path.join(root, LED_NAME.format(i)) for i in range(SRC_LEDS)]
        self.stamp = None
        self.enabled = True
        self.effect = "off"
        self.delay = 8
        self.brightness_scale = 0x38
        self.pixels = [(0, 0, 0)] * SRC_LEDS

    def _stamp(self):
        out = []
        for d in self.dirs:
            for fname in ("multi_intensity", "brightness", *SHARED):
                try:
                    st = os.stat(os.path.join(d, fname))
                    out.append((st.st_mtime_ns, st.st_size))
                except OSError:
                    out.append(None)
        return out

    def _newest(self, fname):
        """Shared settings live in every LED folder; Steam may write any one of them."""
        best, best_t = "", -1
        for d in self.dirs:
            p = os.path.join(d, fname)
            try:
                t = os.stat(p).st_mtime_ns
            except OSError:
                continue
            if t > best_t:
                best, best_t = _read(p), t
        return best

    def refresh(self):
        """Re-read the files if anything changed. Returns True when something changed."""
        stamp = self._stamp()
        if stamp == self.stamp:
            return False
        self.stamp = stamp
        self.enabled = _on(self._newest("enabled"))
        effect = self._newest("effect").lower()
        self.effect = effect if effect in EFFECTS else "manual"
        self.delay = max(0, min(20, _num(self._newest("delay"), 8)))
        self.brightness_scale = max(0, min(255, _num(self._newest("brightness_scale"), 0x38)))
        pixels = []
        for d in self.dirs:
            rgb = (_read(os.path.join(d, "multi_intensity")).split() + ["0", "0", "0"])[:3]
            bri = _num(_read(os.path.join(d, "brightness")), 255)
            # Same as the kernel's led_mc_calc_color_components(): intensity * brightness / max
            pixels.append(tuple(max(0, min(255, _num(c))) * max(0, min(255, bri)) // 255
                                for c in rgb))
        self.pixels = pixels
        return True

    def level(self):
        """How bright the bar is, 0-255, 0 if it shows nothing (like the board's is_lit())."""
        if not self.enabled or not (self.effect == "rainbow" or any(map(any, self.pixels))):
            return 0
        return self.brightness_scale

    def settings(self):
        """Every setting as Steam wrote it, for save_settings(). Each LED gets the newest value
        of the shared ones, because Steam may have written only one LED's file."""
        shared = {f: v for f in SHARED if (v := self._newest(f))}
        return [{**shared, **{f: v for f in ("multi_intensity", "brightness")
                              if (v := _read(os.path.join(d, f)))}} for d in self.dirs]

    def describe(self):
        return (f"enabled={int(self.enabled)} effect={self.effect} delay={self.delay} "
                f"brightness_scale={self.brightness_scale} led0={self.pixels[0]}")


# ---------------------------------------------------------------------------------------------
# What goes to the board

def state_line(state):
    """One text line with Steam's settings. The board draws the effect itself and remembers
    it, so the bar comes back straight away the next time the PC powers on."""
    colours = "".join("{:02X}{:02X}{:02X}".format(*p) for p in state.pixels)
    # v= is the bridge version; firmware that doesn't know it ignores it.
    return (f"LB {int(state.enabled)} {state.effect} {state.delay} "
            f"{state.brightness_scale} {colours} v={BRIDGE_VERSION}\n").encode("ascii")


# ---------------------------------------------------------------------------------------------
# Shutdown and sleep. The board sees only the power LED, which on many PCs is dark in both, so
# the bridge says which one is coming: "BYE <reason>" when it is stopped, "SLEEP" before sleep.

def stop_reason(run=subprocess.run):
    """Why the bridge is being stopped: "off" (PC shutting down), "reboot", or "stop" (only the
    bridge, for example an update)."""
    try:
        jobs = run(["systemctl", "list-jobs", "--no-legend", "--plain"], capture_output=True,
                   text=True, timeout=2).stdout.split()
    except (OSError, subprocess.SubprocessError):
        return "stop"
    if "poweroff.target" in jobs or "halt.target" in jobs:
        return "off"
    if any(t in jobs for t in ("reboot.target", "soft-reboot.target", "kexec.target")):
        return "reboot"
    return "stop"


def next_line(line):
    """A state_line() for the board to keep until the PC is next switched on or woken."""
    return b"NEXT" + line[2:]


class SteamFade:
    """Steam fades the bar to nothing on its way to sleep or shutdown, and undoes that some time
    after waking or starting. This remembers the look from before the fade, so the board can show
    it as soon as the bar has power again."""

    def __init__(self):
        self.current = None   # (line, level, since)
        self.steady = None    # (line, level, until): the last lit look that wasn't part of a fade

    def update(self, line, level, now):
        if self.current is not None and self.current[0] == line:
            return
        if self.current is not None:
            old, old_level, since = self.current
            if old_level > 0 and now - since >= STEADY_S:
                self.steady = (old, old_level, now)
        self.current = (line, level, now)

    def before(self, now, within=SLEEP_FADE_S):
        """The look from before the fade, or None if the bar hasn't just been faded."""
        if (self.steady is not None and now - self.steady[2] <= within
                and self.current[1] < self.steady[1]):
            return self.steady[0]
        return None


def time_asleep():
    """Seconds the PC has spent asleep since it booted."""
    return time.clock_gettime(time.CLOCK_BOOTTIME) - time.monotonic()


def write_run_file(hold_ms, path=RUN_FILE):
    try:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path + ".new", "w") as f:
            f.write(f"{os.getpid()} {hold_ms}\n")
        os.replace(path + ".new", path)
    except OSError as e:
        log(f"Couldn't write {path} ({e.strerror}); the board won't be told about sleep")


def going_to_sleep(path=RUN_FILE):
    """Have the running bridge tell the board, then wait while the bar shows its sleep look (the
    board says for how long). systemd waits for this before it puts the PC to sleep."""
    try:
        with open(path) as f:
            pid, hold_ms = (int(v) for v in f.read().split())
        os.kill(pid, signal.SIGUSR1)
    except (OSError, ValueError):
        return  # the bridge isn't running
    time.sleep(max(200, min(MAX_SLEEP_HOLD_MS, hold_ms)) / 1000)


# ---------------------------------------------------------------------------------------------
# Finding and talking to the board

def candidate_ports():
    """ttyUSB/ttyACM ports whose USB chip is one a DevKit V1 uses."""
    ports = []
    for tty in sorted(glob.glob("/sys/class/tty/ttyUSB*") + glob.glob("/sys/class/tty/ttyACM*")):
        dev = os.path.realpath(os.path.join(tty, "device"))
        while dev and dev != "/":
            vid = _read(os.path.join(dev, "idVendor"))
            if vid:
                pid = _read(os.path.join(dev, "idProduct"))
                if (vid.lower(), pid.lower()) in USB_IDS:
                    ports.append("/dev/" + os.path.basename(tty))
                break
            dev = os.path.dirname(dev)
    return ports


def open_port(path):
    """Open a serial port without resetting the ESP32.

    The DevKit resets when DTR/RTS change, so: no hang-up on close (HUPCL off), and DTR and
    RTS are cleared together straight after opening. Linux raises both on the very first
    open; the port is then kept open so that happens at most once per boot.
    """
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    try:
        attrs = termios.tcgetattr(fd)
        iflag, oflag, cflag, lflag, _, _, cc = attrs
        iflag = 0
        oflag = 0
        lflag = 0
        cflag = (cflag & ~(termios.CSIZE | termios.PARENB | termios.CSTOPB | termios.HUPCL
                           | getattr(termios, "CRTSCTS", 0)))
        cflag |= termios.CS8 | termios.CREAD | termios.CLOCAL
        cc[termios.VMIN] = 0
        cc[termios.VTIME] = 0
        # Set another speed first: after a USB reset (PC sleep/wake) the USB-serial chip can be
        # back at its default speed while Linux still thinks it is at 115200, and setting the
        # same speed again would not be passed on to the chip.
        termios.tcsetattr(fd, termios.TCSANOW,
                          [iflag, oflag, cflag, lflag, termios.B9600, termios.B9600, cc])
        termios.tcsetattr(fd, termios.TCSANOW, [iflag, oflag, cflag, lflag, BAUD, BAUD, cc])
        try:
            fcntl.ioctl(fd, termios.TIOCEXCL)  # keep other programs from opening the port
        except OSError:
            pass
        bits = struct.pack("I", termios.TIOCM_DTR | termios.TIOCM_RTS)
        try:
            fcntl.ioctl(fd, termios.TIOCMBIC, bits)
        except OSError:
            pass  # not a real serial port (e.g. a test pty)
    except Exception:
        os.close(fd)
        raise
    return fd


def read_hello(fd, wait_s):
    """Wait for the board's hello line. Returns its LED count, or None."""
    buf = b""
    end = time.monotonic() + wait_s
    while time.monotonic() < end:
        r, _, _ = select.select([fd], [], [], max(0.0, end - time.monotonic()))
        if not r:
            continue
        try:
            chunk = os.read(fd, 256)
        except BlockingIOError:
            continue
        if not chunk:
            continue
        buf = (buf + chunk)[-512:]
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            if HELLO in line:
                leds = DEFAULT_TARGET_LEDS
                for word in line.split():
                    if word.startswith(b"leds="):
                        leds = _num(word[5:].decode(errors="ignore"), DEFAULT_TARGET_LEDS)
                return max(1, min(256, leds))
    return None


def port_settings_ok(fd):
    """Other programs (modem probers and the like) may open the port and change its speed."""
    try:
        attrs = termios.tcgetattr(fd)
    except termios.error:
        return True
    raw = (attrs[0] == 0 and attrs[1] == 0 and attrs[3] == 0)
    return raw and attrs[4] == BAUD and attrs[5] == BAUD and not (attrs[2] & termios.PARENB)


class Board:
    def __init__(self):
        self.fd = None
        self.port = None
        self.leds = DEFAULT_TARGET_LEDS
        self.next_scan = 0.0
        self.hurry_until = 0.0        # look for the board more often until then
        self.rxbuf = b""
        self.ok_count = None          # the board's count of messages it understood
        self.ok_changed = 0.0
        self.last_hello = 0.0         # when we last heard a readable hello line
        self.board_bridge = None      # bridge version the board's firmware was built with
        self.sleep_hold_ms = 0        # how long the board wants for its sleep look

    def connected(self):
        return self.fd is not None

    def find(self):
        if time.monotonic() < self.next_scan:
            return False
        now = time.monotonic()
        self.next_scan = now + (1.0 if now < self.hurry_until else 5.0)
        for port in candidate_ports():
            try:
                fd = open_port(port)
            except OSError as e:
                log(f"{port}: can't open ({e.strerror})")
                continue
            leds = read_hello(fd, HELLO_WAIT_S)
            if leds is None:
                os.close(fd)
                continue
            self.fd, self.port, self.leds = fd, port, leds
            self.rxbuf, self.ok_count, self.ok_changed = b"", None, time.monotonic()
            self.last_hello = self.ok_changed
            self.board_bridge = None
            log(f"Found C0M4T Ignition on {port} ({leds} LEDs, bridge version {BRIDGE_VERSION})")
            return True
        return False

    def drain(self):
        """Read the board's hello lines. Newer firmware reports ok=<n>, the number of our
        messages it understood; if that stops going up, the board can't hear us."""
        try:
            while True:
                chunk = os.read(self.fd, 1024)
                if not chunk:
                    break
                self.rxbuf = (self.rxbuf + chunk)[-1024:]
        except (BlockingIOError, OSError):
            pass
        while b"\n" in self.rxbuf:
            line, self.rxbuf = self.rxbuf.split(b"\n", 1)
            if HELLO not in line:
                continue
            self.last_hello = time.monotonic()
            for word in line.split():
                if word.startswith(b"ok="):
                    count = _num(word[3:].decode(errors="ignore"), -1)
                    if count != self.ok_count:
                        self.ok_count, self.ok_changed = count, time.monotonic()
                elif word.startswith(b"hold="):
                    self.sleep_hold_ms = _num(word[5:].decode(errors="ignore"), 0)
                elif word.startswith(b"bridge="):
                    self.check_version(_num(word[7:].decode(errors="ignore"), 0))

    def check_version(self, latest):
        """Say once (per connection) if this bridge and the board's firmware don't match."""
        if latest == self.board_bridge:
            return
        self.board_bridge = latest
        if latest > BRIDGE_VERSION:
            log(f"This bridge is version {BRIDGE_VERSION}, but the board's firmware expects "
                f"version {latest}. Update it: pull the repo and run sudo ./install.sh in linux/")
        elif latest < BRIDGE_VERSION:
            log(f"This bridge is version {BRIDGE_VERSION}, newer than the board's firmware "
                f"(version {latest}). Update the board's firmware.")
        else:
            log(f"Bridge version {BRIDGE_VERSION} matches the board's firmware")

    def heard(self):
        """Start the deaf() checks afresh, after a time without sending. If the PC slept, its USB
        ports are coming back about now, so find the board again quickly."""
        self.last_hello = self.ok_changed = time.monotonic()
        self.hurry_until, self.next_scan = self.last_hello + 20.0, 0.0

    def reopen(self):
        """After sleep the USB-serial chip is back at its default speed, which Linux doesn't notice,
        so everything sent would be garbled. Opening the port again sets the speed."""
        if self.fd is None:
            return
        port = self.port
        self.close()
        try:
            self.fd = open_port(port)
            self.rxbuf = b""
        except OSError:
            pass  # not back yet, or under another name: find() looks for it

    def deaf(self):
        """Why the link looks broken, or None. The board says hello every 2 s, so silence (or
        only garbage, if the USB-serial chip is at the wrong speed) means we can't hear it, and
        an ok= count that has stopped means it can't hear us."""
        now = time.monotonic()
        if now - self.last_hello > DEAF_S:
            return "has gone quiet or can't be read"
        if self.ok_count is not None and now - self.ok_changed > DEAF_S:
            return "isn't receiving our messages"
        return None

    def send(self, frame):
        try:
            if not port_settings_ok(self.fd):
                log(f"Settings of {self.port} were changed by another program; resetting them")
                self.close()
                self.fd = open_port(self.port)
            view = memoryview(frame)
            end = time.monotonic() + 1.0
            while view:
                _, w, _ = select.select([], [self.fd], [], max(0.0, end - time.monotonic()))
                if not w:
                    raise OSError(errno.ETIMEDOUT, "write timed out")
                view = view[os.write(self.fd, view):]
            self.drain()
            return True
        except OSError as e:
            log(f"Lost the board on {self.port} ({e.strerror or e}); searching again")
            self.close()
            return False

    def close(self):
        if self.fd is not None:
            try:
                os.close(self.fd)
            except OSError:
                pass
        self.fd = None
        self.sleep_hold_ms = 0


def raw_snapshot(root):
    """Every file under the valve-leds folders, with its modification time."""
    out = {}
    for name in sorted(os.listdir(root)):
        if not name.startswith("valve-leds"):
            continue
        d = os.path.join(root, name)
        for fname in sorted(os.listdir(d)):
            p = os.path.join(d, fname)
            try:
                out[p] = os.stat(p).st_mtime_ns
            except OSError:
                pass
    return out


def raw_report(root, before):
    """Print new or rewritten files byte for byte (for working out what Steam writes)."""
    now = raw_snapshot(root)
    for p, t in now.items():
        if before.get(p) != t:
            try:
                with open(p, "rb") as f:
                    data = f.read(200)
            except OSError as e:
                data = repr(e).encode()
            tag = "NEW " if p not in before else ""
            log(time.strftime("%H:%M:%S"), tag + os.path.relpath(p, root), repr(data))
    return now


# ---------------------------------------------------------------------------------------------

def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--watch", action="store_true",
                    help="only set up the light bar files and print what Steam writes")
    ap.add_argument("--raw", action="store_true",
                    help="with --watch: print exactly what Steam writes into each file")
    ap.add_argument("--undo", action="store_true", help="remove the stand-in light bar")
    ap.add_argument("--keep", action="store_true",
                    help="leave the stand-in light bar in place on exit")
    ap.add_argument("--going-to-sleep", action="store_true",
                    help="tell the board that the PC is about to sleep (run by systemd)")
    args = ap.parse_args()

    if args.going_to_sleep:
        going_to_sleep()
        return

    if os.geteuid() != 0:
        sys.exit("Run as root (sudo): it needs to mount the light bar files.")
    if args.undo:
        undo()
        return

    if real_lightbar_present():
        log("A real light bar driver is loaded; using its files as they are")
        root = LEDS_DIR
        ours = False
    else:
        root = build_stage(saved=None if args.watch else load_settings())
        ours = True

    stop = []
    signal.signal(signal.SIGTERM, lambda *_: stop.append(1))
    signal.signal(signal.SIGINT, lambda *_: stop.append(1))
    sleep_asked = []
    signal.signal(signal.SIGUSR1, lambda *_: sleep_asked.append(1))

    state = LightBarState(root)
    board = Board()
    last_line, last_send = None, 0.0
    # Remember the settings for the next start, if this is an installed bridge.
    can_save = ours and not args.watch and os.path.isdir(os.path.dirname(SAVE_FILE))
    saved, unsaved_since = load_settings(), None
    if args.watch:
        log("Watching. Open Steam > Settings and change the light bar; Ctrl+C to stop.")
    raw_seen = raw_snapshot(root) if args.raw else None
    run_file_hold = None
    slept = time_asleep()
    paused = None  # after "SLEEP": (when, time_asleep() then)
    fade = SteamFade()
    held = None    # after waking: (the look from before sleep, Steam's faded one, until)
    try:
        while not stop:
            changed = state.refresh()
            if args.watch:
                if raw_seen is not None:
                    raw_seen = raw_report(root, raw_seen)
                elif changed:
                    log(time.strftime("%H:%M:%S"), state.describe())
                time.sleep(POLL_S)
                continue
            if changed:
                unsaved_since = time.monotonic()
            if (can_save and unsaved_since is not None
                    and time.monotonic() - unsaved_since
                    >= (SAVE_AFTER_S if state.level() else SHUTDOWN_FADE_S)):
                unsaved_since = None
                settings = state.settings()
                if settings != saved:
                    save_settings(settings)
                    saved = settings
            if board.sleep_hold_ms != run_file_hold:
                run_file_hold = board.sleep_hold_ms
                write_run_file(run_file_hold)
            line = state_line(state)
            fade.update(line, state.level(), time.monotonic())
            if sleep_asked:
                sleep_asked.clear()
                before = fade.before(time.monotonic())
                if board.connected() and board.send(b"SLEEP\n"):
                    if before:
                        board.send(next_line(before))
                    log("The PC is going to sleep; told the board")
                    paused = (time.monotonic(), time_asleep())
            if time_asleep() - slept >= 1.0:
                slept = time_asleep()
                log("The PC woke up; reopening the port")
                board.reopen()
                board.heard()
                last_line = None
            if paused:
                # Any settings line would tell the board that the PC is staying awake.
                if (time_asleep() - paused[1] < 1.0
                        and time.monotonic() - paused[0] < SLEEP_WAIT_S):
                    time.sleep(POLL_S)
                    continue
                # Steam's fade may only have finished after "SLEEP". It undoes it when it's ready.
                before = fade.before(paused[0]) or fade.before(time.monotonic())
                if before:
                    held = (before, line, time.monotonic() + WAKE_WAIT_S)
                paused, last_line = None, None
                board.heard()
            if held:
                if line == held[1] and time.monotonic() < held[2]:
                    line = held[0]
                else:
                    held = None
            if not board.connected() and not board.find():
                time.sleep(0.5)
                continue
            now = time.monotonic()
            problem = board.deaf()
            if problem:
                log(f"The board on {board.port} {problem}; reopening the port")
                board.close()
                last_line = None
                continue
            if line != last_line or now - last_send >= KEEPALIVE_S:
                if line != last_line:
                    log(time.strftime("%H:%M:%S"), state.describe())
                if board.send(line):
                    last_line, last_send = line, now
                else:
                    last_line = None
            time.sleep(POLL_S)
    finally:
        if stop and board.connected():
            before = fade.before(time.monotonic(), SHUTDOWN_FADE_S)
            reason = stop_reason()
            if board.send(f"BYE {reason}\n".encode("ascii")):
                if before and reason != "stop":
                    board.send(next_line(before))
                log(f"Told the board: stopping ({reason})")
        board.close()
        if ours and not args.keep:
            undo()


if __name__ == "__main__":
    main()
