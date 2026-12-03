#!/usr/bin/env bash
set -euo pipefail

if [[ "$#" -ne 1 ]]; then
    echo "Usage: $0 PORT" >&2
    echo "Example: $0 /dev/cu.usbmodem101" >&2
    exit 2
fi

port="$1"
if [[ ! -e "$port" ]]; then
    echo "Serial port does not exist: $port" >&2
    exit 1
fi

if [[ ! -x .venv/bin/espefuse ]]; then
    echo "Project-local espefuse is unavailable; run install-dev-env.sh first." >&2
    exit 1
fi

echo "Reading ESP32-C6 eFuses (this command does not write them)..."
.venv/bin/espefuse --chip esp32c6 --port "$port" summary

cat <<'EOF'

Preflight review required before flashing:
  1. Before provisioning, KEY_PURPOSE_0 must show USER and BLOCK_KEY0 must be
     all-zero and R/W. After provisioning, it must show HMAC_UP and -/-.
  2. Secure Boot and flash encryption must remain disabled for this phase.
  3. The exact 16 MB board backup and its SHA-256 must be stored safely.

First boot of this firmware permanently assigns an unused key block 0 to
HMAC-backed NVS encryption. Any other key purpose is a conflict. This script
is read-only and does not approve or perform an eFuse change.
EOF
