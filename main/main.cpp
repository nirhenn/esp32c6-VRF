
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_log.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_spiffs.h>
#include <esp_system.h>
#include <esp_lv_decoder.h>

#include "lvgl_bsp.h"
#include "lvgl.h"
#include "build_profile.h"
#include "power_bsp.h"
#include "production_ui.h"
#include "system_telemetry.h"
#include "wifi_manager.h"
#include "zigbee_probe.h"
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

lv_fs_drv_t g_asset_fs_driver{};
esp_lv_decoder_handle_t g_image_decoder = nullptr;

void *AssetOpen(lv_fs_drv_t *, const char *path, lv_fs_mode_t mode)
{
    if (path == nullptr || mode != LV_FS_MODE_RD) return nullptr;
    char full_path[160]{};
    if (snprintf(full_path, sizeof(full_path), "/assets/%s", path) <= 0) {
        return nullptr;
    }
    return fopen(full_path, "rb");
}

lv_fs_res_t AssetClose(lv_fs_drv_t *, void *file)
{
    return file != nullptr && fclose(static_cast<FILE *>(file)) == 0
               ? LV_FS_RES_OK : LV_FS_RES_FS_ERR;
}

lv_fs_res_t AssetRead(lv_fs_drv_t *, void *file, void *buffer,
                      uint32_t bytes_to_read, uint32_t *bytes_read)
{
    if (file == nullptr || buffer == nullptr || bytes_read == nullptr) {
        return LV_FS_RES_INV_PARAM;
    }
    *bytes_read = fread(buffer, 1, bytes_to_read, static_cast<FILE *>(file));
    return ferror(static_cast<FILE *>(file)) == 0 ? LV_FS_RES_OK
                                                  : LV_FS_RES_FS_ERR;
}

lv_fs_res_t AssetSeek(lv_fs_drv_t *, void *file, uint32_t position,
                      lv_fs_whence_t whence)
{
    if (file == nullptr) return LV_FS_RES_INV_PARAM;
    const int origin = whence == LV_FS_SEEK_CUR
                           ? SEEK_CUR
                           : (whence == LV_FS_SEEK_END ? SEEK_END : SEEK_SET);
    return fseek(static_cast<FILE *>(file), position, origin) == 0
               ? LV_FS_RES_OK : LV_FS_RES_FS_ERR;
}

lv_fs_res_t AssetTell(lv_fs_drv_t *, void *file, uint32_t *position)
{
    if (file == nullptr || position == nullptr) return LV_FS_RES_INV_PARAM;
    const long result = ftell(static_cast<FILE *>(file));
    if (result < 0) return LV_FS_RES_FS_ERR;
    *position = static_cast<uint32_t>(result);
    return LV_FS_RES_OK;
}

esp_err_t InitializeUiAssets()
{
    const esp_vfs_spiffs_conf_t configuration{
        .base_path = "/assets",
        .partition_label = "storage",
        .max_files = 2,
        .format_if_mount_failed = false,
    };
    esp_err_t result = esp_vfs_spiffs_register(&configuration);
    if (result != ESP_OK) return result;
    lv_fs_drv_init(&g_asset_fs_driver);
    g_asset_fs_driver.letter = 'A';
    g_asset_fs_driver.open_cb = AssetOpen;
    g_asset_fs_driver.close_cb = AssetClose;
    g_asset_fs_driver.read_cb = AssetRead;
    g_asset_fs_driver.seek_cb = AssetSeek;
    g_asset_fs_driver.tell_cb = AssetTell;
    lv_fs_drv_register(&g_asset_fs_driver);
    return esp_lv_decoder_init(&g_image_decoder);
}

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
    ESP_LOGI(TAG, "Starting profile: %s", BuildProfileName());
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
    if (Lvgl_lock(pdMS_TO_TICKS(1000)) == ESP_OK) {
        const esp_err_t assets_result = InitializeUiAssets();
        Lvgl_unlock();
        if (assets_result != ESP_OK) {
            ESP_LOGW(TAG, "UI wallpaper unavailable: %s",
                     esp_err_to_name(assets_result));
        }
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
