#include "hap_probe.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "hap.h"
#include "hap_apple_chars.h"
#include "hap_apple_servs.h"
#include "sdkconfig.h"

#include "simulated_zones.h"

namespace {

constexpr char kTag[] = "phase2_hap";

struct HapZoneContext {
    std::size_t index;
    std::array<char, 16> name;
    std::array<char, 20> serial;
};

std::array<HapZoneContext, kPhase2ZoneCount> g_zones = {};
EventGroupHandle_t g_start_events = nullptr;
constexpr EventBits_t kStartReady = BIT0;
constexpr EventBits_t kStartFailed = BIT1;

void FailStart()
{
    xEventGroupSetBits(g_start_events, kStartFailed);
}

bool ValidSetupCode(const char *code)
{
    if (code == nullptr || std::strlen(code) != 10 || code[3] != '-' ||
        code[6] != '-') {
        return false;
    }
    for (std::size_t index = 0; index < 10; ++index) {
        if (index == 3 || index == 6) {
            continue;
        }
        if (code[index] < '0' || code[index] > '9') {
            return false;
        }
    }
    constexpr const char *kProhibitedCodes[] = {
        "000-00-000", "111-11-111", "222-22-222", "333-33-333",
        "444-44-444", "555-55-555", "666-66-666", "777-77-777",
        "888-88-888", "999-99-999", "123-45-678", "876-54-321",
    };
    for (const char *prohibited : kProhibitedCodes) {
        if (std::strcmp(code, prohibited) == 0) {
            return false;
        }
    }
    return true;
}

bool ValidSetupId(const char *id)
{
    if (id == nullptr || std::strlen(id) != 4) {
        return false;
    }
    for (std::size_t index = 0; index < 4; ++index) {
        if (!((id[index] >= 'A' && id[index] <= 'Z') ||
              (id[index] >= '0' && id[index] <= '9'))) {
            return false;
        }
    }
    return true;
}

uint8_t HapTargetState(HvacMode mode)
{
    switch (mode) {
        case HvacMode::kHeat: return 1;
        case HvacMode::kCool: return 2;
        case HvacMode::kAuto: return 3;
        default: return 0;
    }
}

HvacMode HvacTargetState(uint8_t state)
{
    switch (state) {
        case 1: return HvacMode::kHeat;
        case 2: return HvacMode::kCool;
        case 3: return HvacMode::kAuto;
        default: return HvacMode::kOff;
    }
}

int Identify(hap_acc_t *)
{
    ESP_LOGI(kTag, "PHASE2_HAP_IDENTIFY");
    return HAP_SUCCESS;
}

int ThermostatWrite(hap_write_data_t writes[], int count, void *service_private,
                    void *)
{
    auto *context = static_cast<HapZoneContext *>(service_private);
    if (context == nullptr) {
        return HAP_FAIL;
    }
    for (int index = 0; index < count; ++index) {
        hap_write_data_t &write = writes[index];
        const char *uuid = hap_char_get_type_uuid(write.hc);
        bool accepted = false;
        SimulatedZone zone = {};
        if (uuid == nullptr ||
            !SimulatedZoneStore::Instance().Snapshot(context->index, &zone)) {
            *write.status = HAP_STATUS_RES_ABSENT;
            continue;
        }
        if (std::strcmp(uuid, HAP_CHAR_UUID_TARGET_TEMPERATURE) == 0 &&
            std::isfinite(write.val.f) && write.val.f >= 16.0F &&
            write.val.f <= 30.0F) {
            const int16_t target = static_cast<int16_t>(std::lround(write.val.f * 100.0F));
            if (zone.mode == HvacMode::kHeat) {
                accepted = target <= zone.cooling_setpoint_centi_c - 200 &&
                           SimulatedZoneStore::Instance().SetHeatingSetpoint(
                               zone.zigbee_endpoint, target);
            } else if (zone.mode == HvacMode::kOff ||
                       zone.mode == HvacMode::kCool) {
                accepted = target >= zone.heating_setpoint_centi_c + 200 &&
                           SimulatedZoneStore::Instance().SetCoolingSetpoint(
                               zone.zigbee_endpoint, target);
            }
        } else if (std::strcmp(
                       uuid, HAP_CHAR_UUID_TARGET_HEATING_COOLING_STATE) == 0 &&
                   write.val.u <= 3) {
            accepted = SimulatedZoneStore::Instance().SetMode(
                zone.zigbee_endpoint,
                HvacTargetState(static_cast<uint8_t>(write.val.u)));
        } else if (std::strcmp(
                       uuid, HAP_CHAR_UUID_TEMPERATURE_DISPLAY_UNITS) == 0 &&
                   write.val.u == 0) {
            accepted = true;
        }

        *write.status = accepted ? HAP_STATUS_SUCCESS : HAP_STATUS_VAL_INVALID;
        if (accepted) {
            hap_char_update_val(write.hc, &write.val);
        }
        ESP_LOGI(kTag,
                 "PHASE2_HAP_WRITE zone=%u characteristic=%s accepted=%s",
                 static_cast<unsigned>(context->index + 1), uuid,
                 accepted ? "true" : "false");
    }
    return HAP_SUCCESS;
}

void HapTask(void *)
{
    hap_set_setup_code(CONFIG_APP_HAP_SETUP_CODE);
    if (hap_set_setup_id(CONFIG_APP_HAP_SETUP_ID) != HAP_SUCCESS ||
        hap_init(HAP_TRANSPORT_WIFI) != HAP_SUCCESS) {
        ESP_LOGE(kTag, "HAP initialization failed");
        FailStart();
        vTaskDelete(nullptr);
        return;
    }

    hap_acc_cfg_t bridge_config = {
        .name = const_cast<char *>("ESP32C6 VRF Bridge"),
        .model = const_cast<char *>("ESP32C6-VRF"),
        .manufacturer = const_cast<char *>("NirHenn"),
        .serial_num = const_cast<char *>("ESP32C6-VRF-BRIDGE"),
        .fw_rev = const_cast<char *>("0.2.0"),
        .hw_rev = nullptr,
        .pv = const_cast<char *>("1.1"),
        .cid = HAP_CID_BRIDGE,
        .identify_routine = Identify,
    };
    hap_acc_t *bridge = hap_acc_create(&bridge_config);
    if (bridge == nullptr) {
        ESP_LOGE(kTag, "Failed to create HAP bridge");
        FailStart();
        vTaskDelete(nullptr);
        return;
    }
    const uint8_t product_data[] = {'E', 'S', 'P', '3', '2', 'C', '6', 'V'};
    if (hap_acc_add_product_data(bridge, const_cast<uint8_t *>(product_data),
                                 sizeof(product_data)) != HAP_SUCCESS ||
        hap_acc_add_wifi_transport_service(bridge, 0) != ESP_OK) {
        ESP_LOGE(kTag, "Failed to configure HAP bridge services");
        hap_delete_all_accessories();
        FailStart();
        vTaskDelete(nullptr);
        return;
    }
    hap_add_accessory(bridge);

    for (std::size_t index = 0; index < kPhase2ZoneCount; ++index) {
        SimulatedZone zone = {};
        if (!SimulatedZoneStore::Instance().Snapshot(index, &zone)) {
            ESP_LOGE(kTag, "Missing simulated zone %u",
                     static_cast<unsigned>(index + 1));
            hap_delete_all_accessories();
            FailStart();
            vTaskDelete(nullptr);
            return;
        }
        HapZoneContext &context = g_zones[index];
        context.index = index;
        std::snprintf(context.name.data(), context.name.size(), "VRF Zone %u",
                      static_cast<unsigned>(index + 1));
        std::snprintf(context.serial.data(), context.serial.size(),
                      "ESP32C6-VRF-Z%u", static_cast<unsigned>(index + 1));

        hap_acc_cfg_t accessory_config = {
            .name = context.name.data(),
            .model = const_cast<char *>("ESP32C6-VRF-ZONE"),
            .manufacturer = const_cast<char *>("NirHenn"),
            .serial_num = context.serial.data(),
            .fw_rev = const_cast<char *>("0.2.0"),
            .hw_rev = nullptr,
            .pv = const_cast<char *>("1.1"),
            .cid = HAP_CID_THERMOSTAT,
            .identify_routine = Identify,
        };
        hap_acc_t *accessory = hap_acc_create(&accessory_config);
        if (accessory == nullptr) {
            ESP_LOGE(kTag, "Failed to create HAP zone %u",
                     static_cast<unsigned>(index + 1));
            hap_delete_all_accessories();
            FailStart();
            vTaskDelete(nullptr);
            return;
        }
        hap_serv_t *service = hap_serv_thermostat_create(
            0, HapTargetState(zone.mode), zone.local_temperature_centi_c / 100.0F,
            zone.cooling_setpoint_centi_c / 100.0F, 0);
        if (service == nullptr) {
            ESP_LOGE(kTag, "Failed to create thermostat service %u",
                     static_cast<unsigned>(index + 1));
            hap_acc_delete(accessory);
            hap_delete_all_accessories();
            FailStart();
            vTaskDelete(nullptr);
            return;
        }
        hap_char_t *name = hap_char_name_create(context.name.data());
        if (name == nullptr) {
            ESP_LOGE(kTag, "Failed to configure HAP zone %u",
                     static_cast<unsigned>(index + 1));
            hap_serv_delete(service);
            hap_acc_delete(accessory);
            hap_delete_all_accessories();
            FailStart();
            vTaskDelete(nullptr);
            return;
        }
        if (hap_serv_add_char(service, name) != HAP_SUCCESS) {
            ESP_LOGE(kTag, "Failed to add HAP zone name %u",
                     static_cast<unsigned>(index + 1));
            hap_char_delete(name);
            hap_serv_delete(service);
            hap_acc_delete(accessory);
            hap_delete_all_accessories();
            FailStart();
            vTaskDelete(nullptr);
            return;
        }
        if (hap_acc_add_serv(accessory, service) != HAP_SUCCESS) {
            ESP_LOGE(kTag, "Failed to add HAP zone service %u",
                     static_cast<unsigned>(index + 1));
            hap_serv_delete(service);
            hap_acc_delete(accessory);
            hap_delete_all_accessories();
            FailStart();
            vTaskDelete(nullptr);
            return;
        }
        hap_serv_set_priv(service, &context);
        hap_serv_set_write_cb(service, ThermostatWrite);
        hap_add_bridged_accessory(accessory,
                                  hap_get_unique_aid(context.serial.data()));
        ESP_LOGI(kTag, "PHASE2_HAP_ACCESSORY zone=%u aid=%u",
                 static_cast<unsigned>(index + 1),
                 hap_get_unique_aid(context.serial.data()));
    }

    const int result = hap_start();
    if (result == HAP_SUCCESS) {
        ESP_LOGI(kTag, "PHASE2_HAP_READY zones=6 result=%d", result);
        xEventGroupSetBits(g_start_events, kStartReady);
    } else {
        ESP_LOGE(kTag, "PHASE2_HAP_START_FAILED result=%d", result);
        FailStart();
    }
    vTaskDelete(nullptr);
}

}  // namespace

esp_err_t HapProbe_Start()
{
    if (!ValidSetupCode(CONFIG_APP_HAP_SETUP_CODE) ||
        !ValidSetupId(CONFIG_APP_HAP_SETUP_ID)) {
        ESP_LOGE(kTag,
                 "HAP setup credentials are missing or invalid; configure them "
                 "only in the ignored profile sdkconfig");
        return ESP_ERR_INVALID_STATE;
    }
    if (g_start_events == nullptr) {
        g_start_events = xEventGroupCreate();
        if (g_start_events == nullptr) {
            return ESP_ERR_NO_MEM;
        }
    }
    xEventGroupClearBits(g_start_events, kStartReady | kStartFailed);
    if (xTaskCreate(HapTask, "hap_probe", 6144, nullptr, 3, nullptr) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    const EventBits_t result = xEventGroupWaitBits(
        g_start_events, kStartReady | kStartFailed, pdTRUE, pdFALSE,
        pdMS_TO_TICKS(30000));
    if ((result & kStartReady) != 0) {
        return ESP_OK;
    }
    return (result & kStartFailed) != 0 ? ESP_FAIL : ESP_ERR_TIMEOUT;
}
