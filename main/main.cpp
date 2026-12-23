
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_log.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_system.h>

#include "lvgl_bsp.h"
#include "lvgl.h"
#include "build_profile.h"
#include "hvac_backend/backend.h"
#include "power_bsp.h"
#include "production_ui.h"
#include "system_telemetry.h"
#include "wifi_manager.h"
#include "zigbee_probe.h"
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
#include "electra_cloud/electra_cloud.h"
#include "electra_e2e.h"
#endif
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
#include "matter_probe.h"
#elif CONFIG_APP_PROFILE_ZIGBEE_HAP
#include "hap_probe.h"
#endif

#define TAG "main"

#define Brightness_Test_EN  0

I2cMasterBus user_i2cbus(7,8,0); //scl,sda,i2c_port
DisplayPort *user_display = NULL;

namespace {

void UpdateTelemetryUi(const SystemTelemetrySnapshot &snapshot)
{
    if (Lvgl_lock(pdMS_TO_TICKS(100)) == ESP_OK) {
        ProductionUi_UpdateTelemetry(snapshot);
        Lvgl_unlock();
    }
}

bool IsPendingOtaVerification()
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    return esp_ota_get_state_partition(running, &state) == ESP_OK &&
           state == ESP_OTA_IMG_PENDING_VERIFY;
}

void HandleStartupFailure(const char *stage, esp_err_t error, bool pending_ota)
{
    ESP_LOGE(TAG, "%s failed: %s", stage, esp_err_to_name(error));
    if (pending_ota) {
        ESP_LOGE(TAG, "Pending OTA image failed its local health gate; rebooting for rollback");
        vTaskDelay(pdMS_TO_TICKS(1000));
        esp_restart();
    }
}

esp_err_t StartSelectedProfile(WifiManager &wifi)
{
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
    esp_err_t result = MatterProbe_Start();
    if (result != ESP_OK) {
        return result;
    }
    result = wifi.InitializeExistingStack();
    if (result != ESP_OK) {
        return result;
    }
    ESP_LOGI(TAG,
             "PRE_ZIGBEE_MEMORY free=%u internal=%u dma=%u largest_dma=%u",
             static_cast<unsigned>(esp_get_free_heap_size()),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DMA)),
             static_cast<unsigned>(
                 heap_caps_get_largest_free_block(MALLOC_CAP_DMA)));
    return ZigbeeProbe_Start();
#elif CONFIG_APP_PROFILE_ZIGBEE_HAP
    esp_err_t result = HapProbe_Start();
    if (result != ESP_OK) {
        return result;
    }
    return ZigbeeProbe_Start();
#else
    return ZigbeeProbe_Start();
#endif
}

}  // namespace

#if (Brightness_Test_EN == 1) 

void Brightness_Test(void *arg) {
    uint8_t back = 100;
    while(1) {
        if(Lvgl_lock(-1) == ESP_OK) {
		    user_display->Set_Backlight(back);
            Lvgl_unlock();
  	    }
        vTaskDelay(pdMS_TO_TICKS(2000));
        if(back > 0) {
            back = back - 20;
        } else {
            back = 100;
        }
    }
}

#endif

extern "C" void app_main(void)
{
    const hvac_backend::Descriptor &backend =
        hvac_backend::SelectedBackendDescriptor();
    const bool backend_matches_kconfig =
        (GetHvacBackendProfile() == HvacBackendProfile::kCcm15 &&
         backend.kind == hvac_backend::Kind::kCcm15) ||
        (GetHvacBackendProfile() == HvacBackendProfile::kElectraCloud &&
         backend.kind == hvac_backend::Kind::kElectraCloud);
    if (!hvac_backend::IsValidDescriptor(backend) ||
        !backend_matches_kconfig) {
        ESP_LOGE(TAG, "Invalid HVAC backend composition");
        return;
    }
    ESP_LOGI(TAG, "Starting profile: %s; HVAC backend: %s",
             BuildProfileName(), backend.id);
    WifiManager &wifi = WifiManager::Instance();
    const bool pending_ota = IsPendingOtaVerification();
    Custom_PmicPortInit(&user_i2cbus,0x34);
    user_display = new DisplayPort(user_i2cbus,480,480);
    user_display->DisplayPort_TouchInit();
    esp_err_t lvgl_init_err = Lvgl_PortInit(*user_display);
    if (lvgl_init_err != ESP_OK) {
        ESP_LOGE(TAG, "LVGL initialization failed: %s",
                 esp_err_to_name(lvgl_init_err));
        HandleStartupFailure("LVGL initialization", lvgl_init_err, pending_ota);
        return;
    }
#if !CONFIG_APP_PROFILE_ZIGBEE_MATTER
    esp_err_t wifi_init_err = wifi.Initialize();
    if (wifi_init_err != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi initialization failed: %s",
                 esp_err_to_name(wifi_init_err));
    }
#if CONFIG_APP_PROFILE_ZIGBEE_HAP
    if (wifi_init_err != ESP_OK) {
        HandleStartupFailure("Wi-Fi initialization", wifi_init_err, pending_ota);
        return;
    }
#endif
#endif
    esp_err_t ui_result = ESP_ERR_TIMEOUT;
    if(Lvgl_lock(-1) == ESP_OK) {
        ui_result = ProductionUi_Init(BuildProfileName());
    	Lvgl_unlock();
	}
    if (ui_result != ESP_OK) {
        HandleStartupFailure("UI creation", ui_result, pending_ota);
        return;
    }

    ESP_LOGI(TAG,
             "PRE_PROFILE_MEMORY free=%u internal=%u dma=%u largest_dma=%u",
             static_cast<unsigned>(esp_get_free_heap_size()),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DMA)),
             static_cast<unsigned>(
                 heap_caps_get_largest_free_block(MALLOC_CAP_DMA)));

    const esp_err_t profile_result = StartSelectedProfile(wifi);
    if (profile_result != ESP_OK) {
        HandleStartupFailure("Protocol profile startup", profile_result, pending_ota);
        return;
    }
    ProductionUi_ProtocolReady();
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
    const esp_err_t electra_result = electra_cloud::Manager::Instance().Initialize();
    if (electra_result != ESP_OK) {
        HandleStartupFailure("Electra Cloud worker", electra_result, pending_ota);
        return;
    }
    const esp_err_t e2e_result = ElectraE2e_Start();
    if (e2e_result != ESP_OK && e2e_result != ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGE(TAG, "Electra benchmark runner failed to start: %s",
                 esp_err_to_name(e2e_result));
    }
#endif
    if (pending_ota) {
        const esp_err_t validation_result =
            esp_ota_mark_app_valid_cancel_rollback();
        if (validation_result != ESP_OK) {
            HandleStartupFailure("OTA validation", validation_result, true);
            return;
        }
        ESP_LOGI(TAG, "OTA image validated after UI and protocol health gates");
    }
    SystemTelemetry_Start(UpdateTelemetryUi);
#if (Brightness_Test_EN == 1) 
    xTaskCreatePinnedToCore(Brightness_Test, "Brightness_Test", 3 * 1024, NULL, 3, NULL,0);
#endif
}
