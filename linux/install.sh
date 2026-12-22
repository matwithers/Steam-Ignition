#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Install the C0M4T Ignition light bar bridge. Run from this folder:  sudo ./install.sh
#
# Nothing is built and nothing goes on SteamOS's read-only system partition: the script and
# service live in /var/lib and /etc, which SteamOS keeps across updates. No kernel module.
set -euo pipefail

if [[ $EUID -ne 0 ]]; then
    echo "Run with sudo: sudo ./install.sh" >&2
    exit 1
fi
cd "$(dirname "$0")"

install -D -m 0755 c0m4t-lightbar.py /var/lib/c0m4t-ignition/c0m4t-lightbar.py
install -D -m 0644 c0m4t-lightbar.service /etc/systemd/system/c0m4t-lightbar.service
install -D -m 0644 c0m4t-lightbar-sleep.service /etc/systemd/system/c0m4t-lightbar-sleep.service
systemctl daemon-reload
systemctl enable c0m4t-lightbar.service c0m4t-lightbar-sleep.service
systemctl restart c0m4t-lightbar.service

echo
echo "Installed. Restart the PC (or switch to Desktop Mode and back to Game Mode) so Steam"
echo "finds the light bar. Then: Settings > Display (or System) should offer the light bar."
echo "Logs:  journalctl -u c0m4t-lightbar -f"
