#include "electra_cloud/electra_cloud.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "electra_cloud/adaptive_confirmation.h"
#if !CONFIG_APP_ELECTRA_PERSISTENT_HTTP
#error "Stage D requires persistent Electra HTTPS"
#endif
#include "electra_cloud/http_transport.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"

namespace electra_cloud {
namespace {

constexpr char kTag[] = "electra_cloud";
constexpr char kUrl[] = "https://app.ecpiot.co.il/mobile/mobilecommand";
constexpr char kNvsNamespace[] = "electra";
constexpr char kImeiKey[] = "imei";
constexpr char kTokenKey[] = "token";
constexpr char kSelectedKey[] = "selected";
constexpr std::size_t kMaximumResponseBytes = 16 * 1024;
constexpr int64_t kSidLifetimeUs = 15LL * 60 * 1000 * 1000;
constexpr int64_t kSidRetryDelayUs = 5LL * 60 * 1000 * 1000;
constexpr int64_t kOtpRetryDelayUs = 60LL * 1000 * 1000;

enum class CommandType : uint8_t {
#if CONFIG_APP_ELECTRA_RECOVERY_PROBE
    kRecovery,
#endif
    kResume,
    kRequestOtp,
    kSubmitOtp,
    kResendOtp,
    kRefresh,
    kCommit,
    kCancel,
    kReset,
    kSetPower,
    kSetMode,
    kSetFan,
    kSetSetpoint,
};

struct Command {
    CommandType type = CommandType::kResume;
    std::array<char, kPhoneCapacity> phone{};
    std::array<char, kOtpCapacity> otp{};
    std::array<char, 40> device_id{};
    int16_t value = 0;
    int64_t action_enqueued_us = 0;
};

struct Session {
    std::array<char, kPhoneCapacity> phone{};
    std::array<char, 17> imei{};
    std::array<char, 192> token{};
    std::array<char, 192> sid{};
    int64_t sid_expires_us = 0;
    int64_t last_sid_attempt_us = 0;
    int64_t last_otp_request_us = 0;
    PersistentHttpTransport *http = nullptr;
    NetworkLossSignal *network_loss = nullptr;
    TransportCounters transport{};
};

TransportCounters Difference(const TransportCounters &after,
                             const TransportCounters &before)
{
    return {
        .request_count = after.request_count - before.request_count,
        .connection_count = after.connection_count - before.connection_count,
        .reuse_count = after.reuse_count - before.reuse_count,
        .reconnect_count = after.reconnect_count - before.reconnect_count,
        .transport_failure_count =
            after.transport_failure_count - before.transport_failure_count,
        .local_failure_count =
            after.local_failure_count - before.local_failure_count,
        .response_rejection_count =
            after.response_rejection_count - before.response_rejection_count,
    };
}

void SecureClear(void *data, std::size_t size)
{
    volatile uint8_t *bytes = static_cast<volatile uint8_t *>(data);
    while (size-- > 0) *bytes++ = 0;
}

void ClearSession(Session *session)
{
    PersistentHttpTransport *http = session->http;
    NetworkLossSignal *network_loss = session->network_loss;
    SecureClear(session, sizeof(*session));
    session->http = http;
    session->network_loss = network_loss;
}

void NetworkEventHandler(void *, esp_event_base_t event_base,
                         int32_t event_id, void *)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        Manager::Instance().NotifyNetworkLost();
    }
}

bool CopyString(char *destination, std::size_t capacity, const char *source)
{
    if (destination == nullptr || capacity == 0 || source == nullptr ||
        std::strlen(source) >= capacity) return false;
    std::snprintf(destination, capacity, "%s", source);
    return true;
}

std::string ReadNvsString(nvs_handle_t handle, const char *key)
{
    std::size_t size = 0;
    if (nvs_get_str(handle, key, nullptr, &size) != ESP_OK || size < 2) return {};
    std::string value(size, '\0');
    if (nvs_get_str(handle, key, value.data(), &size) != ESP_OK) return {};
    value.resize(size - 1);
    return value;
}

bool LoadCredentials(Session *session)
{
    nvs_handle_t handle = 0;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) return false;
    std::string imei = ReadNvsString(handle, kImeiKey);
    std::string token = ReadNvsString(handle, kTokenKey);
    nvs_close(handle);
    const bool valid = CopyString(session->imei.data(), session->imei.size(), imei.c_str()) &&
                       CopyString(session->token.data(), session->token.size(), token.c_str());
    SecureClear(token.data(), token.size());
    return valid;
}

esp_err_t SaveCredentials(const Session &session, const Snapshot &snapshot)
{
    nvs_handle_t handle = 0;
    esp_err_t result = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (result != ESP_OK) return result;
    result = nvs_set_str(handle, kImeiKey, session.imei.data());
    if (result == ESP_OK) result = nvs_set_str(handle, kTokenKey, session.token.data());
    std::string selected;
    for (std::size_t index = 0; result == ESP_OK && index < snapshot.device_count; ++index) {
        if (!snapshot.devices[index].selected) continue;
        if (!selected.empty()) selected.push_back(',');
        selected.append(snapshot.devices[index].id.data());
    }
    if (result == ESP_OK) result = nvs_set_str(handle, kSelectedKey, selected.c_str());
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    return result;
}

esp_err_t EraseCredentials()
{
    nvs_handle_t handle = 0;
    esp_err_t result = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (result != ESP_OK) return result;
    result = nvs_erase_all(handle);
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    return result;
}

std::string LoadSelectedIds()
{
    nvs_handle_t handle = 0;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) return {};
    std::string ids = ReadNvsString(handle, kSelectedKey);
    nvs_close(handle);
    return ids;
}

bool IdSelected(const std::string &ids, const char *id)
{
    if (id == nullptr || *id == '\0') return false;
    std::size_t start = 0;
    while (start <= ids.size()) {
        const std::size_t end = ids.find(',', start);
        const std::size_t length = (end == std::string::npos ? ids.size() : end) - start;
        if (length == std::strlen(id) && ids.compare(start, length, id) == 0) return true;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return false;
}

void GenerateImei(std::array<char, 17> *imei)
{
    const uint32_t suffix = 10000000U + (esp_random() % 90000000U);
    std::snprintf(imei->data(), imei->size(), "2b950000%08lu",
                  static_cast<unsigned long>(suffix));
}

esp_err_t EnsureWallClock()
{
    constexpr std::time_t kMinimumTrustedTime = 1704067200;  // 2024-01-01 UTC
    if (std::time(nullptr) >= kMinimumTrustedTime) return ESP_OK;
    static bool sntp_initialized = false;
    if (!sntp_initialized) {
        const esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(
            "pool.ntp.org");
        const esp_err_t init_result = esp_netif_sntp_init(&config);
        if (init_result != ESP_OK && init_result != ESP_ERR_INVALID_STATE) {
            return init_result;
        }
        sntp_initialized = true;
    }
    const esp_err_t sync_result = esp_netif_sntp_sync_wait(
        pdMS_TO_TICKS(15000));
    if (sync_result != ESP_OK || std::time(nullptr) < kMinimumTrustedTime) {
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

uint32_t ElapsedMs(int64_t started_us)
{
    return static_cast<uint32_t>((esp_timer_get_time() - started_us) / 1000);
}

class EspHttpBackend final : public HttpTransportBackend {
public:
    bool IsInitialized() const override { return client_ != nullptr; }

    uint32_t body_writes = 0;  // Worker-owned, sampled around SEND_COMMAND only.

    int32_t Initialize(HttpRequestTiming *timing) override
    {
        esp_http_client_config_t config{};
        config.url = kUrl;
        config.method = HTTP_METHOD_POST;
        config.timeout_ms = 15000;
        config.crt_bundle_attach = esp_crt_bundle_attach;
        config.user_agent = "ESP32-C6 VRF Bridge";
        config.keep_alive_enable = true;
        const int64_t started_us = esp_timer_get_time();
        client_ = esp_http_client_init(&config);
        timing->client_init_ms = ElapsedMs(started_us);
        if (client_ == nullptr) return ESP_ERR_NO_MEM;
        const esp_err_t header_result = esp_http_client_set_header(
            client_, "Content-Type", "application/json");
        if (header_result != ESP_OK) {
            Reset();
            return header_result;
        }
        connection_available_ = false;
        return ESP_OK;
    }

    TransportExchangeResult Exchange(
        const char *payload, std::string *response,
        HttpRequestTiming *timing) override
    {
        TransportExchangeResult exchange{};
        if (client_ == nullptr || payload == nullptr || response == nullptr) {
            exchange.status = ESP_ERR_INVALID_STATE;
            exchange.failure = TransportFailure::kLocal;
            return exchange;
        }

        const std::size_t payload_size = std::strlen(payload);
        // Stream the body explicitly below. Do not register it with
        // esp_http_client_set_post_field(): clearing that retained pointer can
        // remove Content-Type and break the next reused JSON request.
        const bool reusing = connection_available_;
        const int64_t open_started_us = esp_timer_get_time();
        esp_err_t result = esp_http_client_open(client_, payload_size);
        timing->open_ms = ElapsedMs(open_started_us);
        if (result == ESP_OK) {
            exchange.connection_reused = reusing;
            exchange.connection_opened = !reusing;
        }
        if (result == ESP_OK) {
            const int64_t write_started_us = esp_timer_get_time();
            ++body_writes;
            const int written = esp_http_client_write(
                client_, payload, payload_size);
            timing->write_ms = ElapsedMs(write_started_us);
            if (written != static_cast<int>(payload_size)) result = ESP_FAIL;
        }
        if (result == ESP_OK) {
            const int64_t headers_started_us = esp_timer_get_time();
            const int64_t content_length =
                esp_http_client_fetch_headers(client_);
            timing->headers_ms = ElapsedMs(headers_started_us);
            const int status = esp_http_client_get_status_code(client_);
            if (content_length < 0) {
                result = ESP_FAIL;
            } else if (status < 200 || status >= 300 ||
                       content_length >
                           static_cast<int64_t>(kMaximumResponseBytes)) {
                exchange.failure = TransportFailure::kResponseRejected;
                result = ESP_ERR_INVALID_RESPONSE;
            }
        }
        if (result == ESP_OK) {
            const int64_t read_started_us = esp_timer_get_time();
            std::array<char, 512> chunk{};
            response->clear();
            while (true) {
                const int count = esp_http_client_read(
                    client_, chunk.data(), chunk.size());
                if (count < 0) {
                    result = ESP_FAIL;
                    break;
                }
                if (count == 0) break;
                if (response->size() + static_cast<std::size_t>(count) >
                    kMaximumResponseBytes) {
                    exchange.failure = TransportFailure::kResponseRejected;
                    result = ESP_ERR_INVALID_SIZE;
                    break;
                }
                response->append(chunk.data(), count);
            }
            timing->read_ms = ElapsedMs(read_started_us);
        }
        if (result == ESP_OK &&
            !esp_http_client_is_complete_data_received(client_)) {
            exchange.failure = TransportFailure::kResponseRejected;
            result = ESP_ERR_INVALID_RESPONSE;
        }
        if (result != ESP_OK && exchange.failure == TransportFailure::kNone) {
            exchange.failure = TransportFailure::kTransport;
        }
        exchange.status = result;
        exchange.reusable =
            result == ESP_OK &&
            esp_http_client_is_persistent_connection(client_);
        connection_available_ = exchange.reusable;
        return exchange;
    }

    void Reset() override
    {
        if (client_ != nullptr) {
            esp_http_client_close(client_);
            esp_http_client_cleanup(client_);
            client_ = nullptr;
        }
        connection_available_ = false;
    }

private:
    esp_http_client_handle_t client_ = nullptr;
    bool connection_available_ = false;
};

esp_err_t HttpPost(Session *session, const char *payload,
                   std::string *response, HttpRequestTiming *timing)
{
    HttpRequestTiming measured{};
    measured.attempted = true;
    const int64_t total_started_us = esp_timer_get_time();
    if (session == nullptr || session->http == nullptr || payload == nullptr ||
        response == nullptr) {
        measured.local_failed = true;
        measured.total_ms = ElapsedMs(total_started_us);
        if (session != nullptr) {
            ++session->transport.request_count;
            ++session->transport.local_failure_count;
        }
        if (timing != nullptr) *timing = measured;
        return ESP_ERR_INVALID_ARG;
    }
    const int64_t clock_started_us = esp_timer_get_time();
    const esp_err_t clock_result = EnsureWallClock();
    measured.clock_ms = ElapsedMs(clock_started_us);
    if (clock_result != ESP_OK) {
        measured.local_failed = true;
        measured.total_ms = ElapsedMs(total_started_us);
        ++session->transport.request_count;
        ++session->transport.local_failure_count;
        if (timing != nullptr) *timing = measured;
        return clock_result;
    }
    // Consume as close as possible to the exchange. If disconnect occurs
    // during the exchange, the backend's transport failure path invalidates
    // the handle and this sticky signal safely coalesces the next reset.
    if (session->network_loss != nullptr && session->network_loss->Consume()) {
        session->http->Reset(true);
    }
    const esp_err_t result = static_cast<esp_err_t>(session->http->Post(
        payload, response, &measured, &session->transport));
    measured.total_ms = ElapsedMs(total_started_us);
    if (timing != nullptr) *timing = measured;
    return result;
}

cJSON *BaseRequest(const char *command)
{
    cJSON *root = cJSON_CreateObject();
    if (root == nullptr) return nullptr;
    cJSON_AddNumberToObject(root, "pvdid", 1);
    cJSON_AddNumberToObject(root, "id", 99);
    cJSON_AddStringToObject(root, "cmd", command);
    return root;
}

esp_err_t SendJson(Session *session, cJSON *request, cJSON **response,
                   HttpRequestTiming *timing = nullptr)
{
    if (session == nullptr || request == nullptr || response == nullptr) {
        cJSON_Delete(request);
        return ESP_ERR_INVALID_ARG;
    }
    char *body = cJSON_PrintUnformatted(request);
    cJSON_Delete(request);
    if (body == nullptr) return ESP_ERR_NO_MEM;
    std::string reply;
    const esp_err_t result = HttpPost(session, body, &reply, timing);
    SecureClear(body, std::strlen(body));
    cJSON_free(body);
    if (result != ESP_OK) {
        SecureClear(reply.data(), reply.size());
        return result;
    }
    *response = cJSON_ParseWithLength(reply.data(), reply.size());
    SecureClear(reply.data(), reply.size());
    return *response == nullptr ? ESP_ERR_INVALID_RESPONSE : ESP_OK;
}

bool ApiSuccess(cJSON *response)
{
    const cJSON *status = cJSON_GetObjectItemCaseSensitive(response, "status");
    return cJSON_IsNumber(status) && status->valueint == 0;
}

cJSON *ResponseData(cJSON *response)
{
    cJSON *data = cJSON_GetObjectItemCaseSensitive(response, "data");
    return cJSON_IsObject(data) ? data : nullptr;
}

bool DataSuccess(cJSON *response)
{
    cJSON *data = ResponseData(response);
    const cJSON *res = data == nullptr ? nullptr : cJSON_GetObjectItemCaseSensitive(data, "res");
    return ApiSuccess(response) && cJSON_IsNumber(res) && res->valueint == 0;
}

esp_err_t ApiRequestOtp(Session *session)
{
    cJSON *request = BaseRequest("SEND_OTP");
    cJSON *data = cJSON_AddObjectToObject(request, "data");
    cJSON_AddStringToObject(data, "imei", session->imei.data());
    cJSON_AddStringToObject(data, "phone", session->phone.data());
    cJSON *response = nullptr;
    const esp_err_t result = SendJson(session, request, &response);
    const bool accepted = result == ESP_OK && DataSuccess(response);
    cJSON_Delete(response);
    return accepted ? ESP_OK : (result == ESP_OK ? ESP_ERR_INVALID_RESPONSE : result);
}

esp_err_t CheckOtp(Session *session, const char *otp)
{
    cJSON *request = BaseRequest("CHECK_OTP");
    cJSON *data = cJSON_AddObjectToObject(request, "data");
    cJSON_AddStringToObject(data, "imei", session->imei.data());
    cJSON_AddStringToObject(data, "phone", session->phone.data());
    cJSON_AddStringToObject(data, "code", otp);
    cJSON_AddStringToObject(data, "os", "android");
    cJSON_AddStringToObject(data, "osver", "M4B30Z");
    cJSON *response = nullptr;
    const esp_err_t result = SendJson(session, request, &response);
    cJSON *response_data = result == ESP_OK ? ResponseData(response) : nullptr;
    const cJSON *token = response_data == nullptr ? nullptr : cJSON_GetObjectItemCaseSensitive(response_data, "token");
    const bool accepted = result == ESP_OK && DataSuccess(response) &&
                          cJSON_IsString(token) && token->valuestring != nullptr &&
                          CopyString(session->token.data(), session->token.size(), token->valuestring);
    if (cJSON_IsString(token) && token->valuestring != nullptr) {
        SecureClear(token->valuestring, std::strlen(token->valuestring));
    }
    cJSON_Delete(response);
    return accepted ? ESP_OK : (result == ESP_OK ? ESP_ERR_INVALID_RESPONSE : result);
}

esp_err_t ValidateToken(Session *session, bool force,
                        HttpRequestTiming *timing = nullptr)
{
    const int64_t now = esp_timer_get_time();
    if (session->sid[0] != '\0' && now < session->sid_expires_us) return ESP_OK;
    if (!force && session->last_sid_attempt_us != 0 &&
        now - session->last_sid_attempt_us < kSidRetryDelayUs) return ESP_ERR_TIMEOUT;
    session->last_sid_attempt_us = now;
    cJSON *request = BaseRequest("VALIDATE_TOKEN");
    cJSON *data = cJSON_AddObjectToObject(request, "data");
    cJSON_AddStringToObject(data, "imei", session->imei.data());
    cJSON_AddStringToObject(data, "token", session->token.data());
    cJSON_AddStringToObject(data, "os", "android");
    cJSON_AddStringToObject(data, "osver", "M4B30Z");
    cJSON *response = nullptr;
    const esp_err_t result = SendJson(session, request, &response, timing);
    cJSON *response_data = result == ESP_OK ? ResponseData(response) : nullptr;
    const cJSON *sid = response_data == nullptr ? nullptr : cJSON_GetObjectItemCaseSensitive(response_data, "sid");
    const cJSON *description = response_data == nullptr ? nullptr : cJSON_GetObjectItemCaseSensitive(response_data, "res_desc");
    const bool locked = cJSON_IsString(description) && description->valuestring != nullptr &&
                        std::strcmp(description->valuestring, "Intruder lockout") == 0;
    const bool accepted = result == ESP_OK && cJSON_IsString(sid) && sid->valuestring != nullptr &&
                          CopyString(session->sid.data(), session->sid.size(), sid->valuestring);
    if (cJSON_IsString(sid) && sid->valuestring != nullptr) {
        SecureClear(sid->valuestring, std::strlen(sid->valuestring));
    }
    cJSON_Delete(response);
    if (locked) return ESP_ERR_INVALID_STATE;
    if (!accepted) return result == ESP_OK ? ESP_ERR_INVALID_RESPONSE : result;
    session->sid_expires_us = now + kSidLifetimeUs;
    return ESP_OK;
}

esp_err_t FetchDevices(Session *session, Snapshot *snapshot)
{
    esp_err_t result = ValidateToken(session, false);
    if (result != ESP_OK) return result;
    cJSON *request = BaseRequest("GET_DEVICES");
    cJSON_AddStringToObject(request, "sid", session->sid.data());
    cJSON *response = nullptr;
    result = SendJson(session, request, &response);
    cJSON *data = result == ESP_OK ? ResponseData(response) : nullptr;
    cJSON *devices = data == nullptr ? nullptr : cJSON_GetObjectItemCaseSensitive(data, "devices");
    if (result != ESP_OK || !ApiSuccess(response) || !cJSON_IsArray(devices)) {
        cJSON_Delete(response);
        return result == ESP_OK ? ESP_ERR_INVALID_RESPONSE : result;
    }
    const std::string selected_ids = LoadSelectedIds();
    snapshot->device_count = 0;
    snapshot->selected_count = 0;
    cJSON *device = nullptr;
    cJSON_ArrayForEach(device, devices) {
        const cJSON *type = cJSON_GetObjectItemCaseSensitive(device, "deviceTypeName");
        if (!cJSON_IsString(type) || std::strcmp(type->valuestring, "A/C") != 0) continue;
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(device, "id");
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(device, "name");
        if (!cJSON_IsString(id) || id->valuestring == nullptr ||
            snapshot->device_count >= snapshot->devices.size()) continue;
        Device &target = snapshot->devices[snapshot->device_count++];
        target = {};
        CopyString(target.id.data(), target.id.size(), id->valuestring);
        CopyString(target.name.data(), target.name.size(),
                   cJSON_IsString(name) && name->valuestring != nullptr ? name->valuestring : "Electra A/C");
        target.selected = IdSelected(selected_ids, target.id.data());
        if (target.selected && snapshot->selected_count < kMaximumSelectedDevices) {
            ++snapshot->selected_count;
        } else if (target.selected) {
            target.selected = false;
        }
    }
    cJSON_Delete(response);
    return ESP_OK;
}

int JsonInteger(cJSON *object, const char *key, int fallback)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    if (cJSON_IsString(item) && item->valuestring != nullptr) {
        char *end = nullptr;
        const long value = std::strtol(item->valuestring, &end, 10);
        return end != item->valuestring && *end == '\0' ? static_cast<int>(value)
                                                         : fallback;
    }
    return cJSON_IsNumber(item) ? item->valueint : fallback;
}

uint8_t ParseMode(const char *value)
{
    if (value == nullptr || std::strcmp(value, "STBY") == 0) return 0;
    if (std::strcmp(value, "AUTO") == 0) return 1;
    if (std::strcmp(value, "COOL") == 0) return 2;
    if (std::strcmp(value, "HEAT") == 0) return 3;
    if (std::strcmp(value, "FAN") == 0) return 4;
    if (std::strcmp(value, "DRY") == 0) return 5;
    return 0;
}

uint8_t ParseFan(const char *value)
{
    if (value == nullptr) return 4;
    if (std::strcmp(value, "LOW") == 0) return 1;
    if (std::strcmp(value, "MED") == 0) return 2;
    if (std::strcmp(value, "HIGH") == 0) return 3;
    return 4;
}

const char *ModeValue(uint8_t mode)
{
    switch (mode) {
        case 1: return "AUTO";
        case 2: return "COOL";
        case 3: return "HEAT";
        case 4: return "FAN";
        case 5: return "DRY";
        default: return "STBY";
    }
}

const char *FanValue(uint8_t fan)
{
    switch (fan) {
        case 1: return "LOW";
        case 2: return "MED";
        case 3: return "HIGH";
        default: return "AUTO";
    }
}

esp_err_t FetchTelemetry(Session *session, Device *device,
                         std::string *operation,
                         HttpRequestTiming *timing = nullptr)
{
    cJSON *request = BaseRequest("GET_LAST_TELEMETRY");
    cJSON_AddStringToObject(request, "sid", session->sid.data());
    cJSON *request_data = cJSON_AddObjectToObject(request, "data");
    cJSON_AddStringToObject(request_data, "id", device->id.data());
    cJSON_AddStringToObject(request_data, "commandName", "OPER,DIAG_L2");
    cJSON *response = nullptr;
    esp_err_t result = SendJson(session, request, &response, timing);
    cJSON *data = result == ESP_OK ? ResponseData(response) : nullptr;
    cJSON *command_json = data == nullptr ? nullptr :
        cJSON_GetObjectItemCaseSensitive(data, "commandJson");
    cJSON *oper_text = cJSON_IsObject(command_json) ?
        cJSON_GetObjectItemCaseSensitive(command_json, "OPER") : nullptr;
    cJSON *diag_text = cJSON_IsObject(command_json) ?
        cJSON_GetObjectItemCaseSensitive(command_json, "DIAG_L2") : nullptr;
    if (result != ESP_OK || !ApiSuccess(response) || !cJSON_IsString(oper_text) ||
        oper_text->valuestring == nullptr) {
        cJSON_Delete(response);
        return result == ESP_OK ? ESP_ERR_INVALID_RESPONSE : result;
    }
    cJSON *oper_root = cJSON_Parse(oper_text->valuestring);
    cJSON *oper = oper_root == nullptr ? nullptr :
        cJSON_GetObjectItemCaseSensitive(oper_root, "OPER");
    if (!cJSON_IsObject(oper)) {
        cJSON_Delete(oper_root);
        cJSON_Delete(response);
        return ESP_ERR_INVALID_RESPONSE;
    }
    char *serialized = cJSON_PrintUnformatted(oper_root);
    if (serialized == nullptr) {
        cJSON_Delete(oper_root);
        cJSON_Delete(response);
        return ESP_ERR_NO_MEM;
    }
    operation->assign(serialized);
    cJSON_free(serialized);
    const cJSON *power = cJSON_GetObjectItemCaseSensitive(oper, "TURN_ON_OFF");
    const cJSON *mode = cJSON_GetObjectItemCaseSensitive(oper, "AC_MODE");
    const cJSON *fan = cJSON_GetObjectItemCaseSensitive(oper, "FANSPD");
    const char *mode_text = cJSON_IsString(mode) ? mode->valuestring : nullptr;
    device->mode = ParseMode(mode_text);
    device->fan = ParseFan(cJSON_IsString(fan) ? fan->valuestring : nullptr);
    device->power = cJSON_IsString(power)
                        ? std::strcmp(power->valuestring, "ON") == 0
                        : device->mode != 0;
    device->setpoint_centi_c = static_cast<int16_t>(JsonInteger(oper, "SPT", 22) * 100);
    device->room_temperature_centi_c = device->setpoint_centi_c;
    if (cJSON_IsString(diag_text) && diag_text->valuestring != nullptr) {
        cJSON *diag_root = cJSON_Parse(diag_text->valuestring);
        cJSON *diag = diag_root == nullptr ? nullptr :
            cJSON_GetObjectItemCaseSensitive(diag_root, "DIAG_L2");
        if (cJSON_IsObject(diag)) {
            int temperature = JsonInteger(diag, "I_RAT", INT32_MIN);
            const int calculated = JsonInteger(diag, "I_CALC_AT", INT32_MIN);
            if (calculated != INT32_MIN) temperature = calculated;
            if (temperature != INT32_MIN) {
                if (temperature > 100 || temperature < -100) temperature >>= 8;
                device->room_temperature_centi_c = static_cast<int16_t>(temperature * 100);
            }
            if (device->mode == 0 && !device->power) {
                const cJSON *odu = cJSON_GetObjectItemCaseSensitive(diag, "O_ODU_MODE");
                const uint8_t last_mode = ParseMode(cJSON_IsString(odu) ? odu->valuestring : nullptr);
                if (last_mode != 0) device->mode = last_mode;
            }
        }
        cJSON_Delete(diag_root);
    }
    const int time_delta = data == nullptr ? 61 : JsonInteger(data, "timeDelta", 61);
    device->age_seconds = time_delta;
    device->online = time_delta >= 0 && time_delta <= 60;
    device->telemetry_valid = true;
    device->telemetry_updated_us = static_cast<uint64_t>(esp_timer_get_time());
    device->updating = false;
    cJSON_Delete(oper_root);
    cJSON_Delete(response);
    return ESP_OK;
}

esp_err_t SendOperation(Session *session, const Device &device,
                        std::string *operation, CommandType type, int16_t value,
                        HttpRequestTiming *timing = nullptr)
{
    cJSON *operation_root = cJSON_Parse(operation->c_str());
    cJSON *oper = operation_root == nullptr ? nullptr :
        cJSON_GetObjectItemCaseSensitive(operation_root, "OPER");
    if (!cJSON_IsObject(oper)) {
        cJSON_Delete(operation_root);
        return ESP_ERR_INVALID_STATE;
    }
    auto replace = [oper](const char *key, const char *replacement) {
        cJSON *item = cJSON_GetObjectItemCaseSensitive(oper, key);
        if (item == nullptr) cJSON_AddStringToObject(oper, key, replacement);
        else cJSON_SetValuestring(item, replacement);
    };
    if (type == CommandType::kSetPower) {
        cJSON *power = cJSON_GetObjectItemCaseSensitive(oper, "TURN_ON_OFF");
        if (power != nullptr) {
            replace("TURN_ON_OFF", value != 0 ? "ON" : "OFF");
        } else {
            replace("AC_MODE", value != 0 ? ModeValue(device.mode == 0 ? 2 : device.mode) : "STBY");
        }
    } else if (type == CommandType::kSetMode) {
        replace("AC_MODE", ModeValue(static_cast<uint8_t>(value)));
        cJSON *power = cJSON_GetObjectItemCaseSensitive(oper, "TURN_ON_OFF");
        if (power != nullptr) replace("TURN_ON_OFF", value == 0 ? "OFF" : "ON");
    } else if (type == CommandType::kSetFan) {
        replace("FANSPD", FanValue(static_cast<uint8_t>(value)));
    } else if (type == CommandType::kSetSetpoint) {
        char setpoint[8] = {};
        std::snprintf(setpoint, sizeof(setpoint), "%d", value / 100);
        replace("SPT", setpoint);
    }
    if (cJSON_GetObjectItemCaseSensitive(oper, "AC_STSRC") != nullptr) {
        replace("AC_STSRC", "WI-FI");
    }
    char *serialized = cJSON_PrintUnformatted(operation_root);
    cJSON_Delete(operation_root);
    if (serialized == nullptr) return ESP_ERR_NO_MEM;
    cJSON *request = BaseRequest("SEND_COMMAND");
    cJSON_AddStringToObject(request, "sid", session->sid.data());
    cJSON *data = cJSON_AddObjectToObject(request, "data");
    cJSON_AddStringToObject(data, "id", device.id.data());
    cJSON_AddStringToObject(data, "commandJson", serialized);
    SecureClear(serialized, std::strlen(serialized));
    cJSON_free(serialized);
    cJSON *response = nullptr;
    const esp_err_t result = SendJson(session, request, &response, timing);
    const bool accepted = result == ESP_OK && DataSuccess(response);
    cJSON_Delete(response);
    return accepted ? ESP_OK : (result == ESP_OK ? ESP_ERR_INVALID_RESPONSE : result);
}

bool CommandConfirmed(const Device &device, CommandType type, int16_t value)
{
    if (!device.telemetry_valid || !device.online) return false;
    switch (type) {
        case CommandType::kSetPower:
            return device.power == (value != 0);
        case CommandType::kSetMode:
            return value == 0 ? !device.power
                              : device.power && device.mode == value;
        case CommandType::kSetFan:
            return device.fan == value;
        case CommandType::kSetSetpoint:
            return device.setpoint_centi_c == value;
        default:
            return false;
    }
}

void WaitUntil(int64_t due)
{
    for (;;) {
        const auto remaining = due - esp_timer_get_time();
        if (remaining <= 0) return;
        vTaskDelay(std::max<TickType_t>(1, pdMS_TO_TICKS((remaining + 999) / 1000)));
    }
}

#if CONFIG_APP_ELECTRA_RECOVERY_PROBE
bool Connected()
{
    wifi_ap_record_t ap{};
    return esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
}

bool RunRecovery(Session *session, Device device)
{
    std::string operation;
    for (unsigned step = 0; step < 4; ++step) {
        if (step == 1) ESP_LOGI(kTag, "RECOVERY_WINDOW_DISABLE_WIFI");
        if (step == 2) ESP_LOGI(kTag, "RECOVERY_WINDOW_RESTORE_WIFI");
        const int64_t deadline = esp_timer_get_time() + 45000000;
        while (Connected() != (step != 1)) {
            if (esp_timer_get_time() >= deadline) return false;
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        const auto before = session->transport;
        HttpRequestTiming timing{};
        const auto status = FetchTelemetry(session, &device, &operation, &timing);
        const auto delta = Difference(session->transport, before);
        ESP_LOGI(kTag, "RECOVERY step=%u ms=%u requests=%u connections=%u reconnects=%u reuses=%u",
                 step, timing.total_ms, delta.request_count, delta.connection_count,
                 delta.reconnect_count, delta.reuse_count);
        if (!RecoveryReadValid(step, Connected(), status == ESP_OK, delta.request_count,
                               delta.connection_count, delta.reconnect_count, delta.reuse_count) ||
            (step == 1 && !timing.transport_failed)) return false;
    }
    return true;
}
#endif

const char *ErrorMessage(esp_err_t error)
{
    if (error == ESP_ERR_TIMEOUT) return "Please wait before retrying account validation";
    if (error == ESP_ERR_INVALID_RESPONSE) return "Electra rejected the request or returned an unexpected response";
    if (error == ESP_ERR_INVALID_STATE) return "Electra account locked; sign in again with SMS";
    return "Electra cloud could not be reached over verified HTTPS";
}

}  // namespace

bool IsValidPhone(const char *phone)
{
    if (phone == nullptr) return false;
    const std::size_t length = std::strlen(phone);
    if (length < 9 || length >= kPhoneCapacity) return false;
    return std::all_of(phone, phone + length, [](char value) {
        return std::isdigit(static_cast<unsigned char>(value)) != 0;
    });
}

bool IsValidOtp(const char *otp)
{
    if (otp == nullptr) return false;
    const std::size_t length = std::strlen(otp);
    if (length < 4 || length >= kOtpCapacity) return false;
    return std::all_of(otp, otp + length, [](char value) {
        return std::isdigit(static_cast<unsigned char>(value)) != 0;
    });
}

Manager &Manager::Instance()
{
    static Manager manager;
    return manager;
}

esp_err_t Manager::Initialize()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (initialized_) return ESP_OK;
    queue_ = xQueueCreate(6, sizeof(Command));
    if (queue_ == nullptr) return ESP_ERR_NO_MEM;
    const esp_err_t event_result = esp_event_handler_register(
        WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &NetworkEventHandler, nullptr);
    if (event_result != ESP_OK) {
        vQueueDelete(static_cast<QueueHandle_t>(queue_));
        queue_ = nullptr;
        return event_result;
    }
    if (xTaskCreate(WorkerEntry, "electra_cloud", 8192, this, 4, nullptr) != pdPASS) {
        esp_event_handler_unregister(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED,
                                     &NetworkEventHandler);
        vQueueDelete(static_cast<QueueHandle_t>(queue_));
        queue_ = nullptr;
        return ESP_ERR_NO_MEM;
    }
    initialized_ = true;
    Command command{};
    xQueueSend(static_cast<QueueHandle_t>(queue_), &command, 0);
    return ESP_OK;
}

void Manager::NotifyNetworkLost()
{
    network_loss_.Notify();
}

esp_err_t Manager::RequestOtp(const char *phone)
{
    if (queue_ == nullptr || !IsValidPhone(phone)) return ESP_ERR_INVALID_ARG;
    Command command{};
    command.type = CommandType::kRequestOtp;
    CopyString(command.phone.data(), command.phone.size(), phone);
    const BaseType_t sent = xQueueSend(static_cast<QueueHandle_t>(queue_), &command, 0);
    SecureClear(command.phone.data(), command.phone.size());
    return sent == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t Manager::SubmitOtp(const char *otp)
{
    if (queue_ == nullptr || !IsValidOtp(otp)) return ESP_ERR_INVALID_ARG;
    Command command{};
    command.type = CommandType::kSubmitOtp;
    CopyString(command.otp.data(), command.otp.size(), otp);
    const BaseType_t sent = xQueueSend(static_cast<QueueHandle_t>(queue_), &command, 0);
    SecureClear(command.otp.data(), command.otp.size());
    return sent == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t Manager::ResendOtp()
{
    if (queue_ == nullptr) return ESP_ERR_INVALID_STATE;
    Command command{};
    command.type = CommandType::kResendOtp;
    return xQueueSend(static_cast<QueueHandle_t>(queue_), &command, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t Manager::SetSelected(std::size_t index, bool selected)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (index >= snapshot_.device_count) return ESP_ERR_INVALID_ARG;
    Device &device = snapshot_.devices[index];
    if (device.selected == selected) return ESP_OK;
    if (selected && snapshot_.selected_count >= kMaximumSelectedDevices) {
        std::snprintf(snapshot_.message.data(), snapshot_.message.size(),
                      "Maximum six A/C units; deselect one before adding another");
        ++snapshot_.generation;
        return ESP_ERR_INVALID_SIZE;
    }
    device.selected = selected;
    if (selected) {
        ++snapshot_.selected_count;
    } else {
        --snapshot_.selected_count;
    }
    ++snapshot_.generation;
    return ESP_OK;
}

esp_err_t Manager::CommitSelection()
{
    if (queue_ == nullptr) return ESP_ERR_INVALID_STATE;
    Command command{};
    command.type = CommandType::kCommit;
    return xQueueSend(static_cast<QueueHandle_t>(queue_), &command, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t Manager::RefreshDevices()
{
    if (queue_ == nullptr) return ESP_ERR_INVALID_STATE;
    Command command{};
    command.type = CommandType::kRefresh;
    return xQueueSend(static_cast<QueueHandle_t>(queue_), &command, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t QueueDeviceCommand(void *queue, CommandType type, std::size_t index,
                             const char *device_id, int16_t value,
                             int64_t action_enqueued_us)
{
    if (queue == nullptr || index >= kMaximumDevices || device_id == nullptr ||
        device_id[0] == '\0') return ESP_ERR_INVALID_ARG;
    Command command{};
    command.type = type;
    if (!CopyString(command.device_id.data(), command.device_id.size(),
                    device_id)) return ESP_ERR_INVALID_ARG;
    command.value = value;
    command.action_enqueued_us = action_enqueued_us != 0
                                     ? action_enqueued_us
                                     : esp_timer_get_time();
    return xQueueSend(static_cast<QueueHandle_t>(queue), &command, 0) == pdTRUE
               ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t Manager::SetPower(std::size_t index, bool power,
                            int64_t action_enqueued_us,
                            const char *expected_device_id)
{
    const Snapshot snapshot = GetSnapshot();
    if (index >= snapshot.device_count ||
        (expected_device_id != nullptr &&
         std::strcmp(snapshot.devices[index].id.data(), expected_device_id) != 0)) {
        return ESP_ERR_INVALID_STATE;
    }
    return QueueDeviceCommand(queue_, CommandType::kSetPower, index,
                              snapshot.devices[index].id.data(), power ? 1 : 0,
                              action_enqueued_us);
}

esp_err_t Manager::SetMode(std::size_t index, uint8_t mode,
                           int64_t action_enqueued_us,
                           const char *expected_device_id)
{
    if (mode > 5) return ESP_ERR_INVALID_ARG;
    const Snapshot snapshot = GetSnapshot();
    if (index >= snapshot.device_count ||
        (expected_device_id != nullptr &&
         std::strcmp(snapshot.devices[index].id.data(), expected_device_id) != 0)) {
        return ESP_ERR_INVALID_STATE;
    }
    return QueueDeviceCommand(queue_, CommandType::kSetMode, index,
                              snapshot.devices[index].id.data(), mode,
                              action_enqueued_us);
}

esp_err_t Manager::SetFan(std::size_t index, uint8_t fan,
                          int64_t action_enqueued_us,
                          const char *expected_device_id)
{
    if (fan < 1 || fan > 4) return ESP_ERR_INVALID_ARG;
    const Snapshot snapshot = GetSnapshot();
    if (index >= snapshot.device_count ||
        (expected_device_id != nullptr &&
         std::strcmp(snapshot.devices[index].id.data(), expected_device_id) != 0)) {
        return ESP_ERR_INVALID_STATE;
    }
    return QueueDeviceCommand(queue_, CommandType::kSetFan, index,
                              snapshot.devices[index].id.data(), fan,
                              action_enqueued_us);
}

esp_err_t Manager::SetSetpoint(std::size_t index, int16_t centi_celsius,
                               int64_t action_enqueued_us,
                               const char *expected_device_id)
{
    if (centi_celsius < 1600 || centi_celsius > 3000 ||
        centi_celsius % 100 != 0) return ESP_ERR_INVALID_ARG;
    const Snapshot snapshot = GetSnapshot();
    if (index >= snapshot.device_count ||
        (expected_device_id != nullptr &&
         std::strcmp(snapshot.devices[index].id.data(), expected_device_id) != 0)) {
        return ESP_ERR_INVALID_STATE;
    }
    return QueueDeviceCommand(queue_, CommandType::kSetSetpoint, index,
                              snapshot.devices[index].id.data(), centi_celsius,
                              action_enqueued_us);
}

esp_err_t Manager::CancelProvisioning()
{
    if (queue_ == nullptr) return ESP_ERR_INVALID_STATE;
    Command command{};
    command.type = CommandType::kCancel;
    return xQueueSend(static_cast<QueueHandle_t>(queue_), &command, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t Manager::ResetAccount()
{
    if (queue_ == nullptr) return ESP_ERR_INVALID_STATE;
    Command command{};
    command.type = CommandType::kReset;
    return xQueueSend(static_cast<QueueHandle_t>(queue_), &command, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

#if CONFIG_APP_ELECTRA_RECOVERY_PROBE
esp_err_t Manager::QueueRecovery()
{
    Command command{};
    command.type = CommandType::kRecovery;
    return queue_ && xQueueSend(static_cast<QueueHandle_t>(queue_), &command, 0) == pdTRUE
        ? ESP_OK : ESP_ERR_INVALID_STATE;
}
#endif

Snapshot Manager::GetSnapshot() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_;
}

void Manager::SetState(ProvisioningState state, const char *message)
{
    std::lock_guard<std::mutex> lock(mutex_);
    snapshot_.state = state;
    std::snprintf(snapshot_.message.data(), snapshot_.message.size(), "%s",
                  message == nullptr ? "" : message);
    ++snapshot_.generation;
}

void Manager::WorkerEntry(void *context)
{
    static_cast<Manager *>(context)->Worker();
}

void Manager::Worker()
{
    EspHttpBackend http_backend;
    PersistentHttpTransport http_transport(&http_backend);
    Session session{};
    session.http = &http_transport;
    session.network_loss = &network_loss_;
    std::array<std::string, kMaximumDevices> operations{};
    Command command{};
    int64_t next_write = 0;
    uint32_t command_sequence = 0;
    while (true) {
        if (xQueueReceive(static_cast<QueueHandle_t>(queue_), &command,
                          pdMS_TO_TICKS(60000)) != pdTRUE) {
            Snapshot updated = GetSnapshot();
            if (session.token[0] == '\0' || updated.selected_count == 0) continue;
            if (ValidateToken(&session, false) != ESP_OK) continue;
            bool any_success = false;
            for (std::size_t index = 0; index < updated.device_count; ++index) {
                if (!updated.devices[index].selected) continue;
                const esp_err_t result = FetchTelemetry(
                    &session, &updated.devices[index], &operations[index]);
                if (result == ESP_OK) any_success = true;
                else updated.devices[index].online = false;
            }
            {
                std::lock_guard<std::mutex> lock(mutex_);
                snapshot_.devices = updated.devices;
                snapshot_.state = any_success ? ProvisioningState::kReady
                                              : ProvisioningState::kFailed;
                std::snprintf(snapshot_.message.data(), snapshot_.message.size(),
                              "%s", any_success ? "Electra telemetry refreshed"
                                                 : "Electra telemetry unavailable");
                ++snapshot_.generation;
            }
            continue;
        }
        const int64_t worker_dequeued_us = esp_timer_get_time();
        if (command.type == CommandType::kReset) {
            const esp_err_t result = EraseCredentials();
            http_transport.Reset(true);
            ClearSession(&session);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                snapshot_ = {};
            }
            SetState(result == ESP_OK ? ProvisioningState::kAccountRequired : ProvisioningState::kFailed,
                     result == ESP_OK ? "Electra account removed; Wi-Fi and ecosystems retained" : "Could not erase Electra account");
            continue;
        }
#if CONFIG_APP_ELECTRA_RECOVERY_PROBE
        if (command.type == CommandType::kRecovery) {
            const auto snapshot = GetSnapshot();
            bool ok = false;
            if (snapshot.state == ProvisioningState::kReady && session.sid[0]) {
                for (size_t i = 0; i < snapshot.device_count; ++i) {
                    if (!snapshot.devices[i].selected) continue;
                    ok = RunRecovery(&session, snapshot.devices[i]);
                    break;
                }
            }
            ESP_LOGI(kTag, "RECOVERY result=%s", ok ? "PASS" : "FAIL");
            continue;
        }
#endif
        if (command.type == CommandType::kSetPower ||
            command.type == CommandType::kSetMode ||
            command.type == CommandType::kSetFan ||
            command.type == CommandType::kSetSetpoint) {
            Snapshot updated = GetSnapshot();
            std::size_t index = updated.device_count;
            for (std::size_t candidate = 0;
                 candidate < updated.device_count; ++candidate) {
                if (std::strcmp(updated.devices[candidate].id.data(),
                                command.device_id.data()) == 0) {
                    index = candidate;
                    break;
                }
            }
            CommandTiming timing{};
            timing.sequence = ++command_sequence;
            timing.outcome = CommandOutcome::kPending;
            timing.action_enqueued_us = static_cast<uint64_t>(
                std::max<int64_t>(command.action_enqueued_us, 0));
            timing.worker_dequeued_us = static_cast<uint64_t>(
                worker_dequeued_us);
            if (command.action_enqueued_us > 0 &&
                worker_dequeued_us >= command.action_enqueued_us) {
                timing.queue_ms = static_cast<uint32_t>(
                    (worker_dequeued_us - command.action_enqueued_us) / 1000);
            }
            if (index >= updated.device_count || !updated.devices[index].selected ||
                operations[index].empty()) {
                timing.outcome = CommandOutcome::kError;
                timing.completed_us = static_cast<uint64_t>(
                    esp_timer_get_time());
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    snapshot_.last_command_timing = timing;
                    snapshot_.state = ProvisioningState::kFailed;
                    std::snprintf(snapshot_.message.data(),
                                  snapshot_.message.size(),
                                  "A/C state is not ready; refresh devices and retry");
                    ++snapshot_.generation;
                }
                continue;
            }
            updated.devices[index].updating = true;
            updated.devices[index].command_indeterminate = false;
            updated.last_command_timing = timing;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                snapshot_ = updated;
                ++snapshot_.generation;
            }
            const int64_t command_started_us = esp_timer_get_time();
            timing.command_started_us = static_cast<uint64_t>(
                command_started_us);
            const TransportCounters transport_before = session.transport;
            const int64_t validate_started_us = esp_timer_get_time();
            esp_err_t result = ValidateToken(&session, false,
                                             &timing.validation_http);
            timing.validate_ms = static_cast<uint32_t>(
                (esp_timer_get_time() - validate_started_us) / 1000);
            bool cloud_acknowledged = false;
            if (result == ESP_OK) {
                WaitUntil(next_write);
                const int64_t send_started_us = esp_timer_get_time();
                const auto writes_before = http_backend.body_writes;
                result = SendOperation(&session, updated.devices[index],
                                       &operations[index], command.type,
                                       command.value, &timing.command_http);
                next_write = esp_timer_get_time() + 2000000;
                timing.writes = http_backend.body_writes - writes_before;
                timing.cloud_ack_ms = static_cast<uint32_t>(
                    (esp_timer_get_time() - send_started_us) / 1000);
                cloud_acknowledged = result == ESP_OK;
                if (cloud_acknowledged) {
                    timing.cloud_acknowledged_us = static_cast<uint64_t>(
                        esp_timer_get_time());
                }
            }
            ConfirmationSession check;
            Device &target = updated.devices[index];
            if (cloud_acknowledged && check.Begin(timing.cloud_acknowledged_us,
                    CommandConfirmed(target, command.type, command.value))) {
                while (check.result() == Result::Pending) {
                    const auto decision = check.TakeDecision(esp_timer_get_time());
                    if (decision == Decision::Wait) {
                        WaitUntil(check.due());
                        continue;
                    }
                    if (decision != Decision::Read) break;
                    const unsigned i = check.count() - 1;
                    result = FetchTelemetry(&session, &target, &operations[index],
                                            &timing.readback_http[i]);
                    const auto finish = esp_timer_get_time();
                    timing.readback_count = check.count();
                    timing.readback_elapsed_ms[i] = (finish - timing.cloud_acknowledged_us) / 1000;
                    const auto status = result == ESP_OK ? ReadStatus::Success :
                        result == ESP_ERR_INVALID_RESPONSE ? ReadStatus::Refused :
                        result == ESP_ERR_WIFI_NOT_CONNECT ? ReadStatus::Disconnected :
                        ReadStatus::Transport;
                    check.Observe(finish, status, check.Fresh(target.age_seconds),
                                  CommandConfirmed(target, command.type, command.value));
                }
            }
            const bool confirmed = check.result() == Result::Confirmed;
            updated.devices[index].updating = false;
            updated.devices[index].command_indeterminate =
                cloud_acknowledged && !confirmed;
            timing.outcome = confirmed
                                 ? CommandOutcome::kConfirmed
                                 : check.result() == Result::Indeterminate
                                       ? CommandOutcome::kIndeterminate
                                       : CommandOutcome::kError;
            timing.completed_us = static_cast<uint64_t>(esp_timer_get_time());
            timing.total_ms = static_cast<uint32_t>(
                (esp_timer_get_time() - command_started_us) / 1000);
            timing.free_heap = static_cast<uint32_t>(
                heap_caps_get_free_size(MALLOC_CAP_8BIT));
            timing.minimum_heap = static_cast<uint32_t>(
                heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT));
            timing.largest_block = static_cast<uint32_t>(
                heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
            timing.worker_stack_high_water = static_cast<uint32_t>(
                uxTaskGetStackHighWaterMark(nullptr));
            timing.transport = Difference(session.transport, transport_before);
            updated.last_command_timing = timing;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                snapshot_.devices[index] = updated.devices[index];
                snapshot_.last_command_timing = timing;
                snapshot_.state = result == ESP_OK ? ProvisioningState::kReady
                                                   : ProvisioningState::kFailed;
                std::snprintf(snapshot_.message.data(), snapshot_.message.size(),
                              "%s", confirmed
                                  ? "Command confirmed by Electra telemetry"
                                  : cloud_acknowledged
                                        ? "Command outcome is unknown; refresh before retrying"
                                        : "Command failed before cloud acknowledgement");
                ++snapshot_.generation;
            }
            continue;
        }
        if (command.type == CommandType::kCancel) {
            http_transport.Reset(true);
            SecureClear(session.phone.data(), session.phone.size());
            SecureClear(session.token.data(), session.token.size());
            SecureClear(session.sid.data(), session.sid.size());
            SetState(ProvisioningState::kAccountRequired,
                     "Enter the phone registered in Electra Smart");
            continue;
        }
        if (command.type == CommandType::kResume) {
            if (!LoadCredentials(&session)) {
                GenerateImei(&session.imei);
                SetState(ProvisioningState::kAccountRequired, "Enter the phone registered in Electra Smart");
                continue;
            }
            SetState(ProvisioningState::kDiscovering, "Validating saved Electra account");
        } else if (command.type == CommandType::kRequestOtp) {
            if (session.imei[0] == '\0') GenerateImei(&session.imei);
            CopyString(session.phone.data(), session.phone.size(), command.phone.data());
            SecureClear(command.phone.data(), command.phone.size());
            const int64_t now = esp_timer_get_time();
            if (session.last_otp_request_us != 0 &&
                now - session.last_otp_request_us < kOtpRetryDelayUs) {
                SetState(ProvisioningState::kAwaitingOtp,
                         "SMS was already requested; wait 60 seconds to resend");
                continue;
            }
            SetState(ProvisioningState::kRequestingOtp, "Requesting SMS code");
            const esp_err_t result = ApiRequestOtp(&session);
            if (result == ESP_OK) session.last_otp_request_us = now;
            SetState(result == ESP_OK ? ProvisioningState::kAwaitingOtp : ProvisioningState::kFailed,
                     result == ESP_OK ? "SMS sent; enter the code" : ErrorMessage(result));
            continue;
        } else if (command.type == CommandType::kResendOtp) {
            if (!IsValidPhone(session.phone.data())) {
                SetState(ProvisioningState::kAccountRequired,
                         "Enter the registered phone again");
                continue;
            }
            const int64_t now = esp_timer_get_time();
            if (session.last_otp_request_us != 0 &&
                now - session.last_otp_request_us < kOtpRetryDelayUs) {
                SetState(ProvisioningState::kAwaitingOtp,
                         "Wait 60 seconds before requesting another SMS");
                continue;
            }
            SetState(ProvisioningState::kRequestingOtp, "Requesting another SMS code");
            const esp_err_t result = ApiRequestOtp(&session);
            if (result == ESP_OK) session.last_otp_request_us = now;
            SetState(result == ESP_OK ? ProvisioningState::kAwaitingOtp : ProvisioningState::kFailed,
                     result == ESP_OK ? "New SMS sent; enter the latest code" : ErrorMessage(result));
            continue;
        } else if (command.type == CommandType::kSubmitOtp) {
            SetState(ProvisioningState::kValidatingOtp, "Checking SMS code");
            esp_err_t result = CheckOtp(&session, command.otp.data());
            SecureClear(command.otp.data(), command.otp.size());
            if (result == ESP_OK) result = ValidateToken(&session, true);
            if (result != ESP_OK) {
                SetState(result == ESP_ERR_INVALID_STATE ? ProvisioningState::kLockedOut : ProvisioningState::kFailed,
                         ErrorMessage(result));
                continue;
            }
            SetState(ProvisioningState::kDiscovering, "Discovering Electra air conditioners");
        } else if (command.type == CommandType::kCommit) {
            Snapshot copy = GetSnapshot();
            if (copy.selected_count == 0 || copy.selected_count > kMaximumSelectedDevices) {
                SetState(ProvisioningState::kSelectingDevices, "Select between one and six A/C units");
                continue;
            }
            esp_err_t result = ESP_OK;
            for (std::size_t index = 0; index < copy.device_count; ++index) {
                if (!copy.devices[index].selected) continue;
                const esp_err_t telemetry_result = FetchTelemetry(
                    &session, &copy.devices[index], &operations[index]);
                if (telemetry_result != ESP_OK) copy.devices[index].online = false;
            }
            result = SaveCredentials(session, copy);
            if (result == ESP_OK) {
                std::lock_guard<std::mutex> lock(mutex_);
                snapshot_ = copy;
                snapshot_.state = ProvisioningState::kReady;
                std::snprintf(snapshot_.message.data(), snapshot_.message.size(),
                              "Electra Smart connected");
                ++snapshot_.generation;
            } else {
                SetState(ProvisioningState::kFailed,
                         "Could not save Electra account securely");
            }
            continue;
        } else if (command.type == CommandType::kRefresh) {
            SetState(ProvisioningState::kDiscovering, "Refreshing Electra devices");
        }

        Snapshot updated = GetSnapshot();
        esp_err_t result;
        for (unsigned attempt = 1; ; ++attempt) {
            const auto before = session.transport;
            result = FetchDevices(&session, &updated);
            if (command.type != CommandType::kResume) break;
            const auto inventory = result != ESP_OK ?
                (session.transport.transport_failure_count != before.transport_failure_count ?
                    Inventory::Transport : Inventory::Fatal) :
                updated.device_count == 0 ? Inventory::Empty :
                updated.selected_count ? Inventory::Selected : Inventory::MissingSelection;
            const auto delay = StartupDelayMs(attempt, inventory);
            if (!delay) break;
            vTaskDelay(pdMS_TO_TICKS(delay));
        }
        if (result != ESP_OK) {
            SetState(result == ESP_ERR_INVALID_STATE ? ProvisioningState::kLockedOut : ProvisioningState::kFailed,
                     ErrorMessage(result));
            continue;
        }
        for (std::size_t index = 0; index < updated.device_count; ++index) {
            if (!updated.devices[index].selected) continue;
            const esp_err_t telemetry_result = FetchTelemetry(
                &session, &updated.devices[index], &operations[index]);
            if (telemetry_result != ESP_OK) updated.devices[index].online = false;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            snapshot_.devices = updated.devices;
            snapshot_.device_count = updated.device_count;
            snapshot_.selected_count = updated.selected_count;
            snapshot_.state = updated.selected_count > 0 ? ProvisioningState::kReady : ProvisioningState::kSelectingDevices;
            std::snprintf(snapshot_.message.data(), snapshot_.message.size(),
                          updated.device_count == 0 ? "No A/C units found in this account" :
                          updated.selected_count > 0 ? "Electra Smart connected" : "Select up to six A/C units");
            ++snapshot_.generation;
        }
    }
    http_transport.Reset(false);
    ClearSession(&session);
    vTaskDelete(nullptr);
}

}  // namespace electra_cloud
