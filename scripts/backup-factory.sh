#!/usr/bin/env bash
set -euo pipefail
umask 077

if [[ "$#" -lt 1 || "$#" -gt 2 ]]; then
    echo "Usage: $0 PORT [FLASH_SIZE]" >&2
    echo "Example: $0 /dev/cu.usbmodem101 8MB" >&2
    exit 2
fi

port="$1"
flash_size="${2:-16MB}"
case "$flash_size" in
    8MB) bytes=0x800000 ;;
    16MB) bytes=0x1000000 ;;
    *)
        echo "Unsupported flash size: $flash_size (use 8MB or 16MB)" >&2
        exit 2
        ;;
esac

if [[ ! -e "$port" ]]; then
    echo "Serial port does not exist: $port" >&2
    exit 1
fi

mkdir -p factory-backups
chmod 700 factory-backups
timestamp="$(date +%Y%m%d-%H%M%S)"
output="factory-backups/waveshare-esp32c6-${flash_size}-${timestamp}.bin"

if [[ -x .venv/bin/esptool ]]; then
    runner=(.venv/bin/esptool)
elif command -v esptool >/dev/null 2>&1; then
    runner=(esptool)
elif command -v esptool.py >/dev/null 2>&1; then
    runner=(esptool.py)
else
    echo "esptool is not installed or not on PATH." >&2
    echo "Activate ESP-IDF, then rerun this command." >&2
    exit 1
fi

"${runner[@]}" --chip esp32c6 --port "$port" read-flash 0 "$bytes" "$output"
chmod 600 "$output"
shasum -a 256 "$output"
echo "Factory flash saved to $output"
