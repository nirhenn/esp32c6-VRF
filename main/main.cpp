
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <esp_log.h>
#include <esp_ota_ops.h>
#include <esp_spiffs.h>

#include "lvgl_bsp.h"
#include "lvgl.h"
#include "build_profile.h"
#include "power_bsp.h"
#include "production_ui.h"
#include "system_telemetry.h"
#include "wifi_manager.h"
#include "wifi_ui.h"
#include "zigbee_probe.h"
#include "zigbee_ui.h"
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
    ESP_LOGI(TAG, "Starting profile: %s", BuildProfileName());
    WifiManager &wifi = WifiManager::Instance();
    Custom_PmicPortInit(&user_i2cbus,0x34);
    user_display = new DisplayPort(user_i2cbus,480,480);
    user_display->DisplayPort_TouchInit();
    esp_err_t lvgl_init_err = Lvgl_PortInit(*user_display);
    if (lvgl_init_err != ESP_OK) {
        ESP_LOGE(TAG, "LVGL initialization failed: %s",
                 esp_err_to_name(lvgl_init_err));
        return;
    }

    esp_err_t wifi_init_err = wifi.Initialize();
    if (wifi_init_err != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi initialization failed: %s",
                 esp_err_to_name(wifi_init_err));
    }
    bool ui_ready = false;
    if(Lvgl_lock(-1) == ESP_OK) {
        ProductionUi_Init(BuildProfileName());
        WifiUi_Init(!wifi.HasConfiguredNetwork());
#if CONFIG_APP_PROFILE_ZIGBEE_PROBE
        ZigbeeUi_Init();
#endif
		ui_ready = true;
    	Lvgl_unlock();
  	}
    if (ui_ready) {
        const esp_partition_t *running = esp_ota_get_running_partition();
        esp_ota_img_states_t ota_state;
        if (esp_ota_get_state_partition(running, &ota_state) == ESP_OK &&
            ota_state == ESP_OTA_IMG_PENDING_VERIFY) {
            ESP_ERROR_CHECK(esp_ota_mark_app_valid_cancel_rollback());
            ESP_LOGI(TAG, "OTA image validated after UI initialization");
        }
    }
    SystemTelemetry_Start(UpdateTelemetryUi);
#if CONFIG_APP_PROFILE_ZIGBEE_PROBE
    ESP_ERROR_CHECK_WITHOUT_ABORT(ZigbeeProbe_Start());
#elif CONFIG_APP_PROFILE_ZIGBEE_MATTER
    ESP_ERROR_CHECK_WITHOUT_ABORT(MatterProbe_Start());
#elif CONFIG_APP_PROFILE_ZIGBEE_HAP
    ESP_ERROR_CHECK_WITHOUT_ABORT(HapProbe_Start());
#endif
#if (Brightness_Test_EN == 1) 
    xTaskCreatePinnedToCore(Brightness_Test, "Brightness_Test", 3 * 1024, NULL, 3, NULL,0);
#endif
}
