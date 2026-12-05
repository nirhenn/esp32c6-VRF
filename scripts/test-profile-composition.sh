#!/bin/sh
set -eu

PROJECT_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)

require_text() {
    file=$1
    expected=$2
    description=$3
    if ! grep -Fq -- "$expected" "$file"; then
        echo "Profile composition check failed: $description" >&2
        exit 1
    fi
}

cmake_file="$PROJECT_ROOT/main/CMakeLists.txt"
main_file="$PROJECT_ROOT/main/main.cpp"

require_text "$cmake_file" '"zigbee_probe.cpp"' \
    "Zigbee source must be included in every profile"
require_text "$cmake_file" 'esp-zigbee-lib' \
    "Zigbee component must be required by every profile"

for profile in zigbee-probe zigbee-matter zigbee-hap; do
    defaults="$PROJECT_ROOT/profiles/$profile/sdkconfig.defaults"
    require_text "$defaults" 'CONFIG_ZB_ENABLED=y' \
        "$profile must enable the Zigbee stack"
    require_text "$defaults" 'CONFIG_ZB_ZED=y' \
        "$profile must configure a Zigbee end device"
    require_text "$defaults" 'CONFIG_ZB_RADIO_NATIVE=y' \
        "$profile must use the native 802.15.4 radio"
done

require_text "$main_file" 'esp_err_t result = MatterProbe_Start();' \
    "Matter profile must start Matter"
require_text "$cmake_file" '"matter_probe.cpp" "matter_ui.cpp"' \
    "Matter profile must include its probe and touchscreen panel"
require_text "$main_file" 'MatterUi_Init();' \
    "Matter profile must initialize its touchscreen panel"
require_text "$PROJECT_ROOT/main/matter_ui.cpp" \
    'constexpr uint32_t kResetHoldMilliseconds = 3000;' \
    "Matter reset must require a continuous three-second hold"
require_text "$PROJECT_ROOT/main/matter_probe.cpp" \
    'esp_matter::factory_reset();' \
    "Matter reset must use the scoped ESP-Matter factory reset"
require_text "$PROJECT_ROOT/main/matter_probe.cpp" \
    'Do not call esp_matter_bridge::factory_reset()' \
    "Matter reset must preserve stable bridge endpoint identities"
require_text "$PROJECT_ROOT/patches/esp-matter-v1.5-hmac-nvs.patch" \
    'nvs_flash_read_security_cfg_v2(scheme, &cfg)' \
    "Matter NVS must use the registered HMAC-capable security scheme"
require_text "$PROJECT_ROOT/scripts/build-profile.sh" \
    'git -C "$ESP_MATTER_PATH" apply --check "$matter_nvs_patch"' \
    "Matter SDK compatibility patch must be applied reproducibly"
require_text "$PROJECT_ROOT/patches/connectedhomeip-esp32-hmac-nvs.patch" \
    'nvs_flash_read_security_cfg_v2(scheme, &cfg)' \
    "CHIP NVS must use the registered HMAC-capable security scheme"
require_text "$PROJECT_ROOT/patches/connectedhomeip-esp32-hmac-nvs.patch" \
    'wifi_mode_t destWiFiMode = WIFI_MODE_STA;' \
    "CHIP must discard legacy AP/APSTA state before Matter startup"
require_text "$PROJECT_ROOT/profiles/zigbee-matter/sdkconfig.defaults" \
    'CONFIG_ESP_WIFI_SOFTAP_SUPPORT=n' \
    "Matter BLE commissioning profile must exclude unused SoftAP support"
require_text "$PROJECT_ROOT/sdkconfig.defaults" \
    'CONFIG_ESP_WIFI_DYNAMIC_TX_BUFFER=y' \
    "non-PSRAM builds must not reserve static Wi-Fi TX buffers"
require_text "$PROJECT_ROOT/profiles/zigbee-matter/sdkconfig.defaults" \
    'CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1' \
    "Matter must reserve only its single commissioning BLE link"
require_text "$PROJECT_ROOT/components/app_bsp/lvgl_bsp.cpp" \
    'disp_cfg.profile.buffer_height = 20;' \
    "Matter display DMA buffer must preserve cryptographic DMA headroom"
require_text "$PROJECT_ROOT/sdkconfig.defaults" \
    'CONFIG_LV_MEM_SIZE=40960' \
    "LVGL pool must preserve dual-stack internal RAM"
require_text "$PROJECT_ROOT/profiles/zigbee-matter/sdkconfig.defaults" \
    'CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM=6' \
    "Matter Wi-Fi RX buffers must match the BA window"
require_text "$PROJECT_ROOT/main/zigbee_probe.cpp" \
    'xTaskCreate(ZigbeeMainTask, "zigbee_main", 4096' \
    "Zigbee core must initialize before passive workers reserve stacks"
require_text "$PROJECT_ROOT/scripts/build-profile.sh" \
    'git -C "$chip_path" apply --check "$chip_nvs_patch"' \
    "CHIP compatibility patch must be applied reproducibly"
require_text "$main_file" 'esp_err_t result = HapProbe_Start();' \
    "HAP profile must start HAP"
require_text "$main_file" 'return ZigbeeProbe_Start();' \
    "every ecosystem profile must also start Zigbee"
require_text "$main_file" '#if !CONFIG_APP_PROFILE_ZIGBEE_MATTER' \
    "standalone Wi-Fi manager must be excluded from the Matter profile"
require_text "$cmake_file" 'if(NOT "$ENV{APP_PROTOCOL_PROFILE}" STREQUAL "zigbee-matter")' \
    "standalone Wi-Fi sources must not be compiled into the Matter profile"
require_text "$main_file" 'esp_ota_mark_app_valid_cancel_rollback();' \
    "OTA validation must remain behind the application health gate"

echo "Profile composition checks passed"
