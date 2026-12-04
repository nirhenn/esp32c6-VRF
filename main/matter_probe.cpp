#include "matter_probe.h"

#include <array>
#include <cstddef>
#include <cstdint>

#include "esp_log.h"
#include "esp_matter.h"
#include "esp_matter_bridge.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <platform/CHIPDeviceLayer.h>

#include "simulated_zones.h"

namespace {

constexpr char kTag[] = "phase2_matter";
constexpr uint32_t kThermostatCluster = 0x0201;
constexpr uint32_t kLocalTemperatureAttribute = 0x0000;
constexpr uint32_t kCoolingSetpointAttribute = 0x0011;
constexpr uint32_t kHeatingSetpointAttribute = 0x0012;
constexpr uint32_t kSystemModeAttribute = 0x001C;
constexpr int16_t kMinimumDeadband = 200;

struct ZoneContext {
    std::size_t index;
    uint16_t matter_endpoint;
};

std::array<ZoneContext, kPhase2ZoneCount> g_zones = {};

using namespace esp_matter;

esp_err_t AttributeUpdate(attribute::callback_type_t type, uint16_t endpoint_id,
                          uint32_t cluster_id, uint32_t attribute_id,
                          esp_matter_attr_val_t *value, void *private_data)
{
    if (type != attribute::PRE_UPDATE || cluster_id != kThermostatCluster) {
        return ESP_OK;
    }
    if (private_data == nullptr || value == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }

    auto *context = static_cast<ZoneContext *>(private_data);
    SimulatedZone current = {};
    if (!SimulatedZoneStore::Instance().Snapshot(context->index, &current) ||
        context->matter_endpoint != endpoint_id) {
        return ESP_ERR_INVALID_STATE;
    }

    bool accepted = false;
    int32_t raw_value = 0;
    if (attribute_id == kCoolingSetpointAttribute &&
        value->type == ESP_MATTER_VAL_TYPE_INT16) {
        raw_value = value->val.i16;
        accepted = raw_value >= current.heating_setpoint_centi_c + kMinimumDeadband &&
                   SimulatedZoneStore::Instance().SetCoolingSetpoint(
                       current.zigbee_endpoint, value->val.i16);
    } else if (attribute_id == kHeatingSetpointAttribute &&
               value->type == ESP_MATTER_VAL_TYPE_INT16) {
        raw_value = value->val.i16;
        accepted = raw_value <= current.cooling_setpoint_centi_c - kMinimumDeadband &&
                   SimulatedZoneStore::Instance().SetHeatingSetpoint(
                       current.zigbee_endpoint, value->val.i16);
    } else if (attribute_id == kSystemModeAttribute &&
               value->type == ESP_MATTER_VAL_TYPE_ENUM8) {
        raw_value = value->val.u8;
        accepted = SimulatedZoneStore::Instance().SetMode(
            current.zigbee_endpoint, static_cast<HvacMode>(value->val.u8));
    } else {
        return ESP_ERR_NOT_SUPPORTED;
    }

    ESP_LOGI(kTag,
             "PHASE2_MATTER_WRITE endpoint=%u zone=%u cluster=0x%04lx "
             "attribute=0x%04lx value=%ld accepted=%s",
             endpoint_id, static_cast<unsigned>(context->index + 1),
             static_cast<unsigned long>(cluster_id),
             static_cast<unsigned long>(attribute_id), static_cast<long>(raw_value),
             accepted ? "true" : "false");
    return accepted ? ESP_OK : ESP_ERR_INVALID_ARG;
}

esp_err_t AddThermostatType(endpoint_t *endpoint, uint32_t device_type,
                            void *private_data)
{
    if (device_type != ESP_MATTER_THERMOSTAT_DEVICE_TYPE_ID ||
        private_data == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    auto *context = static_cast<ZoneContext *>(private_data);
    SimulatedZone zone = {};
    if (!SimulatedZoneStore::Instance().Snapshot(context->index, &zone)) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_matter::endpoint::thermostat::config_t config;
    config.thermostat.local_temperature = zone.local_temperature_centi_c;
    config.thermostat.system_mode = static_cast<uint8_t>(zone.mode);
    config.thermostat.features.heating.occupied_heating_setpoint =
        zone.heating_setpoint_centi_c;
    config.thermostat.features.cooling.occupied_cooling_setpoint =
        zone.cooling_setpoint_centi_c;
    config.thermostat.features.auto_mode.min_setpoint_dead_band = 2;
    config.thermostat.feature_flags =
        cluster::thermostat::feature::heating::get_id() |
        cluster::thermostat::feature::cooling::get_id() |
        cluster::thermostat::feature::auto_mode::get_id();
    return esp_matter::endpoint::thermostat::add(endpoint, &config);
}

void MatterEvent(const ChipDeviceEvent *event, intptr_t)
{
    switch (event->Type) {
        case chip::DeviceLayer::DeviceEventType::kCommissioningSessionStarted:
            ESP_LOGI(kTag, "PHASE2_MATTER_COMMISSION state=started");
            break;
        case chip::DeviceLayer::DeviceEventType::kCommissioningComplete:
            ESP_LOGI(kTag, "PHASE2_MATTER_COMMISSION state=complete");
            break;
        case chip::DeviceLayer::DeviceEventType::kFailSafeTimerExpired:
            ESP_LOGW(kTag, "PHASE2_MATTER_COMMISSION state=failed");
            break;
        case chip::DeviceLayer::DeviceEventType::kBLEDeinitialized:
            ESP_LOGI(kTag, "PHASE2_MATTER_BLE state=released");
            break;
        default:
            break;
    }
}

void ReportTask(void *)
{
    bool warming = true;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(60000));
        for (const ZoneContext &context : g_zones) {
            SimulatedZone zone = {};
            if (context.matter_endpoint == 0 ||
                !SimulatedZoneStore::Instance().Snapshot(context.index, &zone)) {
                continue;
            }
            const int16_t next = static_cast<int16_t>(
                zone.local_temperature_centi_c + (warming ? 5 : -5));
            if (!SimulatedZoneStore::Instance().SetLocalTemperature(
                    zone.zigbee_endpoint, next)) {
                continue;
            }
            chip::DeviceLayer::SystemLayer().ScheduleLambda(
                [endpoint = context.matter_endpoint,
                 zigbee_endpoint = zone.zigbee_endpoint,
                 previous = zone.local_temperature_centi_c, next]() {
                    esp_matter_attr_val_t value = esp_matter_nullable_int16(next);
                    // This is a device-originated report, not a controller write.
                    // report() updates the Matter database without invoking the
                    // PRE_UPDATE authorization callback used for remote writes.
                    const esp_err_t result = attribute::report(
                        endpoint, kThermostatCluster,
                        kLocalTemperatureAttribute, &value);
                    if (result != ESP_OK) {
                        SimulatedZoneStore::Instance().SetLocalTemperature(
                            zigbee_endpoint, previous);
                    }
                    ESP_LOGI(kTag,
                             "PHASE2_MATTER_REPORT endpoint=%u attribute=0x0000 "
                             "value=%d result=%s",
                             endpoint, next, esp_err_to_name(result));
                });
        }
        warming = !warming;
    }
}

}  // namespace

esp_err_t MatterProbe_Start()
{
    node::config_t node_config;
    node_t *node = node::create(&node_config, AttributeUpdate, nullptr);
    if (node == nullptr) {
        return ESP_ERR_NO_MEM;
    }

    endpoint::aggregator::config_t aggregator_config;
    endpoint_t *aggregator = endpoint::aggregator::create(
        node, &aggregator_config, ENDPOINT_FLAG_NONE, nullptr);
    if (aggregator == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    const uint16_t aggregator_id = endpoint::get_id(aggregator);

    esp_err_t result = esp_matter::start(MatterEvent);
    if (result != ESP_OK) {
        return result;
    }
    result = esp_matter_bridge::initialize(node, AddThermostatType);
    if (result != ESP_OK) {
        return result;
    }

    std::array<uint16_t, MAX_BRIDGED_DEVICE_COUNT> saved_endpoints = {};
    result = esp_matter_bridge::get_bridged_endpoint_ids(saved_endpoints.data());
    if (result != ESP_OK) {
        return result;
    }

    for (std::size_t index = 0; index < kPhase2ZoneCount; ++index) {
        g_zones[index] = {.index = index, .matter_endpoint = 0};
        esp_matter_bridge::device_t *device = nullptr;
        if (saved_endpoints[index] != chip::kInvalidEndpointId) {
            device = esp_matter_bridge::resume_device(
                node, saved_endpoints[index], &g_zones[index]);
        } else {
            device = esp_matter_bridge::create_device(
                node, aggregator_id, ESP_MATTER_THERMOSTAT_DEVICE_TYPE_ID,
                &g_zones[index]);
        }
        if (device == nullptr) {
            return ESP_ERR_NO_MEM;
        }
        g_zones[index].matter_endpoint = endpoint::get_id(device->endpoint);
        result = endpoint::enable(device->endpoint);
        if (result != ESP_OK) {
            return result;
        }
        ESP_LOGI(kTag, "PHASE2_MATTER_ENDPOINT zone=%u endpoint=%u parent=%u",
                 static_cast<unsigned>(index + 1),
                 g_zones[index].matter_endpoint, aggregator_id);
    }

    if (xTaskCreate(ReportTask, "matter_report", 4096, nullptr, 3, nullptr) !=
        pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(kTag, "PHASE2_MATTER_READY aggregator=%u zones=6", aggregator_id);
    return ESP_OK;
}
