#!/usr/bin/env bash
set -euo pipefail

image="factory-backups/waveshare-esp32c6-16MB-20261203-115711.bin"
expected_sha256="e8ce1a7173f743632b96d776b52a9fd500d6f8c2ec1130eedaa33bf65e344bf1"

if [[ "$#" -ne 2 || "$2" != "RESTORE_BOARD_BACKUP" ]]; then
    echo "Usage: $0 PORT RESTORE_BOARD_BACKUP" >&2
    echo "This overwrites all 16 MB with this board's exact pre-modification image." >&2
    exit 2
fi

port="$1"
if [[ ! -e "$port" ]]; then
    echo "Serial port does not exist: $port" >&2
    exit 1
fi

actual_sha256="$(shasum -a 256 "$image" | awk '{print $1}')"
if [[ "$actual_sha256" != "$expected_sha256" ]]; then
    echo "Connected-board backup checksum mismatch; refusing to flash." >&2
    exit 1
fi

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

"${runner[@]}" --chip esp32c6 --port "$port" write-flash \
    --flash-size 16MB 0x0 "$image"
