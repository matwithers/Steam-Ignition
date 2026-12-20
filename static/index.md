# Install C0M4T Ignition

Power, wake and light bar control for DIY Steam Machines, for Home Assistant.

## 1. Install the firmware

Plug the board's USB into this computer (it can stay in the PC; use a USB cable to the
DevKit's socket), then press the button. Use Chrome or Edge.

<esp-web-install-button manifest="firmware/c0m4t-ignition.manifest.json"></esp-web-install-button>

When it finishes, unplug the board and fit it in the PC. Within 30 minutes of it powering up,
join the **C0M4T Ignition Setup** Wi-Fi hotspot from your phone and pick your home network.

## 2. Add it to Home Assistant

Home Assistant finds it by itself: **Settings > Devices & services > Discovered >
C0M4T Ignition**. Click **Add**, give it a name and pick its area.

## 3. Finish setup on the device page

**Setup Status** tells you what's missing. Fill in **PC Bluetooth Address**
(on the PC: `bluetoothctl list`) and you're done.

New firmware shows up in Home Assistant as an update. Click **Install**.

<script type="module" src="https://unpkg.com/esp-web-tools@10/dist/web/install-button.js?module"></script>
