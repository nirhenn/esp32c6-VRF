#!/usr/bin/env bash
set -euo pipefail

image="factory-reference/01_Fac-v1.0.0.bin"
expected_sha256="1dd2be304bec964831eec8484c67c97d7b56934343defc4ebcab63ed84d32c33"

if [[ "$#" -ne 2 || "$2" != "RESTORE" ]]; then
    echo "Usage: $0 PORT RESTORE" >&2
    echo "This overwrites flash with Waveshare factory firmware v1.0.0." >&2
    exit 2
fi

port="$1"
if [[ ! -e "$port" ]]; then
    echo "Serial port does not exist: $port" >&2
    exit 1
fi

actual_sha256="$(shasum -a 256 "$image" | awk '{print $1}')"
if [[ "$actual_sha256" != "$expected_sha256" ]]; then
    echo "Factory image checksum mismatch; refusing to flash." >&2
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

"${runner[@]}" --chip esp32c6 --port "$port" write-flash 0x0 "$image"
