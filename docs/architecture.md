# Architecture

How each feature works, the choices made, and the known traps. Pins are in
[hardware.md](hardware.md).

## 1. Knowing the PC's state

The only direct signal is the motherboard **PWR LED** header, read on GPIO34 through opto U3.

| PC state | Typical PWR LED | Notes |
|---|---|---|
| On (S0) | Solid on | |
| Asleep (S3, suspend to RAM) | Blinking, dim (PWM), or off | Set by the motherboard/BIOS. Many boards let you choose. |
| Off (S5) or hibernated (S4) | Off | |

The prototype uses `delayed_off: 3s`, which hides blinking (a slow blink still reads as "on")
and cannot tell "asleep" from "off" on boards whose LED goes dark in sleep.

**Plan for phase 1:** a small state machine in the firmware, published to Home Assistant as a
`text_sensor` ("On", "Sleeping", "Off", "Unknown") plus a simple `binary_sensor` "PC Power".

- Count LED edges. If the LED toggled in the last few seconds it is blinking, so the PC is
  **Sleeping**. Steady on is **On**. Steady off for longer than the blink period is **Off**.
- If a PC dims rather than blinks, the opto sees a PWM signal: same edge counting works, with a
  short filter.
- For boards where the LED is simply off in sleep, add a second signal later: the PC's USB
  serial link (phase 2) can send "going to sleep" / "shutting down" just before it happens
  (systemd sleep hooks), and the firmware remembers which one it heard last.

## 2. Pressing the power button

U2 shorts the motherboard PWR SW pins while GPIO25 is high.

- One ESPHome `script` owns GPIO25 and is the only way to press. Modes: **short press**
  (250 ms; power on, or sleep/wake depending on OS settings) and **long press** (about 6 s;
  hardware force off). The output is `restore_mode: ALWAYS_OFF` and the script always ends by
  releasing it, so a crash or reboot cannot leave the button held.
- Home Assistant gets:
  - `button` **Power** (short press)
  - `button` **Force Off** (long press, in the config section so it is not pressed by accident)
  - `switch` **PC** whose state follows the sensed state: turn on = short press only if Off or
    Sleeping; turn off = short press only if On (the OS then shuts down or sleeps per its settings).
- **Case button and case LED** are wired in hardware (J1 and JP3, see `hardware.md`). The case
  button works even if the ESP32 is off or crashed. The firmware does not touch them.
- If JP1/JP2 are removed ("manual only"), presses from the firmware do nothing. The firmware
  can't detect that, so the HA docs should mention it.

## 3. Waking the PC from a controller

### The idea
A controller that was paired with the PC remembers the PC's Bluetooth address. When it is
switched on, it tries to reconnect to that address. While the PC is off or asleep its Bluetooth
radio is down, so nothing answers. If the ESP32 **takes on the PC's Bluetooth address** while the
PC is off or asleep, the controller's reconnect attempt reaches the ESP32 instead. The ESP32 does
not need to complete pairing: seeing the attempt is enough. It then presses power.

This is called "MAC spoofing" in this project.

### Classic Bluetooth (BR/EDR) controllers
DualSense, DualShock 4, Switch Pro and most 8BitDo controllers in Switch/D-input mode reconnect
by **paging** the host's address.

- The ESP32 sets its Bluetooth address to the PC's address (`esp_iface_mac_addr_set(mac,
  ESP_MAC_BT)` in ESP-IDF 5, or base MAC = PC address minus 2). This must happen **before** the
  Bluetooth controller is initialised, so changing it means a full Bluetooth stop and start.
- It goes connectable but not discoverable (page scan on, inquiry scan off).
- When a controller pages it, the ESP32 sees an incoming connection from the controller's
  address. If that address is on the allowed list (or the list is empty), it fires
  `on_controller_detected`, which presses power. It then rejects or drops the link, so the
  controller keeps trying and connects to the PC once its Bluetooth is up.
- The prototype's `classic_bt_scanner` did this with the `BR_EDR_ONLY` controller mode. Phase 1's
  `controller_wake` component does it in dual mode, alongside BLE.

### BLE controllers
Xbox Series X|S controllers and some newer controllers use **Bluetooth Low Energy**. When
switched on they advertise, and other projects show that **passive BLE scanning** for the
controller's address is enough to detect them, with no spoofing needed. Some BLE devices instead
send *directed* adverts addressed to the host, which only a radio with the host's address
receives: spoofing the address covers those too.

The prototype config ran the ESP32 in `BR_EDR_ONLY` mode, so Xbox controllers could not wake the
PC. Phase 1 runs in dual mode (`BTDM`) and scans BLE as well.

### Rules
- **Spoof only while the PC is Off or Sleeping.** As soon as the PC is On, Bluetooth on the ESP32
  is stopped and the address restored, so the PC's own Bluetooth works normally.
- **Guard time after shutdown/sleep** (default 60 s, configurable): ignore controllers right after
  the PC goes off. Otherwise a controller that is still on, or still reconnecting, turns the PC
  straight back on.
- **Allowed list.** Only controllers on the list wake the PC. Configured in HA as four `text` slots,
  Controller 1 to 4. The PC's address is also a `text` entity. In phase 2 the PC can
  send both automatically over USB (read from `/var/lib/bluetooth/`).
- A `switch` **Wake on Controller** turns the feature on/off. A `text_sensor` shows the last
  controller that woke the PC.

### Implementation and memory
Wi-Fi, the ESPHome API and Bluedroid with Classic **and** BLE would use most of the original
ESP32's RAM. So `controller_wake` (in `firmware/components/`) uses **no Bluetooth host stack**:
it drives the controller directly over HCI (VHCI) in dual mode. It only needs a handful of
commands: page scan on, LE passive scan on, reject connection request. The phase 1 build uses
45% of static RAM.

## 4. Home Assistant integration

The device is a normal ESPHome node: adopt it in the ESPHome Device Builder add-on, then it shows
up in Home Assistant with:

| Entity | Type | Purpose |
|---|---|---|
| PC State | text_sensor | On / Sleeping / Off |
| PC Power | binary_sensor | On or not |
| PC | switch | Turn on / shut down by state |
| Power | button | Short press |
| Force Off | button | Long press (config section) |
| Wake on Controller | switch | Enable controller wake |
| PC Bluetooth Address | text | Address to spoof (config) |
| Controller 1-4 | text | Up to 4 allowed controllers (config) |
| Allow Last Seen Controller | button | Adds the last controller seen to a free slot (config) |
| Wake Guard Time | number | Seconds to ignore controllers after power off (config) |
| Last Wake Controller | text_sensor | Diagnostic |
| Light Bar | light | The ARGB bar, with effects |

## 5. The LED bar (phase 2)

### What Steam does on a real Steam Machine
On Valve's Steam Machine, the front light bar is 17 RGB LEDs behind the embedded controller. The
SteamOS kernel driver `leds-valve` exposes them as Linux multicolour LEDs:
`/sys/class/leds/valve-leds[0..16]/` with `multi_intensity` ("R G B"), `brightness`, and extra
attributes `effect` (off, manual, normal, rainbow, breath, patrol, factory, demo), `enabled`,
`delay`, `breath_offset`, `breath_level`, `patrol_num`, `color_shift`, `brightness_scale`,
`multi_intensity_startup`, `brightness_startup`. Steam writes these. The real driver only loads
on Valve hardware (DMI check), so on a DIY build nothing appears and Steam has nothing to drive.

### Our approach (no OpenRGB)
1. **Shim kernel module** (`linux/`): registers the same `valve-leds[0..16]` LEDs with the same
   attributes, but instead of talking to an embedded controller it keeps the values in memory and
   exposes them to userspace through a character device that can be `poll()`ed for changes.
   Community projects (`steamos-led-wled`, `leds-valve-shim`) show Steam drives such a shim on
   non-Valve PCs.
2. **Bridge service** (Python, stdlib only, systemd): waits for changes, renders the animated
   effects (rainbow, breath, patrol, ...) because the real ones run in the EC firmware, maps
   17 LEDs to the bar's length, and sends frames to the board.
3. **Link to the board** over the DevKit's USB-UART (`/dev/ttyUSB0`), opened with DTR/RTS
   held low. Phase 1 uses UART0 for logs and Improv Wi-Fi setup; the link must share it (for
   example: Improv only until Wi-Fi is set, logger over Wi-Fi only). A small framed binary protocol (start bytes, type, length, payload, CRC) carries LED
   frames and, later, PC events (going to sleep, shutting down) and Bluetooth info.
4. **Firmware**: an addressable light effect "SteamOS" that shows the latest frame from the PC.
   When frames stop it falls back to whatever HA has chosen. The bar is powered from SATA, so
   it is dark whenever the PC is off, whatever the firmware does.

### The prototype's approach
The prototype has a `steam_bar_composer` component driven by a Home Assistant action
(`composer_command`) over Wi-Fi, with commands like `SEQ PLAY` and `OFF`. That works without any
PC software but depends on Wi-Fi and Home Assistant being up, and SteamOS does not know about it.
Phase 2 keeps the composer's rendering ideas but feeds it from the PC over USB.

### Open points for phase 2
- Confirm whether Steam shows the light bar settings on non-Valve hardware with only the shim, or
  whether it also checks DMI vendor/product.
- How many LEDs the real bar has on this build (prototype: 24).
- SteamOS updates replace the root filesystem: the module is built with DKMS and the installer
  can be re-run after an update.
