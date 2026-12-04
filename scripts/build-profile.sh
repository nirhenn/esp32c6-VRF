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

export APP_PROTOCOL_PROFILE="$PROFILE"
case "$PROFILE" in
    zigbee-matter)
        ESP_MATTER_PATH=${ESP_MATTER_PATH:-"$PROJECT_ROOT/.toolchains/esp-matter-v1.5"}
        if [ ! -f "$ESP_MATTER_PATH/export.sh" ]; then
            echo "Matter SDK missing; run ./scripts/install-dev-env.sh" >&2
            exit 1
        fi
        export ESP_MATTER_PATH
        # shellcheck disable=SC1090
        . "$ESP_MATTER_PATH/export.sh"
        ;;
    zigbee-hap)
        HOMEKIT_PATH=${HOMEKIT_PATH:-"$PROJECT_ROOT/.toolchains/esp-homekit-sdk"}
        if [ ! -d "$HOMEKIT_PATH/components/homekit" ]; then
            echo "HomeKit SDK missing; run ./scripts/install-dev-env.sh" >&2
            exit 1
        fi
        export HOMEKIT_PATH
        ;;
esac

BUILD_DIR="$PROJECT_ROOT/build/$PROFILE"
DEFAULTS="$PROJECT_ROOT/sdkconfig.defaults;$PROJECT_ROOT/profiles/$PROFILE/sdkconfig.defaults"

exec "$PROJECT_ROOT/scripts/idf.sh" \
    -B "$BUILD_DIR" \
    -D "IDF_TARGET=esp32c6" \
    -D "SDKCONFIG=$BUILD_DIR/sdkconfig" \
    -D "SDKCONFIG_DEFAULTS=$DEFAULTS" \
    "$@"
