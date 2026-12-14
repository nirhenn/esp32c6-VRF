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
backend_cmake="$PROJECT_ROOT/components/hvac_backend/CMakeLists.txt"

require_text "$PROJECT_ROOT/main/Kconfig.projbuild" \
    'choice APP_HVAC_BACKEND' \
    "HVAC backend selection must be an explicit Kconfig choice"
require_text "$PROJECT_ROOT/main/Kconfig.projbuild" \
    'config APP_HVAC_BACKEND_ELECTRA_CLOUD' \
    "Electra Cloud must have a dedicated Kconfig selection"
require_text "$PROJECT_ROOT/scripts/build-profile.sh" \
    'export APP_HVAC_BACKEND="$BACKEND"' \
    "builds must export their selected HVAC backend"
require_text "$PROJECT_ROOT/scripts/build-profile.sh" \
    'build/$PROFILE-$BACKEND' \
    "profile/backend combinations must use isolated build directories"
require_text "$backend_cmake" \
    'set(selected_backend_source "ccm15_backend.cpp")' \
    "CCM builds must link only the CCM backend identity"
require_text "$backend_cmake" \
    'set(selected_backend_source "electra_cloud_backend.cpp")' \
    "Electra builds must link only the Electra backend identity"
require_text "$backend_cmake" \
    'message(FATAL_ERROR' \
    "missing or invalid backend selections must fail configuration"
require_text "$PROJECT_ROOT/CMakeLists.txt" \
    'set(EXCLUDE_COMPONENTS ccm15)' \
    "Electra images must exclude the complete CCM implementation component"
require_text "$main_file" 'hvac_backend::SelectedBackendDescriptor()' \
    "firmware identity must report the selected backend"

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
    "Matter profile must retain its probe and reset implementation"
require_text "$main_file" 'ui_result = ProductionUi_Init(BuildProfileName());' \
    "every profile must initialize the production touchscreen shell"
require_text "$PROJECT_ROOT/main/matter_ui.cpp" \
    'constexpr uint32_t kResetHoldMilliseconds = 3000;' \
    "Matter reset must require a continuous three-second hold"
require_text "$PROJECT_ROOT/main/matter_probe.cpp" \
    'esp_matter::factory_reset();' \
    "Matter reset must use the scoped ESP-Matter factory reset"
require_text "$PROJECT_ROOT/main/matter_probe.cpp" \
    'esp_matter_bridge::factory_reset();' \
    "Matter reset must clear bridge metadata with the endpoint allocator"
require_text "$PROJECT_ROOT/main/matter_probe.cpp" \
    'PHASE2_MATTER_BRIDGE_RECOVERY' \
    "Matter startup must recover legacy split reset metadata"
require_text "$PROJECT_ROOT/main/matter_probe.cpp" \
    'PrintOnboardingCodes' \
    "Commissionable Matter firmware must emit private development pairing data"
require_text "$PROJECT_ROOT/main/matter_probe.cpp" \
    '#if !CONFIG_APP_RELEASE_BUILD' \
    "Release firmware must not log Matter onboarding credentials"
require_text "$PROJECT_ROOT/patches/esp-matter-v1.5-hmac-nvs.patch" \
    'nvs_flash_read_security_cfg_v2(scheme, &cfg)' \
    "Matter NVS must use the registered HMAC-capable security scheme"
require_text "$PROJECT_ROOT/patches/esp-matter-v1.5-thermostat-deadband-bounds.patch" \
    'esp_matter_int8(min), esp_matter_int8(max)' \
    "Matter thermostat deadband bounds must match the int8 attribute type"
require_text "$PROJECT_ROOT/scripts/build-profile.sh" \
    'git -C "$ESP_MATTER_PATH" apply --check "$matter_bounds_patch"' \
    "Matter thermostat compatibility patch must be applied reproducibly"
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
require_text "$PROJECT_ROOT/main/zigbee_probe.cpp" \
    'report.cmd_ctrl.fc.direction = EZB_ZCL_CMD_DIRECTION_TO_CLI;' \
    "Zigbee reports must use the server-to-client direction"
require_text "$PROJECT_ROOT/main/zigbee_probe.cpp" \
    'report.cmd_ctrl.dst_addr.u.short_addr =' \
    "Zigbee reports must fall back to the coordinator when no binding exists"
require_text "$PROJECT_ROOT/main/zigbee_probe.cpp" \
    'factory_new ? EZB_BDB_MODE_NETWORK_STEERING' \
    "Zigbee must distinguish factory-new steering from retained-network rejoin"
require_text "$PROJECT_ROOT/main/zigbee_probe.cpp" \
    ': EZB_BDB_MODE_INITIALIZATION;' \
    "Zigbee must retry retained-network initialization after a transient failure"
require_text "$PROJECT_ROOT/scripts/build-profile.sh" \
    'git -C "$chip_path" apply --check "$chip_nvs_patch"' \
    "CHIP compatibility patch must be applied reproducibly"
require_text "$main_file" 'esp_err_t result = HapProbe_Start();' \
    "HAP profile must start HAP"
require_text "$main_file" 'return ZigbeeProbe_Start();' \
    "every ecosystem profile must also start Zigbee"
require_text "$cmake_file" '"wifi_manager.cpp"' \
    "Wi-Fi management must be compiled into every profile"
require_text "$main_file" 'wifi.InitializeExistingStack();' \
    "Matter must attach CCM and touchscreen setup to the CHIP-owned station"
require_text "$PROJECT_ROOT/main/wifi_manager.cpp" \
    'esp_netif_get_handle_from_ifkey("WIFI_STA_DEF")' \
    "Matter Wi-Fi integration must reuse the existing station netif"
require_text "$PROJECT_ROOT/main/wifi_manager.cpp" \
    'external_stack_owner_ = true;' \
    "application Wi-Fi retries must not compete with CHIP"
require_text "$PROJECT_ROOT/main/wifi_manager.cpp" \
    'esp_netif_get_ip_info(sta_netif, &ip_info)' \
    "Matter Wi-Fi status must detect a connection completed before attachment"
require_text "$PROJECT_ROOT/scripts/build-profile.sh" \
    'sync-local-wifi-config.sh' \
    "profile builds must import ignored local developer Wi-Fi configuration"
require_text "$PROJECT_ROOT/scripts/sync-local-wifi-config.sh" \
    "grep -Fxq '# CONFIG_APP_RELEASE_BUILD is not set'" \
    "release builds must not inherit local developer Wi-Fi credentials"
require_text "$main_file" 'esp_ota_mark_app_valid_cancel_rollback();' \
    "OTA validation must remain behind the application health gate"

echo "Profile composition checks passed"
