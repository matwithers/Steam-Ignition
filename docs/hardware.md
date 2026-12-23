# Hardware

The board (C0M4T Ignition, **Rev H**) is finished. This page records what the software needs to
know about it. It is the source of truth for GPIO numbers. Parts and values are from the Rev H schematic.

| Photo | Front render | Back render |
|---|---|---|
| ![Board](img/board.png) | ![Front](img/render-front.png) | ![Back](img/render-back.png) |

## Main parts

| Ref | Part | What it does |
|---|---|---|
| U1 | **ESP32 DevKitC V4**, 38 pins (ESP32-WROOM-32, original ESP32) | Runs ESPHome. Wi-Fi, Classic Bluetooth (BR/EDR) and BLE. 4 MB flash. Silkscreen: "USB ONLY", meaning its USB socket is used for power and data to the PC; its 5V pin isn't connected. |
| U2 (EL817S1) | Optocoupler | "Remote" power switch. Shorts MB SW+ to MB SW- when the ESP32 drives it. Connected through JP1/JP2. |
| R1 330 ohm, R2 10k | | U2's input: R1 limits the current from GPIO25, R2 holds GPIO25 low, so nothing is pressed while the ESP32 starts. |
| U3 (EL817S1) | Optocoupler | Senses the motherboard PWR LED (MB LED+ / MB LED-) and pulls the ESP32 input low when the LED is on. Its input is isolated from the board's ground. |
| R3 2.2k, R4 10k | | R3 limits the current into U3 from the PWR LED header. R4 pulls the sense line (GPIO34) up to 3.3 V. |
| D1 (1N4148W) | Diode | Across U3's input, the opposite way round to U3's internal LED (antiparallel), so it protects U3 if the motherboard PWR LED lead is plugged in backwards. |
| U4 (SN74AHCT1G125) | Single-gate buffer | Level shifts the ARGB data from 3.3 V to 5 V for the light bar. Powered from the bar's SATA 5 V. |
| R5 300 ohm, R6 10k | | R5 is in series with the data to the bar. R6 holds U4's input (GPIO4) low. |
| C1 100 nF, C2 470 uF 10 V | | Decoupling on the light bar 5 V. |
| F1 | Fuse, **2.5 A** | Protects the 5 V light bar supply. Never bridge it. See [Power](#power) for longer bars. |
| J1 | 2x4 header "FRONT PANEL" | Case front-panel cable and motherboard header (see below). |
| J2 | SATA power (+5V, GND) | Powers the light bar. Silkscreen: **"USB POWERS ESP ONLY"**. |
| J3 | 3-pin "LIGHTBAR" | 1 +5V, 2 DIN, 3 GND. ARGB output. |
| J4 | 2x3 "EXPANSION" | 1 3V3, 2 GND, 3 GPIO32, 4 GPIO33, 5 GPIO26, 6 GPIO27. Spare pins; the header isn't fitted. |
| JP1, JP2 | Jumpers "REMOTE SW+ / SW-" | Connect opto U2 across MB SW. **Remove both = manual only** (the ESP32 cannot press power). |
| JP3 | Jumper "CASE LED LINK" | Fitted, it links MB LED+ to CASE LED+, so the case power LED follows the motherboard. Designed to start **open**: the header then drives the case LED and U3 together, a load the designer hadn't checked. Sensing works with or without it. |
| TP | Test points | 1 GND, 2 3V3, 3 +5V (the light bar's, after the fuse), 4 DIN, 5 SNS (LED sense, low = LED on). |

### J1 front panel

| Pin | Signal | Pin | Signal |
|---|---|---|---|
| 1 | MB SW+ | 2 | MB SW- |
| 3 | CASE SW+ | 4 | CASE SW- |
| 5 | MB LED+ | 6 | MB LED- |
| 7 | CASE LED+ | 8 | CASE LED- |

The case power button and case power LED are **handled in hardware**: the case button sits on
the same lines as the motherboard switch, and JP3, when fitted, links the case LED to the motherboard LED. The
ESP32 does not read the case button or drive the case LED. So the firmware has nothing to do for
them, and a long press on the case button still forces the PC off, even if the ESP32 is not
running.

## Pinout

| Signal | GPIO | Direction | Active | Notes |
|---|---|---|---|---|
| MB PWR SW (opto U2) | **GPIO25** | Output | High = pressed | Must default low. Needs JP1 and JP2 fitted. |
| MB PWR LED sense (opto U3, TP5 "SNS") | **GPIO34** | Input only | Low = LED on | No internal pull-up on GPIO34: uses R4 on the board. `inverted: true`. |
| ARGB data (U4 to J3 DIN) | **GPIO4** | Output | - | WS2812, GRB. The bar has 28 LEDs (other lengths: **Light Bar LEDs** in HA, up to 120). |
| Expansion | GPIO32, GPIO33, GPIO26, GPIO27 | Any | - | On J4, unused. |
| USB to PC | GPIO1 (TX) / GPIO3 (RX) | UART0 | - | Through the DevKit's USB-UART bridge. See below. |

## Power

- **The ESP32 is powered only by its USB socket**, from the motherboard USB header.
- **The light bar is powered by SATA (J2)**. SATA 5 V is a main rail, so it is **off when the PC
  is off** (and in sleep on most PSUs). The light bar cannot light up while the PC is off, whatever
  Home Assistant asks. Never join SATA 5 V to USB 5 V.
- **Longer light bars and the fuse.** F1 is 2.5 A. At a typical 60 mA per LED at full white, 28 LEDs draw
  about 1.7 A, and about 41 reach the fuse's limit. The firmware can drive 120 but doesn't limit the
  current. Fuses shouldn't run at their full rating for long, so with more than about 30 LEDs keep the
  brightness down, or check the bar's real current first.
- For wake from off and wake on controller to work, the ESP32 must stay powered when the PC is off.
  That needs the motherboard's USB header to keep 5 V standby in S5 and S3. In the BIOS, look for
  **ErP / EuP: Disabled** and "USB power in S5 / Power on by USB: Enabled". If the ESP32 loses
  power when the PC shuts down, this is why.

## Things to know when writing code

### ESP32 pin limits
- GPIO34, 35, 36, 39 are **input only** and have **no internal pull resistors**.
- GPIO0, 2, 5, 12 and 15 are strapping pins. Avoid them for anything with an external pull.
- GPIO6 to 11 are used by the flash chip. Never use them.
- ADC2 pins (GPIO0, 2, 4, 12-15, 25-27) cannot read analog while Wi-Fi is on. Fine for digital use.

### USB to the motherboard
The ESP32 has no native USB. The DevKit's USB socket goes to a USB-UART bridge (CP2102,
`10c4:ea60`, on the board tested; other DevKits have a CH340, `1a86:7523`). Plugged into a motherboard USB header, the PC sees
`/dev/ttyUSB0` (Linux), connected to the ESP32's `UART0`.

- **Auto-reset.** The bridge's DTR and RTS lines drive the ESP32's EN and GPIO0 through the
  DevKit's auto-reset transistors. Opening the port with default settings can reset the ESP32 or
  drop it into the bootloader. The PC side must open the port with DTR and RTS deasserted.
- **No logs here.** The port is the light bar link, so the config sets `logger: baud_rate: 0` and logs
  go over Wi-Fi only. The ESP32 ROM still prints a
  boot banner at 115200 baud on every reset, so the PC side must ignore bytes until it sees a
  valid frame.

### Motherboard headers
- **PWR SW**: momentary short to turn on, short to sleep/wake (depending on OS settings), hold for
  about 4 to 6 seconds to force off.
- **PWR LED**: on in S0, off in S5. In sleep (S3) it is **blinking, dim or off, depending on the
  motherboard and BIOS**. Telling sleep from off needs a blinking LED or the light bar bridge's word
  (see `architecture.md`). On the test PC (AMI BIOS 2.22.1286, S3 sleep) the LED goes dark and the BIOS
  has no option to change that.
- If **Power Button** does nothing but the case button works, check JP1 and JP2, then try swapping the
  motherboard PWR SW lead on J1. U2 only conducts one way, while the case button doesn't care. Go by the
  header's markings, not the wire colours.
- If **PC State** always says Off, check that the motherboard PWR LED lead isn't reversed on J1 (pin 5 is +,
  pin 6 is -). Backwards, U3 can't see the LED.

## Still to confirm
- Whether the PWR LED header can drive the case LED and U3 together at full brightness (JP3 fitted).
