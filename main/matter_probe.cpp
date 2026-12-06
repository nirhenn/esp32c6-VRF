#include "matter_probe.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "esp_log.h"
#include "esp_matter.h"
#include "esp_matter_bridge.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <app/server/Server.h>
#include <platform/CHIPDeviceLayer.h>
#include <setup_payload/OnboardingCodesUtil.h>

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
std::atomic<MatterProbeState> g_state{MatterProbeState::kStarting};
std::atomic<uint8_t> g_fabric_count{0};
std::atomic<uint16_t> g_aggregator_endpoint{0};
std::array<std::atomic<uint16_t>, kPhase2ZoneCount> g_zone_endpoints = {};
std::atomic<bool> g_started{false};

using namespace esp_matter;

uint8_t CurrentFabricCount()
{
    const std::size_t count =
        chip::Server::GetInstance().GetFabricTable().FabricCount();
    return static_cast<uint8_t>(count > UINT8_MAX ? UINT8_MAX : count);
}

void RefreshOperationalState()
{
    const uint8_t fabric_count = CurrentFabricCount();
    g_fabric_count.store(fabric_count);
    g_state.store(fabric_count == 0 ? MatterProbeState::kCommissionable
                                   : MatterProbeState::kOperational);
}

esp_err_t FailStart(esp_err_t error)
{
    g_state.store(MatterProbeState::kFailed);
    return error;
}

esp_err_t RecoverBridgeMetadataAndRestart()
{
    {
        esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
        if (CurrentFabricCount() != 0) {
            ESP_LOGE(kTag,
                     "Refusing automatic bridge repair on a commissioned "
                     "Matter fabric");
            return ESP_ERR_INVALID_STATE;
        }
    }

    ESP_LOGE(kTag,
             "PHASE2_MATTER_BRIDGE_RECOVERY reason=endpoint_resume_failed "
             "scope=matter_allocator,matter_bridge_metadata "
             "preserve=zigbee,app");
    esp_err_t result = esp_matter_bridge::factory_reset();
    if (result == ESP_OK) {
        result = esp_matter::factory_reset();
    }
    if (result != ESP_OK) {
        ESP_LOGE(kTag, "Matter metadata recovery failed: %s",
                 esp_err_to_name(result));
        return result;
    }

    // The Matter allocator and bridge endpoint table must start from the same
    // generation. factory_reset schedules the reboot; the delay and explicit
    // restart are only a fallback if that scheduled work does not run.
    vTaskDelay(pdMS_TO_TICKS(2000));
    esp_restart();
    return ESP_ERR_INVALID_STATE;
}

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
            g_state.store(MatterProbeState::kPairing);
            ESP_LOGI(kTag, "PHASE2_MATTER_COMMISSION state=started");
            break;
        case chip::DeviceLayer::DeviceEventType::kCommissioningSessionStopped:
            RefreshOperationalState();
            ESP_LOGI(kTag, "PHASE2_MATTER_COMMISSION state=stopped fabrics=%u",
                     g_fabric_count.load());
            break;
        case chip::DeviceLayer::DeviceEventType::kCommissioningComplete:
            RefreshOperationalState();
            ESP_LOGI(kTag, "PHASE2_MATTER_COMMISSION state=complete fabrics=%u",
                     g_fabric_count.load());
            break;
        case chip::DeviceLayer::DeviceEventType::kFailSafeTimerExpired:
            RefreshOperationalState();
            ESP_LOGW(kTag, "PHASE2_MATTER_COMMISSION state=failed");
            break;
        case chip::DeviceLayer::DeviceEventType::kFabricCommitted:
        case chip::DeviceLayer::DeviceEventType::kFabricRemoved:
            RefreshOperationalState();
            ESP_LOGI(kTag, "PHASE2_MATTER_FABRICS count=%u",
                     g_fabric_count.load());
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
    g_state.store(MatterProbeState::kStarting);
    g_fabric_count.store(0);
    g_aggregator_endpoint.store(0);
    g_started.store(false);
    for (auto &endpoint : g_zone_endpoints) {
        endpoint.store(0);
    }

    node::config_t node_config;
    node_t *node = node::create(&node_config, AttributeUpdate, nullptr);
    if (node == nullptr) {
        return FailStart(ESP_ERR_NO_MEM);
    }

    endpoint::aggregator::config_t aggregator_config;
    endpoint_t *aggregator = endpoint::aggregator::create(
        node, &aggregator_config, ENDPOINT_FLAG_NONE, nullptr);
    if (aggregator == nullptr) {
        return FailStart(ESP_ERR_NO_MEM);
    }
    const uint16_t aggregator_id = endpoint::get_id(aggregator);
    g_aggregator_endpoint.store(aggregator_id);

    esp_err_t result = esp_matter::start(MatterEvent);
    if (result != ESP_OK) {
        return FailStart(result);
    }
    g_started.store(true);
    result = esp_matter_bridge::initialize(node, AddThermostatType);
    if (result != ESP_OK) {
        return FailStart(result);
    }

    std::array<uint16_t, MAX_BRIDGED_DEVICE_COUNT> saved_endpoints = {};
    result = esp_matter_bridge::get_bridged_endpoint_ids(saved_endpoints.data());
    if (result != ESP_OK) {
        return FailStart(result);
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
            // esp_matter::factory_reset() clears the dynamic endpoint
            // allocator. Firmware predating the coordinated reset retained
            // the bridge endpoint table, leaving the two stores inconsistent.
            // Repair both Matter-owned metadata stores and reboot once.
            return FailStart(RecoverBridgeMetadataAndRestart());
        }
        g_zones[index].matter_endpoint = endpoint::get_id(device->endpoint);
        g_zone_endpoints[index].store(g_zones[index].matter_endpoint);
        result = endpoint::enable(device->endpoint);
        if (result != ESP_OK) {
            return FailStart(result);
        }
        ESP_LOGI(kTag, "PHASE2_MATTER_ENDPOINT zone=%u endpoint=%u parent=%u",
                 static_cast<unsigned>(index + 1),
                 g_zones[index].matter_endpoint, aggregator_id);
    }

    if (xTaskCreate(ReportTask, "matter_report", 3072, nullptr, 3, nullptr) !=
        pdPASS) {
        return FailStart(ESP_ERR_NO_MEM);
    }
    bool commissionable = false;
    {
        // Matter has started its own task by this point. Protect the fabric
        // table read performed from the application startup task.
        esp_matter::lock::ScopedChipStackLock lock(portMAX_DELAY);
        RefreshOperationalState();
        commissionable = g_fabric_count.load() == 0;
    }
    ESP_LOGI(kTag, "PHASE2_MATTER_READY aggregator=%u zones=6", aggregator_id);
#if !CONFIG_APP_RELEASE_BUILD
    if (commissionable) {
        ESP_LOGW(kTag,
                 "PHASE2_MATTER_ONBOARDING_PRIVATE output=serial "
                 "do_not_publish=true");
        PrintOnboardingCodes(chip::RendezvousInformationFlags(
            chip::RendezvousInformationFlag::kBLE));
    }
#endif
    return ESP_OK;
}

MatterProbeSnapshot MatterProbe_GetSnapshot()
{
    MatterProbeSnapshot snapshot = {
        .state = g_state.load(),
        .fabric_count = g_fabric_count.load(),
        .aggregator_endpoint = g_aggregator_endpoint.load(),
        .zone_endpoints = {},
    };
    for (std::size_t index = 0; index < snapshot.zone_endpoints.size(); ++index) {
        snapshot.zone_endpoints[index] = g_zone_endpoints[index].load();
    }
    return snapshot;
}

esp_err_t MatterProbe_FactoryReset()
{
    if (!g_started.load() || !esp_matter::is_started()) {
        return ESP_ERR_INVALID_STATE;
    }

    // The allocator in Matter KVS and the bridge endpoint table are a single
    // consistency unit. Clear the bridge table first; esp_matter::factory_reset
    // then clears fabrics and Matter-managed Wi-Fi and schedules a reboot.
    // Zigbee and application NVS use separate namespaces and are preserved.
    ESP_LOGW(kTag,
             "PHASE2_MATTER_RESET "
             "scope=fabrics,matter_wifi,matter_bridge_metadata "
             "preserve=zigbee,app");
    g_state.store(MatterProbeState::kStarting);
    g_fabric_count.store(0);
    esp_err_t result = esp_matter_bridge::factory_reset();
    if (result == ESP_OK) {
        result = esp_matter::factory_reset();
    }
    if (result != ESP_OK) {
        g_state.store(MatterProbeState::kFailed);
    }
    return result;
}
