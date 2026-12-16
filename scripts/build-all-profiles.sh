#!/bin/sh
set -eu

PROJECT_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)

for profile in zigbee-matter zigbee-hap zigbee-probe; do
    for backend in ccm15 electra-cloud; do
        echo "Building $profile / $backend"
        "$PROJECT_ROOT/scripts/build-profile.sh" "$profile" "$backend" build
    done
done
