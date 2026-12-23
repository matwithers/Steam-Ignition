# Firmware (ESPHome)

ESPHome configuration and external components for the C0M4T Ignition board (ESP32 DevKit V1).
Needs **ESPHome 2026.12 or newer**.

| File | What |
|---|---|
| `c0m4t-ignition.yaml` | The firmware's core config |
| `c0m4t-ignition.factory.yaml` | What releases are built from (core + Wi-Fi setup + updates) |
| `c0m4t-ignition.adopt.yaml` | What the Device Builder uses after "Take Control" |
| `components/bar_effects/` | External component: the light bar effects run from HA |
| `components/bar_status/` | External component: status animations and the power and sleep looks on the light bar |
| `components/controller_wake/` | External component: wakes the PC when a paired controller is switched on |
| `components/lightbar_link/` | External component: the USB link from the PC's light bar bridge, and Steam's effects |
| `../home-assistant/light-bar-card.yaml` | A dashboard card for the light bar, see [Dashboard card](#dashboard-card) |
| `../home-assistant/settings-dashboard.yaml` | Optional dashboard with the settings in groups, see [Settings dashboard](#settings-dashboard) |
| `reference/steam-machine-control.yaml` | First prototype config, kept unchanged for reference |

## What you get in Home Assistant

The board has its own page in Home Assistant, for the PC and general settings, and three more pages
under it (**Child devices**): **Controller** (who can wake the PC, and when), **Light Bar** and
**Night Mode**. On those, names are short: **Light Bar Speed** in this guide is **Speed** on the Light
Bar page. Entity ids have both, such as `number.…_light_bar_speed`. For everyday use, the [dashboard card](#dashboard-card) has the light bar
controls in one place, and there is a [settings dashboard](#settings-dashboard) with proper groups. Both are
optional.

| Entity | Type | What |
|---|---|---|
| PC State | text sensor | On / Sleeping / Off. Sleeping needs the light bar bridge on the PC, or a power LED that blinks in sleep: see PC Sleep Detection |
| PC Power | binary sensor | On or not |
| PC Event | event | Fires `power_on`, `power_off`, `sleep` or `wake`, for automations. See [Power and sleep hooks](#power-and-sleep-hooks) |
| PC | switch | Turn on: presses power if the PC is off or asleep. Turn off: presses power once if it is on (the OS decides shut down or sleep). |
| Power Button | button | Short press (250 ms). If presses do nothing, check that jumpers JP1 and JP2 are fitted on the board |
| Light Bar | light | The ARGB bar, with effects. Only lights while the PC is on (it runs from SATA power). Effect **SteamOS** shows what Steam set (needs `linux/` on the PC); the entity then shows it too, see [The light bar in automations](#the-light-bar-in-automations). |
| Light Bar Control | select (config) | **SteamOS**: the bar follows Steam whenever the PC is on, starting from the last settings it remembers. You can still change it from HA, but the next change in Steam takes it back. **Home Assistant**: the bar is HA's, whatever Steam sends. It carries on with the nearest effect to Steam's until you change it. See [Effects from Home Assistant](#effects-from-home-assistant) |
| Light Bar Speed | number | Speed of the effects run from HA, 1 to 100 % (default 50 %). Every 25 % doubles or halves it. The SteamOS effect keeps the speed set in Steam |
| Light Bar Brightness | number | The **Light Bar** light's brightness, 1 to 100 %, as a slider next to the speed. The two stay in step. Moving it while the bar is off sets the brightness for next time. Under SteamOS control it shows Steam's brightness, and the next change in Steam takes it back |
| Light Bar Use Bridge | switch (config) | On by default. Switch it off if the PC doesn't run the light bar bridge (`linux/`): Light Bar Control changes to Home Assistant, there's no red failed boot pulse, and the bridge and USB Link sensors say "Not used". Choosing SteamOS in Light Bar Control switches it back on |
| Night Mode | select | Dims the light bar (or switches it off) whoever controls it, Steam included. **Off**, **Scheduled** (between Night Mode Start and End), **Sunset to Sunrise** (HA's sun) or **On** (for your own HA automations). See [Night mode](#night-mode) |
| Night Mode Active | binary sensor | On while night mode is dimming the bar |
| Night Mode Start, Night Mode End | time (config) | When scheduled night mode starts and ends (default 22:00 to 07:00), in Home Assistant's time zone. Start after End means overnight; the same time means never |
| Night Mode Brightness | number (config) | How bright the bar is at night, as a share of its normal brightness (default 30 %). 0 % switches it off |
| SteamOS Light Bar | diagnostic | What SteamOS last asked for, and whether the PC is still sending |
| Light Bar Bridge Update | binary sensor (update) | On when the light bar bridge on the PC (`linux/`) is older than the one this firmware goes with. See [Updates](#updates) |
| Light Bar Bridge | diagnostic | The bridge's version on the PC: Up to date (v2), Out of date (v1, latest v2), Newer than the firmware, or Not heard from yet |
| USB Link | diagnostic | The light bar link from the PC: Working, Garbled data from the PC, or Nothing from the PC. Keeps its last answer while the PC is off or booting, and waits 90 s before saying the link is gone. Byte and message counts are in the logs |
| Firmware | update | New releases, one click to install |
| Setup Status | text sensor | What still needs setting up, or Ready |
| Controller Wake | switch (config) | Turn controller wake on or off |
| Controller Wake BLE | switch (config) | Also listen for BLE controllers (Xbox Series and similar). On by default. If all your controllers are Classic Bluetooth (DualSense, 8BitDo, Switch Pro), you can switch it off so the radio only listens for Classic |
| PC Bluetooth Address | text (config) | The PC's Bluetooth address, which the board takes on while the PC is off or asleep |
| Controller 1 to 4 | text (config) | Up to 4 controllers allowed to wake the PC, one address per box. All empty = any controller paired with the PC |
| Controller Allow Last Seen | button (config) | Puts the last controller that called the PC into the first empty slot |
| Controller Clear All | button (config) | Empties all 4 slots |
| Controller Wake Guard Time | number (config) | Seconds to ignore controllers after the PC turns off (default 60) |
| Light Bar LEDs | number (config) | How many LEDs the light bar has (default 28, up to 120). Steam's 17 zones and the HA effects stretch across them. Takes effect straight away and is kept across restarts |
| Light Bar at Power On, Power Off, Sleep, Wake | lights (config) | An optional look for the bar at each of these moments. On = show it, off (the default) = no look. See [Power and sleep hooks](#power-and-sleep-hooks) |
| PC Sleep Detection | select (config) | How sleep is told from off when the power LED goes dark. **Inferred** (default): from what the light bar bridge last said. **Power LED**: dark is always off. A blinking LED means asleep in both |
| Light Bar Status Animations | switch (config) | The waking, refused and failed boot animations on the light bar. On by default. See [Status animations](#status-animations) |
| PC Force Off | button (config) | 6 second press, hardware force off |
| Debug Logging | switch (diagnostic) | More detail in the logs for controller wake, the light bar link and PC state. Off by default, kept across restarts. See [Debug logging](#debug-logging) |
| Allowed Controllers | diagnostic | The list as the board understood it, and a warning if an address was mistyped |
| Power LED, Last Wake Controller, Last Bluetooth Device Seen, Controller Wake Status | diagnostic | For troubleshooting |

### More than one board

Every board runs the same firmware and gets its own name, page and settings, so they don't mix. Add
them one at a time, because the setup hotspot has the same name on each:

1. Follow [Install](#install-no-yaml-no-device-builder) for one board, up to and including adding it in
   Home Assistant. Give it a name and area there, such as "Lounge Steam Machine", so you can tell them apart.
2. Then power up the next one.

In the Device Builder, use **Take Control** on each board. Don't copy one board's file for another: they
would end up with the same name.

The [dashboards](#optional-dashboards) are for one board each. For another board, paste the file
again and replace `c0m4t_ignition` with what that board's entity ids start with. The rest of each id is
the same on every board.

### Renamed settings

In December 2026, after release 26.12.1, these were renamed so that related settings sit together.
Their saved values carry over. Home Assistant sees each one as a new entity, so **change the entity
id in any automation, script or dashboard that uses an old one**.

| Old name | New name | New entity id |
|---|---|---|
| Allow Last Seen Controller | Controller Allow Last Seen | `button.…_controller_allow_last_seen` |
| Clear Controllers | Controller Clear All | `button.…_controller_clear_all` |
| Wake on Controller | Controller Wake | `switch.…_controller_wake` |
| Wake on BLE Controllers | Controller Wake BLE | `switch.…_controller_wake_ble` |
| Wake Guard Time | Controller Wake Guard Time | `number.…_controller_wake_guard_time` |
| Status Animations | Light Bar Status Animations | `switch.…_light_bar_status_animations` |
| Use Light Bar Bridge | Light Bar Use Bridge | `switch.…_light_bar_use_bridge` |
| Force Off | PC Force Off | `button.…_pc_force_off` |
| Sleep Detection | PC Sleep Detection | `select.…_pc_sleep_detection` |

**Debug Logging** kept its name and moved to Diagnostic. Home Assistant moves it the next time it
restarts or the device is reloaded.

### Optional: dashboards

The board works without these: every setting is on its device page as soon as you add it. They only show
the same settings in a nicer layout, using HA's built-in cards, so there is nothing else to install and
you can delete them at any time.

#### Settings dashboard

[`home-assistant/settings-dashboard.yaml`](../home-assistant/settings-dashboard.yaml) shows the
Configuration settings in groups. Force off and Clear all ask before they do anything, and the night
times only show when Night Mode is Scheduled.

![The settings dashboard](../docs/img/settings-dashboard.png)

1. Go to **Settings > Dashboards > Add dashboard > New dashboard from scratch**. Call it "Steam
   Machine" and press **Create**.
2. Open it from the sidebar. Press the pencil, then **⋮ > Raw configuration editor**.
3. Replace everything there with the contents of the file, then press **Save** and close the editor.

Use a new dashboard, because this replaces everything on the one you paste it into. If rows say
"Entity not found", see step 3 under the card below.

#### Dashboard card

[`home-assistant/light-bar-card.yaml`](../home-assistant/light-bar-card.yaml) puts the light bar's
colour, brightness, effect and speed on one card, with Light Bar Control and Night Mode below. (HA's
own light window can't show the speed.) The night brightness only shows while Night Mode isn't Off,
and the start and end times only when it is Scheduled. It uses HA's built-in cards, so there is
nothing else to install. Tested with Home Assistant 2026.12.

![The light bar card](../docs/img/light-bar-card.png)

1. Open a dashboard and choose **Edit dashboard** (the pencil), then **Add card**.
2. Pick **Manual** and paste in the whole file.
3. If your entity ids don't start with `c0m4t_ignition` (they follow the device's name), replace
   `c0m4t_ignition` everywhere in it. To see yours, open **Light Bar** and its settings (the cog).
4. **Save**.

### Effects from Home Assistant

Set **Light Bar Control** to "Home Assistant" and the bar is HA's, with or without the light bar
bridge on the PC. Pick the effect, colour and brightness on the **Light Bar** light, and the speed
with **Light Bar Speed**. Brightness is also on the device page as **Light Bar Brightness**, next to
the speed. If the PC doesn't have the bridge at all, switch **Light Bar Use Bridge**
off instead; that changes Light Bar Control too.

![The effects, with a blue light colour](../docs/img/effects.webp)

| Effect | Looks like | Colour |
|---|---|---|
| None | One plain colour | The light's |
| Breathe | Fades up and down | The light's |
| Rainbow | The colour wheel sliding along the bar | Its own |
| Patrol | A light going back and forth | The light's |
| Color Wipe | Fills from one end, then empties the same way | The light's |
| Twinkle | LEDs glinting over a low glow | The light's |
| Comet | A bright head with a long tail | The light's |
| Heartbeat | Two beats and a rest, spreading from the middle | The light's |
| Reactor | Rings of energy running out from a hot core | The light's |
| Lava Lamp | Slow blobs that merge and part | The light's, and its neighbour on the colour wheel |
| Ember | Glowing coals | Its own |
| Aurora | Curtains of green, teal and violet | Its own |
| Ocean | Deep blue swell with pale crests | Its own |
| Synthwave | Pink, purple and cyan, with a bright beat running through | Its own |
| SteamOS | What Steam set. Picking it hands the bar back to Steam, the same as **Light Bar Control** "SteamOS" | Steam's |

Breathe, Rainbow and Patrol are the kinds of effect Steam has, but drawn separately, so they
don't move at exactly the same speed as Steam's.

### The light bar in automations

With **Light Bar Control** on "SteamOS", the **Light Bar** entity mirrors what Steam set, so you can
use it in automations like any other light:

- **On/off:** off when Steam switches the bar off (or sets it to black), on when it is lit.
- **Colour:** one colour that stands for the bar. For a single colour (or breath, patrol and so
  on) that is Steam's colour; if Steam sets different colours along the bar, their average.
  Rainbow has no one colour, so the entity shows the last one Steam set.
- **Brightness:** Steam's brightness setting.
- **Effect:** "SteamOS".

It updates whenever Steam changes something and when the PC turns on. While the PC is off the bar
is dark (no SATA power) but the entity keeps its last look; check **PC Power** if that matters.
Changing the light in HA still works, until the next change in Steam takes it back.

### Night mode

**Night Mode** dims the light bar, or darkens it at **Night Mode Brightness** 0 %, without taking
it away from Steam or HA: the bar keeps showing the same colours and effects, just dimmer, and
goes back to normal when night mode ends. Changes fade over 2 seconds.

- **Scheduled** follows **Night Mode Start** and **End**. The board gets the time from Home
  Assistant, so it uses HA's time zone. Until the board has the time (just after it starts, before
  HA connects), night mode stays as it was.
- **Sunset to Sunrise** follows Home Assistant's sun (`sun.sun`, from the home location set in
  HA), the same one HA automations use. Nothing to set on the board. Night Mode Start and End are
  not used.
- **On** and **Off** are for doing it yourself, for example an automation that sets **On** when
  the room lights go out or when everyone is in bed.

The **Light Bar** entity keeps showing the brightness that was asked for (Steam's, under SteamOS
control), not the dimmed one, so automations that follow the bar are not thrown off at night.
**Night Mode Active** says whether the bar is dimmed right now.

Example: room lights follow the bar (replace the two entity ids with yours).

```yaml
automation:
  - alias: Room lights follow the Steam Machine
    triggers:
      - trigger: state
        entity_id: light.c0m4t_ignition_light_bar
        attribute: rgb_color
    conditions:
      - condition: state
        entity_id: light.c0m4t_ignition_light_bar
        state: "on"
    actions:
      - action: light.turn_on
        target:
          entity_id: light.living_room
        data:
          rgb_color: "{{ state_attr('light.c0m4t_ignition_light_bar', 'rgb_color') }}"
```

### Power and sleep hooks

**PC Event** fires when the PC powers on, powers off, goes to sleep or wakes. It waits for the power
LED, so it never fires for something that didn't happen. When the bridge has said what is coming, the
event follows the LED within a second. Without that (no bridge, or a crash) it takes about 4 seconds,
or 8 on a board whose LED blinks in sleep. Restarting the PC fires nothing, because the LED stays on.

```yaml
automation:
  - alias: TV off when the Steam Machine sleeps or shuts down
    triggers:
      - trigger: state
        entity_id: event.c0m4t_ignition_pc_event
        not_from: unavailable
    conditions:
      - condition: state
        entity_id: event.c0m4t_ignition_pc_event
        attribute: event_type
        state: [sleep, power_off]
    actions:
      - action: media_player.turn_off
        target:
          entity_id: media_player.living_room_tv
```

Each moment can also have a light bar look. Switch on **Light Bar at Power On**, **Power Off**,
**Sleep** or **Wake** in the Configuration section and pick its colour, brightness and effect. The
effects run at **Light Bar Speed**.

| Look | Shows |
|---|---|
| Power On, Wake | From when the bar gets power until the light bar bridge on the PC starts, for at least 4 seconds. 30 seconds if the PC doesn't have the bridge. Shown instead of the blue pulse. With Light Bar Control on "Home Assistant", changing the bar ends it |
| Power Off | From when the PC starts to shut down until it is off. Not for a restart |
| Sleep | For 2 seconds before the PC sleeps. The PC waits for it, so sleep takes 2 seconds longer |

> All four events work on a real PC, and so does the light bar at each of them. The looks are off by
> default, and PC Event doesn't depend on them.

- Power Off and Sleep looks need the light bar bridge (v7 or newer), as the bar loses power once the
  PC is off or asleep.
- Night mode dims the looks. They show even if the bar is switched off, because Steam switches it off
  on its way to sleep. With a Sleep or Power Off look on, the bar holds its colour through that fade and
  goes straight to the look. Turning the brightness down in Steam then shows half a second later.

**PC Sleep Detection** "Inferred" also needs bridge v4. The bridge says goodbye at shutdown but is only
frozen in sleep, so a dark LED without a goodbye means asleep. A crash, a mains cut or holding the
case's power button leaves no goodbye either, so those show as Sleeping until the PC is next
switched on. If your power LED blinks in sleep, "Power LED" gets those right too.

### Status animations

Short animations over whatever the bar is showing, from Steam or HA:

| Animation | When |
|---|---|
| **Blue pulse** | An allowed controller is waking the PC. Until the light bar bridge on the PC starts (30 s if this PC has never run it) |
| **Three amber flashes** | A controller that isn't in the Controller slots tried to wake the PC. The bar has no power while the PC is off, so they show when the PC is switched on within 2 minutes |
| **Red pulse** | The PC has been on for 3 minutes and its light bar bridge hasn't been heard from, so it probably hasn't booted. Until the bridge starts or the PC goes off |

- A look for power on or wake replaces the blue pulse.
- They use the bar's brightness, but at least 60 %, dimmed by night mode. If the bar is switched
  off, or **Night Mode Brightness** is 0 %, they don't show.
- The **Light Bar** entity doesn't change, so automations that follow the bar aren't affected.
- The red pulse only works on a PC that has run the bridge, and only from power-on: a restart that
  hangs isn't noticed, as the power LED stays on. A PC that gets no power at all can't show it either,
  because the bar is dark then too.
- It can't tell a failed boot from anything else that doesn't run the bridge, such as Windows, the
  BIOS setup screen, or an uninstalled bridge. If the PC no longer runs the bridge, switch
  **Light Bar Use Bridge** off: the red pulse stops and the other animations stay.

## Install (no YAML, no Device Builder)

1. **Install the firmware from the web page** (Chrome or Edge):
   <https://matwithers.github.io/Steam-Ignition/>. Plug the DevKit's USB into the computer and
   press **Install**.
   Then set Wi-Fi: join the **C0M4T Ignition Setup** hotspot from a phone within 30 minutes of
   the board powering up and pick your network there. (There's no Wi-Fi setup over USB: the USB
   port carries the SteamOS light bar.)
2. **Add it in Home Assistant.** It appears by itself under **Settings > Devices & services >
   Discovered** as **C0M4T Ignition XXXXXX**. Click **Add**, give it a name (for example
   "Lounge Steam Machine") and pick its area. HA also gives the board its own encryption key here.
3. **Finish on the device page.** **Setup Status** says what's missing. Fill in
   **PC Bluetooth Address** (see below) and it changes to **Ready**.

Every board runs the same firmware and names itself `c0m4t-ignition-XXXXXX` from its MAC, so
you can have as many as you like in one house.

### Using the ESPHome Device Builder instead (optional)
If you'd rather manage the board in the Device Builder, the usual way with Wi-Fi from your
secrets file, once it's on your network:
1. Open the ESPHome Device Builder. The board shows as **Discovered**. Click **Take Control**.
2. The Device Builder writes a short file for it: the board's name, `wifi: ssid: !secret wifi_ssid`
   / `password: !secret wifi_password`, a new API key, and a link to this project on GitHub.
   You don't need to copy any files.
3. Install it once (over Wi-Fi). After that, the board is updated from the Device Builder, and
   Home Assistant may ask for the new API key, which is in that file.

### Updates
Each board checks GitHub every 6 hours. When there's a new release, Home Assistant shows a
**Firmware** update for the device (and in **Settings > Updates**). Click **Install**.

The light bar bridge on the PC is updated separately. Each firmware knows which bridge version it
goes with, and the bridge reports its version with every message, so after a firmware update
**Light Bar Bridge Update** turns on if the PC needs the newer bridge. To update it, on the PC:
pull this repository (or download it again) and run `sudo ./install.sh` in `linux/`. The sensor
turns off within a few seconds of the new bridge starting. It keeps its last answer while the PC
is off. If **Light Bar Bridge** says "Newer than the firmware", update the board instead.

### Encryption key (automatic)
The firmware has API encryption on but no key built in. When you click **Add**, Home Assistant
generates a key for that board and sends it over; the board saves it and only accepts encrypted
connections from then on. To protect unclaimed boards, a new board only accepts that first
connection for **30 minutes after power-up** (the setup hotspot closes then too). Missed it?
Press the DevKit's **EN** button to restart the board.

### Limits
- Home Assistant's add dialog only asks for a name and area. The Bluetooth addresses live on the
  device page, with **Setup Status** as the reminder. The light bar bridge doesn't send the PC's
  address to the board (it's an optional item on the [roadmap](../README.md#roadmap)).

## For developers

| File | What |
|---|---|
| `c0m4t-ignition.yaml` | Core config (everything the board does) |
| `c0m4t-ignition.factory.yaml` | Core + local components + update checks. Releases are built from this. |
| `c0m4t-ignition.adopt.yaml` | Core + components from GitHub. What "Take Control" in the Device Builder pulls in. |
| `components/` | External components |

Build locally: `pip install "esphome>=2026.12"`, then `esphome run c0m4t-ignition.factory.yaml`.

Releases are built by GitHub Actions; see [../RELEASING.md](../RELEASING.md).

### Debug logging
Switch on **Debug Logging** on the device page (Diagnostic section) to get much more detail,
with no reflash. It stays on after a restart until you switch it off. Turn it off when you're
done: it is chatty.

What it adds (log level VERBOSE for these tags; everything else stays at DEBUG):
- `controller_wake`: every Bluetooth (HCI) command and its result, BLE adverts from allowed
  or bonded devices, adverts dropped for weak signal, calls ignored during the cooldown, and
  every 30 s while listening a summary of how many adverts the radio heard.
- `lightbar_link`: every line SteamOS sends over USB, as received, and every 30 s the link's byte
  and message counts.
- `pc_state`: every change of the motherboard power LED, with the time since the last one
  (handy for checking sleep detection: a blinking LED shows as changes a second or so apart).

Where to read it:
- **ESPHome Device Builder > Logs** on the board shows everything, straight away.
- **Home Assistant's own log** (Settings > System > Logs): on the board's ESPHome integration
  entry, choose **Configure** and tick **Subscribe to logs from the device**, then
  **Enable debug logging** on the same integration page. HA only passes on the board's
  DEBUG and VERBOSE lines while its own debug logging for ESPHome is on.

For developers: the logger is built at `level: VERBOSE` with `initial_level: DEBUG`, and the
switch uses `logger.set_level` per tag. New `ESP_LOGV` lines in these components show up with
it; a new tag needs adding to the switch's `on_turn_on` / `on_turn_off`.

## Setting up controller wake

1. **Pair the controller with the PC** as normal, and check it reconnects to the PC by itself.
2. **Find the PC's Bluetooth address.** On SteamOS/Linux, in Desktop Mode open Konsole and run
   `bluetoothctl list`. On Windows: Device Manager, Bluetooth adapter, Properties, Advanced
   (shown without colons).
3. In Home Assistant, set **PC Bluetooth Address** to it, for example `12:34:56:78:9A:BC`.
4. Optional: limit which controllers can wake the PC (up to 4). The easy way, per controller:
   switch the PC off, wait for the guard time, switch the controller on, then press
   **Controller Allow Last Seen**. Or type addresses into **Controller 1** to **4**
   (`bluetoothctl devices` on the PC lists them). Any of `12:34:56:AB:CD:EF`, `12-34-56-ab-cd-ef`
   or `123456ABCDEF` works. **Allowed Controllers** shows what the board understood.
   Leave all four empty to let any controller paired with the PC wake it.
5. In the BIOS, make sure the USB header stays powered when the PC is off (**ErP: Disabled**),
   or the board loses power and can't wake anything.

### How it behaves
- While the PC is **On**, the board's Bluetooth is off, so the PC's own Bluetooth works normally.
- When the PC turns **Off** or goes to **Sleep**, the board waits for the guard time, then starts
  listening with the PC's Bluetooth address.
- **Classic Bluetooth controllers** (DualSense, DualShock 4, Switch Pro, most 8BitDo) call the
  PC's address when switched on. The board sees the call, turns it down, and presses power.
- **BLE controllers** (Xbox Series X|S) advertise when switched on. These are matched by
  address, so for them **the controller's address must be in one of the Controller slots**.
- After a wake the board stops listening and gives the address back. If the PC hasn't come on
  after 60 seconds it listens again.
- The controller may give up before the PC has booted. If it doesn't connect, press its home
  button again once the PC is up.

### Known limits
- Telling **Sleeping** from **Off** needs the light bar bridge, or a motherboard whose power LED
  blinks or dims in sleep (see [Power and sleep hooks](#power-and-sleep-hooks)). Without either, sleep
  shows as Off. Controller wake works either way.
- Tested on hardware with two 8BitDo Ultimate 2C controllers (Classic Bluetooth). BLE controllers
  (Xbox) haven't been tested yet.

## How `controller_wake` works

It talks to the ESP32's Bluetooth controller directly over HCI (VHCI), with no Bluedroid or
NimBLE host stack, which keeps RAM free for Wi-Fi and the API. When started it sets the
Bluetooth MAC to the PC's address (`esp_iface_mac_addr_set(..., ESP_MAC_BT)`, read by the
controller when it initialises), enables page scan for Classic connection requests and passive
LE scanning, and reports matches through `on_controller_detected(address, kind)`.

```yaml
controller_wake:
  id: wake
  classic: true          # Classic BT (original ESP32 only)
  ble: true              # BLE scan
  cooldown: 20s          # minimum time between two detections
  min_rssi: -100         # ignore weaker BLE adverts
  on_controller_detected:   # address, kind ("classic", "ble", "ble-directed")
    - logger.log: "wake!"
  on_controller_refused:    # a game controller that isn't on the allowed list
    - logger.log: "refused"
  on_device_seen:           # every Classic call / directed advert, allowed or not
    - logger.log: "seen"
```
Actions: `controller_wake.start: wake`, `controller_wake.stop: wake`.
Lambda: `id(wake).set_host_address("AA:BB:..")`, `id(wake).set_controllers("AA:..,BB:..")`,
`id(wake).is_running()`, `id(wake).is_spoofing()`.
It can't be used together with `esp32_ble`, `esp32_ble_tracker` or `bluetooth_proxy`.
