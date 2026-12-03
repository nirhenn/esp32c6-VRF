#!/usr/bin/env bash
set -euo pipefail

echo "Serial devices:"
found=0
for port in /dev/cu.usbmodem* /dev/cu.usbserial* /dev/cu.wchusbserial*; do
    if [[ -e "$port" ]]; then
        printf '  %s\n' "$port"
        found=1
    fi
done

if [[ "$found" -eq 0 ]]; then
    echo "  No ESP32 USB or UART serial device found."
    echo "  Try another data-capable cable/port, or enter download mode:"
    echo "  hold BOOT, tap RESET, release RESET, then release BOOT."
    exit 1
fi
