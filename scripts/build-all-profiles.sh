#!/bin/sh
set -eu

PROJECT_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)

for profile in zigbee-matter zigbee-hap zigbee-probe; do
    echo "Building $profile"
    "$PROJECT_ROOT/scripts/build-profile.sh" "$profile" build
done
