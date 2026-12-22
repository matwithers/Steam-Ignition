#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Remove the C0M4T Ignition light bar bridge:  sudo ./uninstall.sh
set -uo pipefail
if [[ $EUID -ne 0 ]]; then
    echo "Run with sudo: sudo ./uninstall.sh" >&2
    exit 1
fi
systemctl disable --now c0m4t-lightbar.service c0m4t-lightbar-sleep.service 2>/dev/null
rm -f /etc/systemd/system/c0m4t-lightbar.service /etc/systemd/system/c0m4t-lightbar-sleep.service
systemctl daemon-reload
[[ -f /var/lib/c0m4t-ignition/c0m4t-lightbar.py ]] && \
    python3 /var/lib/c0m4t-ignition/c0m4t-lightbar.py --undo
rm -rf /var/lib/c0m4t-ignition
echo "Removed."
