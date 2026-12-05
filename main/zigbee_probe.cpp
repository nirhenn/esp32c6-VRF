#include "zigbee_probe.h"

#include <atomic>
#include <cstdint>

#include "esp_check.h"
#include "esp_coexist.h"
#include "esp_log.h"
#include "esp_zigbee.h"
#include "ezbee/zha.h"
#include "freertos/event_groups.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "simulated_zones.h"

namespace {

constexpr char kTag[] = "phase2_zigbee";
constexpr uint32_t kAllPrimaryChannels = 0x07FFF800U;
constexpr uint32_t kNoSecondaryChannels = 0U;
constexpr uint32_t kKeepAliveMs = 4000;
constexpr uint16_t kCoordinatorShortAddress = 0x0000;
constexpr uint8_t kCoordinatorEndpoint = 1;
constexpr int16_t kMinimumHeatSetpoint = 1600;
constexpr int16_t kMaximumHeatSetpoint = 2800;
constexpr int16_t kMinimumCoolSetpoint = 1800;
constexpr int16_t kMaximumCoolSetpoint = 3000;
constexpr int16_t kMinimumDeadband = 200;
constexpr uint8_t kManufacturerName[] = {7, 'N', 'i', 'r', 'H', 'e', 'n', 'n'};
constexpr uint8_t kModelIdentifier[] = {
    16, 'E', 'S', 'P', '3', '2', 'C', '6', '-', 'V', 'R', 'F', '-', 'Z', 'O', 'N', 'E'};
constexpr uint8_t kZoneLabels[kPhase2ZoneCount][7] = {
    {6, 'Z', 'o', 'n', 'e', ' ', '1'},
    {6, 'Z', 'o', 'n', 'e', ' ', '2'},
    {6, 'Z', 'o', 'n', 'e', ' ', '3'},
    {6, 'Z', 'o', 'n', 'e', ' ', '4'},
    {6, 'Z', 'o', 'n', 'e', ' ', '5'},
    {6, 'Z', 'o', 'n', 'e', ' ', '6'},
};

std::atomic<bool> g_started{false};
std::atomic<bool> g_factory_new{false};
std::atomic<bool> g_joined{false};
std::atomic<bool> g_steering{false};
std::atomic<ZigbeeProbeState> g_state{ZigbeeProbeState::kStarting};
std::atomic<uint8_t> g_channel{0};
std::atomic<uint16_t> g_pan_id{0xFFFF};
std::atomic<uint16_t> g_short_address{0xFFFF};
EventGroupHandle_t g_start_events = nullptr;
constexpr EventBits_t kStartReady = BIT0;
constexpr EventBits_t kStartFailed = BIT1;

esp_zigbee_config_t MakeStackConfig()
{
    esp_zigbee_config_t config = {};
    config.device_config.device_type = EZB_NWK_DEVICE_TYPE_END_DEVICE;
    config.device_config.install_code_policy = false;
    config.device_config.zed_config.ed_timeout = EZB_NWK_ED_TIMEOUT_64MIN;
    config.device_config.zed_config.keep_alive = kKeepAliveMs;
    config.platform_config.storage_partition_name = "nvs";
    config.platform_config.radio_config.radio_mode = ESP_ZIGBEE_RADIO_MODE_NATIVE;
    return config;
}

void LogWrite(uint8_t endpoint, uint16_t cluster, uint16_t attribute,
              int32_t value, bool accepted)
{
    ESP_LOGI(kTag,
             "PHASE2_ZB_WRITE endpoint=%u cluster=0x%04x attribute=0x%04x "
             "value=%ld accepted=%s",
             endpoint, cluster, attribute, static_cast<long>(value),
             accepted ? "true" : "false");
}

bool HandleThermostatWrite(ezb_zcl_set_attr_value_message_t *message)
{
    const auto &attribute = message->in.attribute;
    SimulatedZone current = {};
    if (!SimulatedZoneStore::Instance().SnapshotForEndpoint(message->info.dst_ep,
                                                             &current)) {
        message->out.result = EZB_ZCL_STATUS_INVALID_FIELD;
        return true;
    }

    bool accepted = false;
    int32_t value = 0;
    if (attribute.id == EZB_ZCL_ATTR_THERMOSTAT_OCCUPIED_COOLING_SETPOINT_ID) {
        if (attribute.data.type != EZB_ZCL_ATTR_TYPE_INT16 ||
            attribute.data.size != sizeof(int16_t) ||
            attribute.data.value == nullptr) {
            message->out.result = EZB_ZCL_STATUS_INVALID_TYPE;
            return true;
        }
        value = *static_cast<int16_t *>(attribute.data.value);
        accepted = value >= kMinimumCoolSetpoint &&
                   value <= kMaximumCoolSetpoint &&
                   value >= current.heating_setpoint_centi_c + kMinimumDeadband &&
                   SimulatedZoneStore::Instance().SetCoolingSetpoint(
                       message->info.dst_ep, static_cast<int16_t>(value));
    } else if (attribute.id == EZB_ZCL_ATTR_THERMOSTAT_OCCUPIED_HEATING_SETPOINT_ID) {
        if (attribute.data.type != EZB_ZCL_ATTR_TYPE_INT16 ||
            attribute.data.size != sizeof(int16_t) ||
            attribute.data.value == nullptr) {
            message->out.result = EZB_ZCL_STATUS_INVALID_TYPE;
            return true;
        }
        value = *static_cast<int16_t *>(attribute.data.value);
        accepted = value >= kMinimumHeatSetpoint &&
                   value <= kMaximumHeatSetpoint &&
                   value <= current.cooling_setpoint_centi_c - kMinimumDeadband &&
                   SimulatedZoneStore::Instance().SetHeatingSetpoint(
                       message->info.dst_ep, static_cast<int16_t>(value));
    } else if (attribute.id == EZB_ZCL_ATTR_THERMOSTAT_SYSTEM_MODE_ID) {
        if (attribute.data.type != EZB_ZCL_ATTR_TYPE_ENUM8 ||
            attribute.data.size != sizeof(uint8_t) ||
            attribute.data.value == nullptr) {
            message->out.result = EZB_ZCL_STATUS_INVALID_TYPE;
            return true;
        }
        value = *static_cast<uint8_t *>(attribute.data.value);
        accepted = SimulatedZoneStore::Instance().SetMode(
            message->info.dst_ep, static_cast<HvacMode>(value));
    } else {
        message->out.result = EZB_ZCL_STATUS_UNSUP_ATTRIB;
        return true;
    }

    message->out.result = accepted ? EZB_ZCL_STATUS_SUCCESS
                                   : EZB_ZCL_STATUS_INVALID_VALUE;
    LogWrite(message->info.dst_ep, message->info.cluster_id, attribute.id,
             value, accepted);
    return true;
}

bool HandleFanWrite(ezb_zcl_set_attr_value_message_t *message)
{
    const auto &attribute = message->in.attribute;
    if (attribute.id != EZB_ZCL_ATTR_FAN_CONTROL_FAN_MODE_ID) {
        message->out.result = EZB_ZCL_STATUS_UNSUP_ATTRIB;
        return true;
    }
    if (attribute.data.type != EZB_ZCL_ATTR_TYPE_ENUM8 ||
        attribute.data.size != sizeof(uint8_t) || attribute.data.value == nullptr) {
        message->out.result = EZB_ZCL_STATUS_INVALID_TYPE;
        return true;
    }

    const uint8_t value = *static_cast<uint8_t *>(attribute.data.value);
    const bool accepted = SimulatedZoneStore::Instance().SetFanMode(
        message->info.dst_ep, static_cast<FanMode>(value));
    message->out.result = accepted ? EZB_ZCL_STATUS_SUCCESS
                                   : EZB_ZCL_STATUS_INVALID_VALUE;
    LogWrite(message->info.dst_ep, message->info.cluster_id, attribute.id,
             value, accepted);
    return true;
}

void SetAttributeHandler(ezb_zcl_set_attr_value_message_t *message)
{
    if (message == nullptr || message->info.status != EZB_ZCL_STATUS_SUCCESS ||
        message->info.cluster_role != EZB_ZCL_CLUSTER_SERVER) {
        return;
    }

    bool handled = false;
    if (message->info.cluster_id == EZB_ZCL_CLUSTER_ID_THERMOSTAT) {
        handled = HandleThermostatWrite(message);
    } else if (message->info.cluster_id == EZB_ZCL_CLUSTER_ID_FAN_CONTROL) {
        handled = HandleFanWrite(message);
    }
    if (!handled) {
        message->out.result = EZB_ZCL_STATUS_UNSUPPORTED_CLUSTER;
        ESP_LOGW(kTag,
                 "PHASE2_ZB_WRITE_UNHANDLED endpoint=%u cluster=0x%04x "
                 "attribute=0x%04x type=0x%02x size=%u",
                 message->info.dst_ep, message->info.cluster_id,
                 message->in.attribute.id, message->in.attribute.data.type,
                 message->in.attribute.data.size);
    }
}

void CoreActionHandler(ezb_zcl_core_action_callback_id_t callback_id,
                       void *message)
{
    if (callback_id == EZB_ZCL_CORE_SET_ATTR_VALUE_CB_ID) {
        SetAttributeHandler(static_cast<ezb_zcl_set_attr_value_message_t *>(message));
    }
}

esp_err_t AddZoneEndpoint(ezb_af_device_desc_t device, std::size_t index)
{
    SimulatedZone zone = {};
    ESP_RETURN_ON_FALSE(SimulatedZoneStore::Instance().Snapshot(index, &zone),
                        ESP_ERR_INVALID_STATE, kTag, "Missing simulated zone");

    ezb_zha_thermostat_config_t thermostat = EZB_ZHA_THERMOSTAT_CONFIG();
    thermostat.basic_cfg.power_source = EZB_ZCL_BASIC_POWER_SOURCE_SINGLE_PHASE_MAINS;
    thermostat.thermostat_cfg.local_temperature = zone.local_temperature_centi_c;
    thermostat.thermostat_cfg.control_sequence_of_operation =
        EZB_ZCL_THERMOSTAT_CONTROL_SEQUENCE_OF_OPERATION_COOLING_AND_HEATING4_PIPES;
    thermostat.thermostat_cfg.system_mode = static_cast<uint8_t>(zone.mode);

    ezb_af_ep_desc_t endpoint =
        ezb_zha_create_thermostat(zone.zigbee_endpoint, &thermostat);
    ESP_RETURN_ON_FALSE(endpoint != EZB_INVALID_AF_EP_DESC, ESP_ERR_NO_MEM,
                        kTag, "Failed to create endpoint %u", zone.zigbee_endpoint);

    ezb_zcl_cluster_desc_t basic = ezb_af_endpoint_get_cluster_desc(
        endpoint, EZB_ZCL_CLUSTER_ID_BASIC, EZB_ZCL_CLUSTER_SERVER);
    ESP_RETURN_ON_ERROR(esp_zigbee_err_to_esp(ezb_zcl_basic_cluster_desc_add_attr(
                            basic, EZB_ZCL_ATTR_BASIC_MANUFACTURER_NAME_ID,
                            const_cast<uint8_t *>(kManufacturerName))),
                        kTag, "Manufacturer attribute failed");
    ESP_RETURN_ON_ERROR(esp_zigbee_err_to_esp(ezb_zcl_basic_cluster_desc_add_attr(
                            basic, EZB_ZCL_ATTR_BASIC_MODEL_IDENTIFIER_ID,
                            const_cast<uint8_t *>(kModelIdentifier))),
                        kTag, "Model attribute failed");
    ESP_RETURN_ON_ERROR(esp_zigbee_err_to_esp(ezb_zcl_basic_cluster_desc_add_attr(
                            basic, EZB_ZCL_ATTR_BASIC_PRODUCT_LABEL_ID,
                            const_cast<uint8_t *>(kZoneLabels[index]))),
                        kTag, "Zone label attribute failed");

    ezb_zcl_cluster_desc_t thermostat_cluster = ezb_af_endpoint_get_cluster_desc(
        endpoint, EZB_ZCL_CLUSTER_ID_THERMOSTAT, EZB_ZCL_CLUSTER_SERVER);
    ESP_RETURN_ON_ERROR(esp_zigbee_err_to_esp(ezb_zcl_thermostat_cluster_desc_add_attr(
                            thermostat_cluster,
                            EZB_ZCL_ATTR_THERMOSTAT_OCCUPIED_COOLING_SETPOINT_ID,
                            &zone.cooling_setpoint_centi_c)),
                        kTag, "Cooling setpoint attribute failed");
    ESP_RETURN_ON_ERROR(esp_zigbee_err_to_esp(ezb_zcl_thermostat_cluster_desc_add_attr(
                            thermostat_cluster,
                            EZB_ZCL_ATTR_THERMOSTAT_OCCUPIED_HEATING_SETPOINT_ID,
                            &zone.heating_setpoint_centi_c)),
                        kTag, "Heating setpoint attribute failed");
    ESP_RETURN_ON_ERROR(esp_zigbee_err_to_esp(ezb_zcl_thermostat_cluster_desc_add_attr(
                            thermostat_cluster,
                            EZB_ZCL_ATTR_THERMOSTAT_MIN_HEAT_SETPOINT_LIMIT_ID,
                            const_cast<int16_t *>(&kMinimumHeatSetpoint))),
                        kTag, "Minimum heat setpoint attribute failed");
    ESP_RETURN_ON_ERROR(esp_zigbee_err_to_esp(ezb_zcl_thermostat_cluster_desc_add_attr(
                            thermostat_cluster,
                            EZB_ZCL_ATTR_THERMOSTAT_MAX_HEAT_SETPOINT_LIMIT_ID,
                            const_cast<int16_t *>(&kMaximumHeatSetpoint))),
                        kTag, "Maximum heat setpoint attribute failed");
    ESP_RETURN_ON_ERROR(esp_zigbee_err_to_esp(ezb_zcl_thermostat_cluster_desc_add_attr(
                            thermostat_cluster,
                            EZB_ZCL_ATTR_THERMOSTAT_MIN_COOL_SETPOINT_LIMIT_ID,
                            const_cast<int16_t *>(&kMinimumCoolSetpoint))),
                        kTag, "Minimum cool setpoint attribute failed");
    ESP_RETURN_ON_ERROR(esp_zigbee_err_to_esp(ezb_zcl_thermostat_cluster_desc_add_attr(
                            thermostat_cluster,
                            EZB_ZCL_ATTR_THERMOSTAT_MAX_COOL_SETPOINT_LIMIT_ID,
                            const_cast<int16_t *>(&kMaximumCoolSetpoint))),
                        kTag, "Maximum cool setpoint attribute failed");

    ezb_zcl_fan_control_cluster_server_config_t fan = {};
    fan.fan_mode = static_cast<uint8_t>(zone.fan_mode);
    fan.fan_mode_sequence =
        EZB_ZCL_FAN_CONTROL_FAN_MODE_SEQUENCE_LOW_MED_HIGH_AUTO;
    ESP_RETURN_ON_ERROR(esp_zigbee_err_to_esp(ezb_af_endpoint_add_cluster_desc(
                            endpoint, ezb_zcl_fan_control_create_cluster_desc(
                                          &fan, EZB_ZCL_CLUSTER_SERVER))),
                        kTag, "Fan cluster failed");

    ezb_zcl_thermostat_ui_config_cluster_server_config_t ui = {};
    ui.temperature_display_mode =
        EZB_ZCL_THERMOSTAT_UI_CONFIG_TEMPERATURE_DISPLAY_MODE_CELSIUS;
    ui.keypad_lockout = EZB_ZCL_THERMOSTAT_UI_CONFIG_KEYPAD_LOCKOUT_NONE;
    ESP_RETURN_ON_ERROR(esp_zigbee_err_to_esp(ezb_af_endpoint_add_cluster_desc(
                            endpoint,
                            ezb_zcl_thermostat_ui_config_create_cluster_desc(
                                &ui, EZB_ZCL_CLUSTER_SERVER))),
                        kTag, "Thermostat UI cluster failed");

    ESP_RETURN_ON_ERROR(esp_zigbee_err_to_esp(
                            ezb_af_device_add_endpoint_desc(device, endpoint)),
                        kTag, "Endpoint registration failed");
    ESP_LOGI(kTag,
             "PHASE2_ZB_ENDPOINT endpoint=%u zone=%u clusters=0000,0003,0201,0202,0204",
             zone.zigbee_endpoint, static_cast<unsigned>(index + 1));
    return ESP_OK;
}

esp_err_t RegisterDevice()
{
    ezb_af_device_desc_t device = ezb_af_create_device_desc();
    ESP_RETURN_ON_FALSE(device != EZB_INVALID_AF_DEVICE_DESC, ESP_ERR_NO_MEM,
                        kTag, "Failed to allocate Zigbee device");
    for (std::size_t index = 0; index < kPhase2ZoneCount; ++index) {
        ESP_RETURN_ON_ERROR(AddZoneEndpoint(device, index), kTag,
                            "Failed to add zone %u", static_cast<unsigned>(index + 1));
    }
    ESP_RETURN_ON_ERROR(
        esp_zigbee_err_to_esp(ezb_af_device_desc_register(device)), kTag,
        "Failed to register Zigbee device");
    ezb_zcl_core_action_handler_register(CoreActionHandler);
    return ESP_OK;
}

bool AppSignalHandler(const ezb_app_signal_t *signal)
{
    const ezb_app_signal_type_t type = ezb_app_signal_get_type(signal);
    switch (type) {
        case EZB_ZDO_SIGNAL_SKIP_STARTUP:
            ESP_LOGI(kTag, "PHASE2_ZB_STATE state=initializing");
            ezb_bdb_start_top_level_commissioning(EZB_BDB_MODE_INITIALIZATION);
            break;
        case EZB_BDB_SIGNAL_DEVICE_FIRST_START:
        case EZB_BDB_SIGNAL_DEVICE_REBOOT: {
            const auto status = *static_cast<const ezb_bdb_comm_status_t *>(
                ezb_app_signal_get_params(signal));
            if (status == EZB_BDB_STATUS_SUCCESS) {
                g_steering.store(false);
                const bool factory_new = ezb_bdb_is_factory_new();
                g_factory_new.store(factory_new);
                g_joined.store(!factory_new);
                g_state.store(factory_new ? ZigbeeProbeState::kFactoryNew
                                          : ZigbeeProbeState::kJoined);
                if (!factory_new) {
                    g_pan_id.store(ezb_nwk_get_panid());
                    g_channel.store(ezb_nwk_get_current_channel());
                    g_short_address.store(ezb_nwk_get_short_address());
                }
                ESP_LOGI(kTag, "PHASE2_ZB_STATE state=%s",
                         factory_new ? "factory-new" : "rejoined");
                if (factory_new) {
                    g_steering.store(true);
                    g_state.store(ZigbeeProbeState::kSteering);
                    const ezb_err_t result =
                        ezb_bdb_start_top_level_commissioning(
                        EZB_BDB_MODE_NETWORK_STEERING);
                    if (result != EZB_ERR_NONE) {
                        g_steering.store(false);
                        g_state.store(ZigbeeProbeState::kFactoryNew);
                        ESP_LOGW(kTag,
                                 "Initial steering start failed: 0x%04x",
                                 result);
                    }
                }
            } else {
                const bool factory_new = ezb_bdb_is_factory_new();
                g_factory_new.store(factory_new);
                g_joined.store(false);
                g_steering.store(false);
                g_state.store(factory_new ? ZigbeeProbeState::kFactoryNew
                                          : ZigbeeProbeState::kRejoining);
                ESP_LOGW(kTag,
                         "PHASE2_ZB_REJOIN result=retry status=0x%02x "
                         "factory_new=%s delay=%ds",
                         status, factory_new ? "true" : "false",
                         CONFIG_APP_ZIGBEE_PROBE_STEERING_RETRY_SECONDS);
            }
            break;
        }
        case EZB_BDB_SIGNAL_STEERING: {
            const auto status = *static_cast<const ezb_bdb_comm_status_t *>(
                ezb_app_signal_get_params(signal));
            g_steering.store(false);
            if (status == EZB_BDB_STATUS_SUCCESS) {
                g_factory_new.store(false);
                g_joined.store(true);
                g_state.store(ZigbeeProbeState::kJoined);
                g_pan_id.store(ezb_nwk_get_panid());
                g_channel.store(ezb_nwk_get_current_channel());
                g_short_address.store(ezb_nwk_get_short_address());
                ESP_LOGI(kTag,
                         "PHASE2_ZB_JOIN result=success pan=0x%04x channel=%u "
                         "short=0x%04x endpoints=10-15",
                         ezb_nwk_get_panid(), ezb_nwk_get_current_channel(),
                         ezb_nwk_get_short_address());
            } else {
                g_state.store(ZigbeeProbeState::kFactoryNew);
                ESP_LOGW(kTag,
                         "PHASE2_ZB_JOIN result=retry status=0x%02x delay=%ds",
                         status, CONFIG_APP_ZIGBEE_PROBE_STEERING_RETRY_SECONDS);
            }
            break;
        }
        default:
            ESP_LOGD(kTag, "Zigbee signal %s (0x%02x)",
                     ezb_app_signal_to_string(type), type);
            break;
    }
    return true;
}

void SteeringRetryTask(void *);
void SimulatedReportTask(void *);

void ZigbeeMainTask(void *)
{
    ESP_ERROR_CHECK(esp_coex_wifi_i154_enable());
    ESP_LOGI(kTag, "PHASE2_RADIO_COEX wifi_i154=enabled");
    const esp_zigbee_config_t config = MakeStackConfig();
    ESP_ERROR_CHECK(esp_zigbee_init(&config));
    ezb_aps_secur_enable_distributed_security(false);
    ESP_ERROR_CHECK(esp_zigbee_err_to_esp(
        ezb_bdb_set_primary_channel_set(kAllPrimaryChannels)));
    ESP_ERROR_CHECK(esp_zigbee_err_to_esp(
        ezb_bdb_set_secondary_channel_set(kNoSecondaryChannels)));
    ESP_ERROR_CHECK(esp_zigbee_err_to_esp(
        ezb_app_signal_add_handler(AppSignalHandler)));
    ESP_ERROR_CHECK(RegisterDevice());
    ESP_ERROR_CHECK(esp_zigbee_start(false));
    TaskHandle_t retry_task = nullptr;
    TaskHandle_t report_task = nullptr;
    if (xTaskCreate(SteeringRetryTask, "zigbee_retry", 3072, nullptr, 3,
                    &retry_task) != pdPASS ||
        xTaskCreate(SimulatedReportTask, "zigbee_report", 3072, nullptr, 3,
                    &report_task) != pdPASS) {
        if (retry_task != nullptr) {
            vTaskDelete(retry_task);
        }
        if (report_task != nullptr) {
            vTaskDelete(report_task);
        }
        ESP_LOGE(kTag, "Passive Zigbee worker allocation failed");
        xEventGroupSetBits(g_start_events, kStartFailed);
        esp_zigbee_stop();
        esp_zigbee_deinit();
        g_started.store(false);
        vTaskDelete(nullptr);
        return;
    }
    ESP_LOGI(kTag, "PHASE2_ZB_READY role=zed sleepy=false endpoints=10-15");
    xEventGroupSetBits(g_start_events, kStartReady);
    esp_zigbee_launch_mainloop();
    xEventGroupSetBits(g_start_events, kStartFailed);
    esp_zigbee_deinit();
    g_started.store(false);
    vTaskDelete(nullptr);
}

void SteeringRetryTask(void *)
{
    const TickType_t delay = pdMS_TO_TICKS(
        CONFIG_APP_ZIGBEE_PROBE_STEERING_RETRY_SECONDS * 1000U);
    while (true) {
        vTaskDelay(delay);
        if (!g_joined.load() && !g_steering.exchange(true)) {
            const bool factory_new = g_factory_new.load();
            const ezb_bdb_comm_mode_t mode =
                factory_new ? EZB_BDB_MODE_NETWORK_STEERING
                            : EZB_BDB_MODE_INITIALIZATION;
            g_state.store(factory_new ? ZigbeeProbeState::kSteering
                                      : ZigbeeProbeState::kRejoining);
            esp_zigbee_lock_acquire(portMAX_DELAY);
            const ezb_err_t result =
                ezb_bdb_start_top_level_commissioning(mode);
            esp_zigbee_lock_release();
            if (result != EZB_ERR_NONE) {
                g_steering.store(false);
                g_state.store(factory_new ? ZigbeeProbeState::kFactoryNew
                                          : ZigbeeProbeState::kRejoining);
                ESP_LOGW(kTag,
                         "Zigbee %s retry start failed: 0x%04x",
                         factory_new ? "steering" : "initialization", result);
            }
        }
    }
}

void SimulatedReportTask(void *)
{
    bool warming = true;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(60000));
        if (!g_joined.load()) {
            continue;
        }
        for (std::size_t index = 0; index < kPhase2ZoneCount; ++index) {
            SimulatedZone zone = {};
            if (!SimulatedZoneStore::Instance().Snapshot(index, &zone)) {
                continue;
            }
            int16_t next = static_cast<int16_t>(
                zone.local_temperature_centi_c + (warming ? 5 : -5));
            if (!SimulatedZoneStore::Instance().SetLocalTemperature(
                    zone.zigbee_endpoint, next)) {
                continue;
            }

            esp_zigbee_lock_acquire(portMAX_DELAY);
            const ezb_zcl_status_t set_status = ezb_zcl_set_attr_value(
                zone.zigbee_endpoint, EZB_ZCL_CLUSTER_ID_THERMOSTAT,
                EZB_ZCL_CLUSTER_SERVER,
                EZB_ZCL_ATTR_THERMOSTAT_LOCAL_TEMPERATURE_ID,
                EZB_ZCL_STD_MANUF_CODE, &next, false);
            ezb_zcl_report_attr_cmd_t report = {};
            report.cmd_ctrl.dst_addr.addr_mode = EZB_ADDR_MODE_NONE;
            report.cmd_ctrl.fc.direction = EZB_ZCL_CMD_DIRECTION_TO_CLI;
            report.cmd_ctrl.src_ep = zone.zigbee_endpoint;
            report.cmd_ctrl.cluster_id = EZB_ZCL_CLUSTER_ID_THERMOSTAT;
            report.payload.attr_id =
                EZB_ZCL_ATTR_THERMOSTAT_LOCAL_TEMPERATURE_ID;
            const char *report_route = "binding";
            ezb_err_t report_status =
                set_status == EZB_ZCL_STATUS_SUCCESS
                    ? ezb_zcl_report_attr_cmd_req(&report)
                    : EZB_ERR_FAIL;
            if (report_status == EZB_ERR_NOT_FOUND) {
                // Some coordinators do not establish a binding during device
                // interview. Keep binding as the preferred standards path, but
                // report directly to the coordinator when no binding exists.
                report_route = "coordinator";
                report.cmd_ctrl.dst_addr.addr_mode = EZB_ADDR_MODE_SHORT;
                report.cmd_ctrl.dst_addr.u.short_addr =
                    kCoordinatorShortAddress;
                report.cmd_ctrl.dst_ep = kCoordinatorEndpoint;
                report_status = ezb_zcl_report_attr_cmd_req(&report);
            }
            esp_zigbee_lock_release();
            ESP_LOGI(kTag,
                     "PHASE2_ZB_REPORT endpoint=%u attribute=0x0000 value=%d "
                     "route=%s set_status=0x%02x report_status=0x%04x",
                     zone.zigbee_endpoint, next, report_route, set_status,
                     report_status);
        }
        warming = !warming;
    }
}

}  // namespace

esp_err_t ZigbeeProbe_Start()
{
    if (g_started.exchange(true)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (g_start_events == nullptr) {
        g_start_events = xEventGroupCreate();
        if (g_start_events == nullptr) {
            g_started.store(false);
            return ESP_ERR_NO_MEM;
        }
    }
    xEventGroupClearBits(g_start_events, kStartReady | kStartFailed);

    TaskHandle_t main_task = nullptr;
    // The passive retry/report workers are intentionally allocated only after
    // the Zigbee core has reserved its internal-memory tables. Reserving their
    // stacks first can starve esp_zigbee_init() in the Matter dual-stack image.
    BaseType_t created = xTaskCreate(ZigbeeMainTask, "zigbee_main", 4096,
                                     nullptr, 5, &main_task);
    if (created != pdPASS) {
        g_started.store(false);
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

esp_err_t ZigbeeProbe_RequestSteering()
{
    if (!g_started.load() || !g_factory_new.load() || g_joined.load() ||
        g_steering.exchange(true)) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_zigbee_lock_acquire(portMAX_DELAY);
    const ezb_err_t result = ezb_bdb_start_top_level_commissioning(
        EZB_BDB_MODE_NETWORK_STEERING);
    esp_zigbee_lock_release();
    if (result == EZB_ERR_NONE) {
        g_state.store(ZigbeeProbeState::kSteering);
    } else {
        g_steering.store(false);
        g_state.store(ZigbeeProbeState::kFactoryNew);
    }
    return esp_zigbee_err_to_esp(result);
}

ZigbeeProbeSnapshot ZigbeeProbe_GetSnapshot()
{
    return {
        .state = g_state.load(),
        .channel = g_channel.load(),
        .pan_id = g_pan_id.load(),
        .short_address = g_short_address.load(),
    };
}

void ZigbeeProbe_FactoryReset()
{
    ESP_LOGW(kTag, "PHASE2_ZB_RESET scope=zigbee action=erase-and-reboot");
    esp_zigbee_lock_acquire(portMAX_DELAY);
    esp_zigbee_factory_reset();
}
