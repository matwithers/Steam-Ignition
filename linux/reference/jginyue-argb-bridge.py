#!/usr/bin/env python3
# Reference only (Mat's earlier setup, kept as is). It drove the light bar from a JGINYUE
# motherboard ARGB controller (USB 1A86:E30B) using the valve-leds-shim snapshot and
# steam_effects from steamos-led-wled. Not used by this project; see linux/README.md.

import os
import sys
import time
import usb.core
import usb.util

sys.path.insert(
    0, os.path.expanduser("~/led-bar/steamos-led-wled/server")
)
import steam_effects

DEVICE_PATH = "/dev/valve-leds-shim"
SNAPSHOT_SIZE = 100

SRC_LEDS = 17
TARGET_LEDS = 28
POLL_INTERVAL = 0.05

USB_VENDOR = 0x1A86
USB_PRODUCT = 0xE30B
USB_INTERFACE = 2
USB_ENDPOINT = 0x04
AREA_ID = 0x20


def connect_controller():
    while True:
        try:
            dev = usb.core.find(
                idVendor=USB_VENDOR,
                idProduct=USB_PRODUCT
            )

            if dev is None:
                raise RuntimeError("Controller not found")

            for interface in (1, 2):
                if dev.is_kernel_driver_active(interface):
                    dev.detach_kernel_driver(interface)

            usb.util.claim_interface(dev, USB_INTERFACE)

            print("Connected to JGINYUE ARGB V2", flush=True)
            return dev

        except Exception as e:
            print(f"Waiting for controller: {e}", flush=True)
            time.sleep(2)


def map_leds(source):
    return [
        source[i * SRC_LEDS // TARGET_LEDS]
        for i in range(TARGET_LEDS)
    ]


def send_frame(dev, colors):
    packet = bytearray(94)
    packet[:5] = bytes([
        0x10, 0x01, AREA_ID, 0x20, TARGET_LEDS
    ])

    for i, color in enumerate(colors):
        offset = 8 + i * 3
        packet[offset:offset+3] = bytes(
            max(0, min(255, int(c))) for c in color
        )

    dev.write(USB_ENDPOINT, packet, timeout=1000)


def main():
    dev = connect_controller()

    last_effect_id = -1
    effect_start_time = time.monotonic()
    last_frame = None

    try:
        while True:
            try:
                with open(DEVICE_PATH, "rb") as f:
                    snapshot = f.read(SNAPSHOT_SIZE)
            except FileNotFoundError:
                time.sleep(1)
                continue

            if len(snapshot) < SNAPSHOT_SIZE:
                time.sleep(POLL_INTERVAL)
                continue

            now = time.monotonic()
            effect_id = snapshot[25]
            delay = snapshot[27]

            if effect_id != last_effect_id:
                effect_start_time = now
                last_effect_id = effect_id

            elapsed_ms = (now - effect_start_time) * 1000

            leds_17 = steam_effects.render_effect(
                effect_id,
                snapshot,
                SRC_LEDS,
                elapsed_ms,
                delay
            )

            frame = map_leds(leds_17)

            if frame != last_frame:
                try:
                    send_frame(dev, frame)
                    last_frame = frame
                except usb.core.USBError as e:
                    print(f"USB error: {e}", flush=True)
                    usb.util.dispose_resources(dev)
                    dev = connect_controller()
                    last_frame = None

            time.sleep(POLL_INTERVAL)

    finally:
        usb.util.dispose_resources(dev)


if __name__ == "__main__":
    main()
