#!/bin/sh
set -eu

PROJECT_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
PROFILE=${1:-}

case "$PROFILE" in
    zigbee-matter|zigbee-hap|zigbee-probe) ;;
    *)
        echo "Usage: $0 {zigbee-matter|zigbee-hap|zigbee-probe} [idf.py arguments]" >&2
        exit 2
        ;;
esac
shift
if [ "$#" -eq 0 ]; then
    set -- build
fi

BUILD_DIR="$PROJECT_ROOT/build/$PROFILE"
DEFAULTS="$PROJECT_ROOT/sdkconfig.defaults;$PROJECT_ROOT/profiles/$PROFILE/sdkconfig.defaults"

exec "$PROJECT_ROOT/scripts/idf.sh" \
    -B "$BUILD_DIR" \
    -D "IDF_TARGET=esp32c6" \
    -D "SDKCONFIG=$BUILD_DIR/sdkconfig" \
    -D "SDKCONFIG_DEFAULTS=$DEFAULTS" \
    "$@"
