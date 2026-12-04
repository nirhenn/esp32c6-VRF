#!/bin/sh
set -eu

repo_root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$repo_root"

candidate_file=$(mktemp)
trap 'rm -f "$candidate_file"' EXIT HUP INT TERM
git ls-files --cached --others --exclude-standard >"$candidate_file"

failed=0
while IFS= read -r path; do
    case "$path" in
        sdkconfig|sdkconfig.old|*/sdkconfig|*/sdkconfig.old|\
        build/*|*/build/*|managed_components/*|.toolchains/*|.espressif/*|\
        *.bin|*.elf|*.map|*.pcap|*.pcapng|*.dump|*.img)
            echo "ERROR: forbidden generated, credential-bearing, or binary artifact: $path" >&2
            failed=1
            ;;
    esac
    if [ -f "$path" ]; then
        size=$(wc -c <"$path" | tr -d ' ')
        if [ "$size" -gt 2097152 ]; then
            echo "ERROR: repository artifact exceeds 2 MiB: $path ($size bytes)" >&2
            failed=1
        fi
    fi
done <"$candidate_file"

if [ "$failed" -ne 0 ]; then
    exit 1
fi

if xargs grep -Il . <"$candidate_file" 2>/dev/null |
    xargs grep -En \
        'BEGIN (RSA |EC |OPENSSH )?PRIVATE KEY|AKIA[0-9A-Z]{16}|gh[pousr]_[A-Za-z0-9_]{20,}|CONFIG_APP_WIFI_DEV_(SSID|PASSWORD)="[^"]+"|CONFIG_APP_HAP_SETUP_(CODE|ID)="[^"]+"' \
        >/dev/null 2>&1; then
    echo "ERROR: a prospective repository file matches a prohibited secret pattern" >&2
    exit 1
fi

echo "Repository preflight passed"
