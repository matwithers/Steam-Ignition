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

A small state machine in the firmware publishes this to Home Assistant as a `text_sensor` **PC State**
("On", "Sleeping", "Off") plus a simple `binary_sensor` **PC Power**.

- Count LED edges. If the LED keeps toggling for about 8 seconds it is blinking, so the PC is
  **Sleeping** (a restart can flicker it too). Steady on is **On**. Steady off for longer than the blink period is **Off**.
- If a PC dims rather than blinks, the opto sees a PWM signal: same edge counting works, with a
  short filter.
- For boards where the LED is simply off in sleep, the light bar bridge on the PC gives a second
  signal (**PC Sleep Detection** "Inferred", the default):
  - At shutdown systemd stops the bridge, which sends `BYE off` (`BYE reboot` for a restart,
    `BYE stop` when only the bridge is stopped). Before sleep, `c0m4t-lightbar-sleep.service`
    (ordered before `sleep.target`) has it send `SLEEP`. Any later settings line cancels both.
  - The LED goes dark: after a goodbye the PC is **Off**. Without one the bridge was only frozen, so
    it is **Sleeping**. If the bridge hasn't been heard from since power-on, or **PC Force Off** was
    pressed, it is **Off**.
  - A crash, a mains cut or holding the case button leaves no goodbye, so it reads as Sleeping.
  - This is what the test PC uses: its AMI BIOS has no option for the power LED in sleep, and the LED
    goes dark.
  - Without the bridge, or with one older than v4, it works like "Power LED": dark is always Off.

**Hooks.** Each change of state fires **PC Event** (`power_on`, `power_off`, `sleep`, `wake`), once
the power LED confirms it, so restarting the bridge or the PC fires nothing. The first state after
the board itself starts fires nothing either. For the light bar looks see section 5.

## 2. Pressing the power button

U2 shorts the motherboard PWR SW pins while GPIO25 is high.

- One ESPHome `script` owns GPIO25 and is the only way to press. Modes: **short press**
  (250 ms; power on, or sleep/wake depending on OS settings) and **long press** (about 6 s;
  hardware force off). The output is `restore_mode: ALWAYS_OFF` and the script always ends by
  releasing it, so a crash or reboot cannot leave the button held.
- Home Assistant gets:
  - `button` **Power** (short press)
  - `button` **PC Force Off** (long press, in the config section so it is not pressed by accident)
  - `switch` **PC** whose state follows the sensed state: turn on = short press only if Off or
    Sleeping; turn off = short press only if On (the OS then shuts down or sleeps per its settings).
- **Case button and case LED** are wired in hardware (J1 and JP3, see `hardware.md`). The case
  button works even if the ESP32 is off or crashed. The firmware does not touch them.
- If JP1/JP2 are removed ("manual only"), presses from the firmware do nothing. The firmware
  can't detect that.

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
- The `controller_wake` component does this in dual mode, alongside BLE.

### BLE controllers
Xbox Series X|S controllers and some newer controllers use **Bluetooth Low Energy**. When
switched on they advertise, and other projects show that **passive BLE scanning** for the
controller's address is enough to detect them, with no spoofing needed. Some BLE devices instead
send *directed* adverts addressed to the host, which only a radio with the host's address
receives: spoofing the address covers those too.

The ESP32 runs in dual mode (`BTDM`) and scans BLE as well, unless **Controller Wake BLE** is off.
BLE wake hasn't been tested with a real controller yet.

### Rules
- **Spoof only while the PC is Off or Sleeping.** As soon as the PC is On, Bluetooth on the ESP32
  is stopped and the address restored, so the PC's own Bluetooth works normally.
- **Guard time after shutdown/sleep** (default 60 s, configurable): ignore controllers right after
  the PC goes off. Otherwise a controller that is still on, or still reconnecting, turns the PC
  straight back on.
- **Allowed list.** Only controllers on the list wake the PC. Configured in HA as four `text` slots,
  Controller 1 to 4. The PC's address is also a `text` entity. The PC could
  send both over USB (read from `/var/lib/bluetooth/`); that isn't built.
- A `switch` **Controller Wake** turns the feature on/off. A `text_sensor` shows the last
  controller that woke the PC.

### Implementation and memory
Wi-Fi, the ESPHome API and Bluedroid with Classic **and** BLE would use most of the original
ESP32's RAM. So `controller_wake` (in `firmware/components/`) uses **no Bluetooth host stack**:
it drives the controller directly over HCI (VHCI) in dual mode. It only needs a handful of
commands: page scan on, LE passive scan on, reject connection request.

## 4. Home Assistant integration

The device is a normal ESPHome node. Home Assistant discovers it once it is on Wi-Fi; the Device
Builder is optional. Settings are grouped into HA child devices: Controller, Light Bar and Night Mode
each have a page under the board's own. ESPHome can't hide entities at run time, or put controls side by
side, so the everyday light bar controls are also on a dashboard card, `home-assistant/light-bar-card.yaml`.

ESPHome saves a setting under a hash of its entity's name and page. The settings renamed or moved to a page in
December 2026 are copied from their old places at boot, before they load (`on_boot`, priority 1100).

The entities:

| Entity | Type | Purpose |
|---|---|---|
| PC State | text_sensor | On / Sleeping / Off |
| PC Power | binary_sensor | On or not |
| PC | switch | Turn on / shut down by state |
| Power Button | button | Short press |
| PC Force Off | button | Long press (config section) |
| PC Event | event | power_on / power_off / sleep / wake, for automations |
| PC Sleep Detection | select | Inferred / Power LED: what a dark power LED means (config) |
| Light Bar at Power On, Power Off, Sleep, Wake | light | Optional look for each; off = none (config) |
| Controller Wake | switch | Enable controller wake |
| Controller Wake BLE | switch | Also scan BLE; off = Classic only (config) |
| PC Bluetooth Address | text | Address to spoof (config) |
| Controller 1-4 | text | Up to 4 allowed controllers (config) |
| Controller Allow Last Seen | button | Adds the last controller seen to a free slot (config) |
| Controller Wake Guard Time | number | Seconds to ignore controllers after power off (config) |
| Light Bar LEDs | number | LEDs on the bar, 1 to 120 (config). The strip is built for 120; only the first N are sent |
| Night Mode | select | Off / Scheduled / Sunset to Sunrise (HA's `sun.sun`) / On: dims the bar whoever controls it |
| Night Mode Start, End | datetime (time) | Schedule, in HA's time zone (config) |
| Night Mode Brightness | number | Bar brightness at night, 0 to 100 % of normal; 0 = off (config) |
| Night Mode Active | binary_sensor | Whether the bar is dimmed now |
| Light Bar Bridge Update | binary_sensor (update) | The PC's light bar bridge is older than this firmware's |
| Light Bar Bridge | text_sensor | Bridge version on the PC compared with the firmware's (diagnostic) |
| Light Bar Speed | number | Speed of the effects run from HA, 1 to 100 % |
| Light Bar Brightness | number | The light's own brightness as a slider; the two stay in step |
| Light Bar Use Bridge | switch | Off for a PC without the bridge: HA control, and nothing reports it missing (config) |
| Light Bar Status Animations | switch | Waking, refused and failed boot animations on the bar (config) |
| USB Link | text_sensor | Light bar link in words; counts go to the logs, because HA's Activity lists every change of a text sensor (diagnostic) |
| Debug Logging | switch | VERBOSE logs for controller wake, light bar link, PC state (diagnostic) |
| SteamOS Light Bar | text_sensor | What SteamOS last asked for (diagnostic) |
| Setup Status | text_sensor | What still needs setting up, or Ready |
| Allowed Controllers, Last Bluetooth Device Seen, Controller Wake Status, Power LED | sensors | For troubleshooting (diagnostic) |
| Firmware | update | New releases (ready-made firmware only) |
| Last Wake Controller | text_sensor | Diagnostic |
| Light Bar | light | The ARGB bar, with effects. Under SteamOS control it mirrors Steam's on/off, colour and brightness |

## 5. The LED bar

### What Steam does on a real Steam Machine
On Valve's Steam Machine, the front light bar is 17 RGB LEDs behind the embedded controller. The
SteamOS kernel driver `leds-valve` exposes them as Linux multicolour LEDs:
`/sys/class/leds/valve-leds[0..16]/` with `multi_intensity` ("R G B"), `brightness`, and extra
attributes `effect` (off, manual, normal, rainbow, breath, patrol, factory, demo), `enabled`,
`delay`, `breath_offset`, `breath_level`, `patrol_num`, `color_shift`, `brightness_scale`,
`multi_intensity_startup`, `brightness_startup`. Steam writes these. The real driver only loads
on Valve hardware (DMI check), so on a DIY build nothing appears and Steam has nothing to drive.

### Our approach (no OpenRGB, no kernel module)
Rebuilding a kernel module (`leds-valve-shim`) after every SteamOS kernel update was the pain
with earlier setups, so this stays entirely in user space:

1. **Stand-in light bar files.** Steam runs as the desktop user and just writes text files in
   `/sys/class/leds/valve-leds*/` (Bazzite only makes them writable with a udev rule). The bridge
   builds a tmpfs copy of `/sys/class/leds` (real LEDs as links, plus `valve-leds[0..16]` as
   ordinary 0666 files with the driver's names and starting values) and bind-mounts it over
   `/sys/class/leds` before the desktop starts. Steam is happy with plain files: it drives them in Big Picture with no
   kernel module loaded, and the install was still in place after a SteamOS update (to 3.9.10).
2. **Bridge service** (`linux/c0m4t-lightbar.py`, Python stdlib only, systemd, installed in
   `/var/lib` and `/etc`, which SteamOS updates keep): polls the files about 30 times a second and
   sends Steam's settings to the board when they change (and every 2 s).
3. **Link to the board** over the DevKit's USB-UART (UART0, `/dev/ttyUSB*`). The bridge finds the
   board itself: CP2102/CH340 USB IDs plus the hello line `C0M4T Ignition leds=<n>` that the
   board sends every 2 s. The port is opened with `HUPCL` off and DTR/RTS cleared and kept open.
   UART0 is used only for this link: the logger is off on UART0 (logs over Wi-Fi) and Improv
   serial is gone (new boards get Wi-Fi from the setup hotspot). Protocol, one text line:
   `LB <enabled> <effect> <delay> <brightness_scale> <17 x RRGGBB>`.
4. **Firmware** (`lightbar_link` component): draws Steam's effects itself (off/manual/normal =
   Steam's colours, rainbow, breath, patrol, factory, demo, following steamos-led-wled's
   renderer), stretched from 17 LEDs to the bar. It keeps the last settings and saves them to
   flash once they have been unchanged for 30 s, so the bar comes back as it was the moment the
   PC powers on, before SteamOS has loaded. The "SteamOS" light effect is switched on whenever the
   PC turns on and **Light Bar Control** is "SteamOS"; set it to "Home Assistant" to drive the bar
   from HA instead.
5. **Mirror in HA:** under SteamOS control, each change from Steam (and each power-on) is copied
   into the **Light Bar** light entity: off when Steam switches the bar off, Steam's brightness as
   the light's brightness, and one colour that stands for the bar (the colour Steam's effects are
   built from, or the average of the lit LEDs for per-LED colours; rainbow keeps the last colour).
   `render()` leaves Steam's brightness out and lets the light apply it: ESPHome scales by
   brightness before gamma correction, so the LEDs look exactly as before.
6. **Night mode:** applied below the light entity, as the strip's colour correction (its maximum
   brightness, the same knob as `color_correct`), so it dims whatever is drawn (Steam's effect,
   HA colours, any effect) and nothing Steam sends can undo it. The light entity's brightness
   is untouched, so the mirror in HA still shows Steam's brightness. The clock comes from HA
   (`time: homeassistant`), and for "Sunset to Sunrise" the board reads HA's `sun.sun` (so HA's
   home location, nothing stored on the board); a 15 s check and every settings change decide whether it is on, and
   the change fades over 2 s.

7. **Status animations** (`bar_status` component): drawn straight to the strip, over the light. While
   one runs, the component holds back the light's `loop()` and writes raw frames itself, so the
   light entity, the mirror in HA and Steam's updates are untouched and show again when it ends.
   `status_logic.h` decides what to show and has no ESPHome in it, so it can be tested on a PC.
   The bar's SATA power sets what is possible: nothing shows while the PC is off, so a refused
   controller is remembered and shown at the next power-on, and a PC that gets no power at all
   can't be shown as failed. "Failed" means no message from the bridge 3 minutes after power-on,
   on a PC that has run the bridge and with **Light Bar Use Bridge** on.

   **Looks** for power on, power off, sleep and wake are drawn the same way. Each is a light
   entity with no output (`bar_status/light.py`), so HA offers its usual colour, brightness and
   effect controls; on = use the look. The power-on and wake looks replace the blue pulse and end
   when the bridge is heard from (at least 4 s, or 30 s without a bridge), or when the bar is
   changed in HA under HA control. They show even if
   the bar is switched off, because Steam fades it to 0 on its way to sleep (the bridge keeps the
   look from before that fade for the next start). So that the bar doesn't go dark before the look,
   `fade_hold.h` recognises the fade (to 0 within 0.45 s, in several steps) and holds it back until the
   bridge says what is coming, for 5 s at most. Only while a sleep or power-off look is on. The power-off and sleep looks have to show *before*
   the bar loses power, so they start on the bridge's `BYE off` and `SLEEP`. Suspend is quick, so the board asks
   for 2 s (`hold=` in its hello, 0 with no sleep look) and the sleep service waits that long.

8. **Effects from HA** (`bar_effects` component): one addressable_lambda effect each, drawn by
   `effects.h`, which has no ESPHome in it, so it can be tested and previewed on a PC. An LED's
   colour is a function of the effect's time and its place on the bar, so effects fit any LED
   count. The time runs at **Light Bar Speed**, so changing the speed doesn't make them jump. They
   are separate from the Steam renderer in `lightbar_link`, which follows Steam's own timings.
   When Light Bar Control changes to "Home Assistant", the "SteamOS" effect is swapped for the
   nearest of these (it would otherwise go on following Steam).

### The prototype's approach
The prototype had a `steam_bar_composer` component driven by a Home Assistant action
(`composer_command`) over Wi-Fi, with commands like `SEQ PLAY` and `OFF`. That needed Wi-Fi and Home
Assistant to be up, and SteamOS didn't know about it, so it was replaced by the USB link above.
