#!/bin/sh
set -eu

PROJECT_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
PROFILE=${1:-}

case "$PROFILE" in
    zigbee-matter|zigbee-hap|zigbee-probe) ;;
    *)
        echo "Usage: $0 {zigbee-matter|zigbee-hap|zigbee-probe} [ccm15|electra-cloud] [idf.py arguments]" >&2
        exit 2
        ;;
esac
shift

BACKEND=ccm15
case "${1:-}" in
    ccm15|electra-cloud)
        BACKEND=$1
        shift
        ;;
esac
if [ "$#" -eq 0 ]; then
    set -- build
fi

export APP_PROTOCOL_PROFILE="$PROFILE"
export APP_HVAC_BACKEND="$BACKEND"
case "$PROFILE" in
    zigbee-matter)
        ESP_MATTER_PATH=${ESP_MATTER_PATH:-"$PROJECT_ROOT/.toolchains/esp-matter-v1.5"}
        if [ ! -f "$ESP_MATTER_PATH/export.sh" ]; then
            echo "Matter SDK missing; run ./scripts/install-dev-env.sh" >&2
            exit 1
        fi
        export ESP_MATTER_PATH
        matter_nvs_patch="$PROJECT_ROOT/patches/esp-matter-v1.5-hmac-nvs.patch"
        matter_core="$ESP_MATTER_PATH/components/esp_matter/esp_matter_core.cpp"
        if ! grep -Fq 'nvs_flash_read_security_cfg_v2(scheme, &cfg)' "$matter_core"; then
            git -C "$ESP_MATTER_PATH" apply --check "$matter_nvs_patch"
            git -C "$ESP_MATTER_PATH" apply "$matter_nvs_patch"
        fi
        matter_bounds_patch="$PROJECT_ROOT/patches/esp-matter-v1.5-thermostat-deadband-bounds.patch"
        matter_bounds="$ESP_MATTER_PATH/components/esp_matter/data_model/esp_matter_attribute_bounds.cpp"
        if ! grep -Fq 'esp_matter_int8(min), esp_matter_int8(max)' "$matter_bounds"; then
            git -C "$ESP_MATTER_PATH" apply --check "$matter_bounds_patch"
            git -C "$ESP_MATTER_PATH" apply "$matter_bounds_patch"
        fi
        chip_path="$ESP_MATTER_PATH/connectedhomeip/connectedhomeip"
        chip_nvs_patch="$PROJECT_ROOT/patches/connectedhomeip-esp32-hmac-nvs.patch"
        chip_config="$chip_path/src/platform/ESP32/ConfigurationManagerImpl.cpp"
        if ! grep -Fq 'nvs_flash_read_security_cfg_v2(scheme, &cfg)' "$chip_config"; then
            git -C "$chip_path" apply --check "$chip_nvs_patch"
            git -C "$chip_path" apply "$chip_nvs_patch"
        fi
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

BUILD_DIR="$PROJECT_ROOT/build/$PROFILE-$BACKEND"
LOCAL_WIFI_DEFAULTS="$BUILD_DIR/sdkconfig.local.defaults"
"$PROJECT_ROOT/scripts/sync-local-wifi-config.sh" \
    "$PROJECT_ROOT/sdkconfig" "$LOCAL_WIFI_DEFAULTS" "$BUILD_DIR/sdkconfig"
"$PROJECT_ROOT/scripts/sync-ui-build-config.sh" "$BUILD_DIR/sdkconfig"
DEFAULTS="$PROJECT_ROOT/sdkconfig.defaults;$PROJECT_ROOT/profiles/$PROFILE/sdkconfig.defaults;$PROJECT_ROOT/backends/$BACKEND/sdkconfig.defaults"
if [ -f "$LOCAL_WIFI_DEFAULTS" ]; then
    DEFAULTS="$DEFAULTS;$LOCAL_WIFI_DEFAULTS"
fi

exec "$PROJECT_ROOT/scripts/idf.sh" \
    -B "$BUILD_DIR" \
    -D "IDF_TARGET=esp32c6" \
    -D "SDKCONFIG=$BUILD_DIR/sdkconfig" \
    -D "SDKCONFIG_DEFAULTS=$DEFAULTS" \
    "$@"
