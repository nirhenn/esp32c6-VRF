#include "wifi_manager.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include "esp_log.h"
#include "esp_check.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "lwip/ip6_addr.h"
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
#include <platform/CHIPDeviceLayer.h>
#include <platform/ESP32/NetworkCommissioningDriver.h>
#include "freertos/semphr.h"
#endif
#include "sdkconfig.h"

namespace {

constexpr char kTag[] = "wifi_manager";
constexpr char kNvsNamespace[] = "app_wifi";
constexpr char kNvsSsid[] = "ssid";
constexpr char kNvsPassword[] = "password";
constexpr char kNvsAuthMode[] = "authmode";
constexpr char kNvsDisabled[] = "disabled";
constexpr char kNvsUserOverride[] = "override";
constexpr EventBits_t kIntentionalDisconnectComplete = BIT0;
constexpr std::size_t kMaximumScanResults = 20;

#ifndef CONFIG_APP_WIFI_DEV_SSID
#define CONFIG_APP_WIFI_DEV_SSID ""
#endif

#ifndef CONFIG_APP_WIFI_DEV_PASSWORD
#define CONFIG_APP_WIFI_DEV_PASSWORD ""
#endif

#ifndef CONFIG_APP_WIFI_HOSTNAME
#define CONFIG_APP_WIFI_HOSTNAME "esp32c6"
#endif

#if CONFIG_APP_RELEASE_BUILD
static_assert(sizeof(CONFIG_APP_WIFI_DEV_SSID) == 1,
              "Release builds must not contain a developer Wi-Fi SSID");
static_assert(sizeof(CONFIG_APP_WIFI_DEV_PASSWORD) == 1,
              "Release builds must not contain a developer Wi-Fi password");
#endif

wifi_auth_mode_t DefaultAuthMode(const std::string &password)
{
    return password.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
}

int AuthStrength(wifi_auth_mode_t mode)
{
    switch (mode) {
        case WIFI_AUTH_OPEN: return 0;
        case WIFI_AUTH_WEP: return 1;
        case WIFI_AUTH_WPA_PSK: return 2;
        case WIFI_AUTH_WPA_WPA2_PSK: return 3;
        case WIFI_AUTH_WPA2_PSK: return 4;
        case WIFI_AUTH_WPA2_WPA3_PSK: return 5;
        case WIFI_AUTH_WPA3_PSK: return 6;
        case WIFI_AUTH_OWE: return 6;
        default: return -1;
    }
}

bool IsSupportedAuthMode(wifi_auth_mode_t mode)
{
    return mode == WIFI_AUTH_OPEN || mode == WIFI_AUTH_OWE ||
           AuthStrength(mode) >= AuthStrength(WIFI_AUTH_WPA2_PSK);
}

const char *DisconnectReason(int reason)
{
    switch (reason) {
        case WIFI_REASON_AUTH_FAIL:
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT:
            return "Authentication failed; check the password";
        case WIFI_REASON_NO_AP_FOUND:
            return "Network is no longer available";
        case WIFI_REASON_ASSOC_FAIL:
            return "Could not associate with the network";
        default:
            return "Connection failed";
    }
}

void ClearSecret(std::string &secret)
{
    volatile char *bytes = secret.empty() ? nullptr : secret.data();
    for (size_t index = 0; index < secret.size(); ++index) {
        bytes[index] = 0;
    }
    secret.clear();
}

void ClearSensitiveMemory(void *value, size_t length)
{
    volatile unsigned char *bytes =
        static_cast<volatile unsigned char *>(value);
    while (length-- > 0) {
        *bytes++ = 0;
    }
}

struct SensitiveWifiConfig {
    wifi_config_t value = {};

    ~SensitiveWifiConfig()
    {
        ClearSensitiveMemory(&value, sizeof(value));
    }
};

#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
struct MatterWifiRequest {
    bool power_only = false;
    bool enabled = true;
    const char *ssid = nullptr;
    const char *password = nullptr;
    uint8_t ssid_length = 0;
    uint8_t password_length = 0;
    CHIP_ERROR result = CHIP_ERROR_INTERNAL;
    SemaphoreHandle_t done = nullptr;
};

esp_err_t RunMatterWifiRequest(MatterWifiRequest *request)
{
    request->done = xSemaphoreCreateBinary();
    if (request->done == nullptr) return ESP_ERR_NO_MEM;
    CHIP_ERROR scheduled = chip::DeviceLayer::PlatformMgr().ScheduleWork(
        [](intptr_t argument) {
            auto *work = reinterpret_cast<MatterWifiRequest *>(argument);
            if (work->power_only) {
                if (work->enabled) {
                    const esp_err_t start = esp_wifi_start();
                    work->result = (start == ESP_OK || start == ESP_ERR_WIFI_CONN)
                        ? chip::DeviceLayer::ConnectivityMgr().SetWiFiStationMode(
                            chip::DeviceLayer::ConnectivityManager::kWiFiStationMode_Enabled)
                        : CHIP_ERROR_INTERNAL;
                } else {
                    work->result = chip::DeviceLayer::ConnectivityMgr().SetWiFiStationMode(
                        chip::DeviceLayer::ConnectivityManager::kWiFiStationMode_Disabled);
                    if (work->result == CHIP_NO_ERROR && esp_wifi_stop() != ESP_OK) {
                        work->result = CHIP_ERROR_INTERNAL;
                    }
                }
            } else {
                work->result = chip::DeviceLayer::NetworkCommissioning::
                    ESPWiFiDriver::GetInstance().ConnectWiFiNetwork(
                        work->ssid, work->ssid_length, work->password,
                        work->password_length);
            }
            xSemaphoreGive(work->done);
        }, reinterpret_cast<intptr_t>(request));
    if (scheduled != CHIP_NO_ERROR ||
        xSemaphoreTake(request->done, portMAX_DELAY) != pdTRUE) {
        vSemaphoreDelete(request->done);
        return scheduled == CHIP_NO_ERROR ? ESP_ERR_TIMEOUT : ESP_FAIL;
    }
    vSemaphoreDelete(request->done);
    return request->result == CHIP_NO_ERROR ? ESP_OK : ESP_FAIL;
}
#endif

std::string ReadNvsString(nvs_handle_t handle, const char *key)
{
    size_t length = 0;
    if (nvs_get_str(handle, key, nullptr, &length) != ESP_OK || length == 0) {
        return {};
    }
    std::vector<char> value(length);
    if (nvs_get_str(handle, key, value.data(), &length) != ESP_OK) {
        return {};
    }
    return value.data();
}

esp_err_t EraseApplicationCredentials()
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (err != ESP_OK) return err;
    for (const char *key : {kNvsSsid, kNvsPassword, kNvsAuthMode}) {
        err = nvs_erase_key(handle, key);
        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
        if (err != ESP_OK) break;
    }
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

}  // namespace

WifiManager &WifiManager::Instance()
{
    static WifiManager instance;
    return instance;
}

esp_err_t WifiManager::Initialize()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (initialized_) {
            return ESP_OK;
        }
    }

    disconnect_event_ = xEventGroupCreate();
    if (disconnect_event_ == nullptr) {
        SetFailure("Could not allocate Wi-Fi event state");
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        SetFailure("NVS initialization failed");
        return err;
    }

    err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        SetFailure("Network stack initialization failed");
        return err;
    }

    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        SetFailure("Event loop initialization failed");
        return err;
    }

    esp_netif_t *sta_netif = esp_netif_create_default_wifi_sta();
    if (sta_netif == nullptr) {
        SetFailure("Wi-Fi interface creation failed");
        return ESP_FAIL;
    }
    ESP_RETURN_ON_ERROR(esp_netif_set_hostname(sta_netif,
                                               CONFIG_APP_WIFI_HOSTNAME),
                        kTag, "Wi-Fi hostname configuration failed");
    ESP_LOGI(kTag, "Wi-Fi hostname: %s", CONFIG_APP_WIFI_HOSTNAME);

    wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init_config), kTag, "esp_wifi_init failed");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), kTag,
                        "esp_wifi_set_storage failed");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                   &EventHandler, this),
                        kTag, "Wi-Fi event registration failed");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                   &EventHandler, this),
                        kTag, "IP event registration failed");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_GOT_IP6,
                                                   &EventHandler, this),
                        kTag, "IPv6 event registration failed");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), kTag,
                        "Wi-Fi station mode failed");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), kTag, "Wi-Fi start failed");

    {
        std::lock_guard<std::mutex> lock(mutex_);
        initialized_ = true;
        user_disabled_ = LoadUserDisabled();
        enabled_ = !user_disabled_;
        message_ = "Ready to configure";
    }

    if (LoadUserDisabled()) {
        ESP_RETURN_ON_ERROR(esp_wifi_stop(), kTag, "Wi-Fi disable failed");
        std::lock_guard<std::mutex> lock(mutex_);
        state_ = WifiConnectionState::kIdle;
        stage_ = WifiConnectStage::kIdle;
        message_ = "Wi-Fi is off";
        return ESP_OK;
    }

    std::string ssid;
    std::string password;
    wifi_auth_mode_t auth_mode = WIFI_AUTH_OPEN;
    if (LoadCredentials(ssid, password, auth_mode)) {
        ESP_LOGI(kTag, "Connecting with credentials stored in NVS");
        esp_err_t connect_err =
            ConnectInternal(ssid, password, auth_mode, false);
        ClearSecret(password);
        return connect_err;
    }

    if (!HasUserOverride() && std::strlen(CONFIG_APP_WIFI_DEV_SSID) > 0) {
        ESP_LOGI(kTag, "Connecting with local developer credentials");
        return ConnectInternal(CONFIG_APP_WIFI_DEV_SSID,
                               CONFIG_APP_WIFI_DEV_PASSWORD,
                               DefaultAuthMode(CONFIG_APP_WIFI_DEV_PASSWORD),
                               false);
    }

    ESP_LOGI(kTag, "No credentials configured; touchscreen setup is available");
    return ESP_OK;
}

esp_err_t WifiManager::InitializeExistingStack()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (initialized_) {
            return ESP_OK;
        }
    }

    disconnect_event_ = xEventGroupCreate();
    if (disconnect_event_ == nullptr) {
        SetFailure("Could not allocate Wi-Fi event state");
        return ESP_ERR_NO_MEM;
    }

    esp_netif_t *sta_netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (sta_netif == nullptr) {
        SetFailure("Matter Wi-Fi interface is unavailable");
        return ESP_ERR_INVALID_STATE;
    }
    ESP_RETURN_ON_ERROR(esp_netif_set_hostname(sta_netif,
                                               CONFIG_APP_WIFI_HOSTNAME),
                        kTag, "Wi-Fi hostname configuration failed");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                   &EventHandler, this),
                        kTag, "Wi-Fi event registration failed");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                   &EventHandler, this),
                        kTag, "IP event registration failed");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_GOT_IP6,
                                                   &EventHandler, this),
                        kTag, "IPv6 event registration failed");

    SensitiveWifiConfig current;
    ESP_RETURN_ON_ERROR(esp_wifi_get_config(WIFI_IF_STA, &current.value), kTag,
                        "Reading Matter Wi-Fi configuration failed");
    const char *ssid_bytes =
        reinterpret_cast<const char *>(current.value.sta.ssid);
    const std::string configured_ssid(
        ssid_bytes, strnlen(ssid_bytes, sizeof(current.value.sta.ssid)));
    esp_netif_ip_info_t ip_info = {};
    const bool already_connected =
        !configured_ssid.empty() &&
        esp_netif_get_ip_info(sta_netif, &ip_info) == ESP_OK &&
        ip_info.ip.addr != 0;
    char current_ip[IP4ADDR_STRLEN_MAX] = {};
    if (already_connected) {
        std::snprintf(current_ip, sizeof(current_ip), IPSTR,
                      IP2STR(&ip_info.ip));
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        initialized_ = true;
        external_stack_owner_ = true;
        user_disabled_ = LoadUserDisabled();
        enabled_ = !user_disabled_;
        provisioned_ = !configured_ssid.empty();
        ssid_ = configured_ssid;
        state_ = already_connected
                     ? WifiConnectionState::kConnected
                     : (configured_ssid.empty()
                            ? WifiConnectionState::kIdle
                            : WifiConnectionState::kConnecting);
        ipv4_address_ = already_connected ? current_ip : "";
        stage_ = already_connected ? WifiConnectStage::kConnected
                                   : WifiConnectStage::kIdle;
        message_ = already_connected
                       ? "Connected to " + configured_ssid
                       : (configured_ssid.empty()
                              ? "Ready to configure"
                              : "Matter Wi-Fi configured: " + configured_ssid);
    }
    ESP_LOGI(kTag, "Attached to Matter-owned Wi-Fi station; hostname: %s",
             CONFIG_APP_WIFI_HOSTNAME);

    if (LoadUserDisabled()) {
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
        MatterWifiRequest request{};
        request.power_only = true;
        request.enabled = false;
        ESP_RETURN_ON_ERROR(RunMatterWifiRequest(&request), kTag,
                            "Matter Wi-Fi disable failed");
#else
        ESP_RETURN_ON_ERROR(esp_wifi_stop(), kTag, "Wi-Fi disable failed");
#endif
        std::lock_guard<std::mutex> lock(mutex_);
        state_ = WifiConnectionState::kIdle;
        stage_ = WifiConnectStage::kIdle;
        message_ = "Wi-Fi is off";
        return ESP_OK;
    }

    if (!configured_ssid.empty()) {
        return ESP_OK;
    }

    std::string ssid;
    std::string password;
    wifi_auth_mode_t auth_mode = WIFI_AUTH_OPEN;
    if (LoadCredentials(ssid, password, auth_mode)) {
        ESP_LOGI(kTag, "Connecting Matter transport with touchscreen credentials");
        const esp_err_t err = ConnectInternal(ssid, password, auth_mode, true);
        ClearSecret(password);
        return err;
    }
    if (!HasUserOverride() && std::strlen(CONFIG_APP_WIFI_DEV_SSID) > 0) {
        ESP_LOGI(kTag, "Connecting Matter transport with local developer credentials");
        return ConnectInternal(CONFIG_APP_WIFI_DEV_SSID,
                               CONFIG_APP_WIFI_DEV_PASSWORD,
                               DefaultAuthMode(CONFIG_APP_WIFI_DEV_PASSWORD),
                               false);
    }

    ESP_LOGI(kTag, "Matter Wi-Fi is unconfigured; touchscreen setup is available");
    return ESP_OK;
}

esp_err_t WifiManager::Scan()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!initialized_) {
            return ESP_ERR_INVALID_STATE;
        }
        if (!enabled_) {
            message_ = "Turn Wi-Fi on before scanning";
            return ESP_ERR_INVALID_STATE;
        }
        if (scanning_) {
            return ESP_OK;
        }
        scanning_ = true;
        stage_ = WifiConnectStage::kScanning;
        message_ = "Scanning for networks...";
    }

    wifi_scan_config_t config = {};
    config.show_hidden = false;
    config.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    config.scan_time.active.min = 120;
    config.scan_time.active.max = 500;
    ESP_LOGI(kTag, "Starting active 2.4 GHz Wi-Fi scan");
    esp_err_t err = esp_wifi_scan_start(&config, false);
    if (err != ESP_OK) {
        std::lock_guard<std::mutex> lock(mutex_);
        scanning_ = false;
        message_ = "Could not start Wi-Fi scan";
        ESP_LOGE(kTag, "Wi-Fi scan start failed: %s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t WifiManager::CancelScan()
{
    const esp_err_t err = esp_wifi_scan_stop();
    std::lock_guard<std::mutex> lock(mutex_);
    scanning_ = false;
    stage_ = state_ == WifiConnectionState::kConnected
                 ? WifiConnectStage::kConnected
                 : WifiConnectStage::kIdle;
    message_ = "Scan cancelled";
    return err == ESP_ERR_WIFI_STATE ? ESP_OK : err;
}

esp_err_t WifiManager::Connect(const WifiNetwork &network,
                               const std::string &password)
{
    return ConnectInternal(network.ssid, password, network.auth_mode, true);
}

esp_err_t WifiManager::ConnectInternal(const std::string &ssid,
                                       const std::string &password,
                                       wifi_auth_mode_t auth_mode,
                                       bool persist_on_success)
{
    if (ssid.empty() || ssid.size() > 32 || password.size() > 64) {
        SetFailure("Invalid SSID or password length");
        return ESP_ERR_INVALID_ARG;
    }
    if (!IsSupportedAuthMode(auth_mode)) {
        SetFailure("This network uses an unsupported or insecure auth mode");
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (auth_mode != WIFI_AUTH_OPEN && auth_mode != WIFI_AUTH_OWE &&
        password.size() < 8) {
        SetFailure("Secured networks require a valid password");
        return ESP_ERR_INVALID_ARG;
    }

    SensitiveWifiConfig config;
    std::memcpy(config.value.sta.ssid, ssid.data(), ssid.size());
    std::memcpy(config.value.sta.password, password.data(), password.size());
    config.value.sta.threshold.authmode = auth_mode;
    config.value.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    config.value.sta.pmf_cfg.capable = true;
    config.value.sta.pmf_cfg.required =
        auth_mode == WIFI_AUTH_WPA3_PSK || auth_mode == WIFI_AUTH_OWE;

    bool had_active_connection = false;
    SensitiveWifiConfig previous_config;
    const bool have_previous_config =
        esp_wifi_get_config(WIFI_IF_STA, &previous_config.value) == ESP_OK &&
        previous_config.value.sta.ssid[0] != 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!enabled_) {
            message_ = "Turn Wi-Fi on before connecting";
            return ESP_ERR_INVALID_STATE;
        }
        had_active_connection =
            state_ == WifiConnectionState::kConnecting ||
            state_ == WifiConnectionState::kConnected;
        state_ = WifiConnectionState::kIdle;
        stage_ = WifiConnectStage::kAssociating;
        message_ = "Switching Wi-Fi network...";
        switch_transaction_active_ = persist_on_success;
        previous_network_valid_ = have_previous_config;
        previous_ssid_.clear();
        ClearSecret(previous_password_);
        if (have_previous_config) {
            const char *old_ssid = reinterpret_cast<const char *>(
                previous_config.value.sta.ssid);
            const char *old_password = reinterpret_cast<const char *>(
                previous_config.value.sta.password);
            previous_ssid_.assign(old_ssid, strnlen(old_ssid,
                sizeof(previous_config.value.sta.ssid)));
            previous_password_.assign(old_password, strnlen(old_password,
                sizeof(previous_config.value.sta.password)));
            previous_auth_mode_ = previous_config.value.sta.threshold.authmode;
        }
    }
    esp_err_t err = ESP_OK;
    if (had_active_connection) {
        err = DisconnectIntentionally();
        if (err != ESP_OK) {
            SetFailure("Could not switch Wi-Fi network");
            return err;
        }
    }
    if (external_stack_owner_) {
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
        MatterWifiRequest request{};
        request.ssid = ssid.c_str();
        request.password = password.c_str();
        request.ssid_length = static_cast<uint8_t>(ssid.size());
        request.password_length = static_cast<uint8_t>(password.size());
        err = RunMatterWifiRequest(&request);
#else
        err = ESP_ERR_NOT_SUPPORTED;
#endif
    } else {
        err = esp_wifi_set_config(WIFI_IF_STA, &config.value);
    }
    if (err != ESP_OK) {
        if (persist_on_success && have_previous_config) {
            RestorePreviousNetwork("Could not configure the selected network");
        } else {
            SetFailure("Could not configure Wi-Fi network");
        }
        return err;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        ssid_ = ssid;
        ClearSecret(pending_password_);
        pending_password_ = password;
        auth_mode_ = auth_mode;
        persist_on_success_ = persist_on_success;
        retry_count_ = 0;
        ipv4_address_.clear();
        ipv6_addresses_.clear();
        state_ = WifiConnectionState::kConnecting;
        stage_ = WifiConnectStage::kAssociating;
        provisioned_ = true;
        message_ = "Connecting to " + ssid;
    }

    err = external_stack_owner_ ? ESP_OK : esp_wifi_connect();
    if (err != ESP_OK) {
        if (persist_on_success && have_previous_config) {
            RestorePreviousNetwork("Could not start the selected network");
        } else {
            SetFailure("Could not start Wi-Fi connection");
        }
    }
    return err;
}

esp_err_t WifiManager::DisconnectIntentionally()
{
    xEventGroupClearBits(disconnect_event_, kIntentionalDisconnectComplete);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        intentional_disconnect_pending_ = true;
    }

    esp_err_t err = esp_wifi_disconnect();
    if (err == ESP_ERR_WIFI_NOT_CONNECT) {
        std::lock_guard<std::mutex> lock(mutex_);
        intentional_disconnect_pending_ = false;
        return ESP_OK;
    }
    if (err != ESP_OK) {
        std::lock_guard<std::mutex> lock(mutex_);
        intentional_disconnect_pending_ = false;
        return err;
    }

    EventBits_t bits = xEventGroupWaitBits(
        disconnect_event_, kIntentionalDisconnectComplete, pdTRUE, pdFALSE,
        pdMS_TO_TICKS(1500));
    if ((bits & kIntentionalDisconnectComplete) == 0) {
        std::lock_guard<std::mutex> lock(mutex_);
        intentional_disconnect_pending_ = false;
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

esp_err_t WifiManager::SetEnabled(bool enabled)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!initialized_) return ESP_ERR_INVALID_STATE;
        if (enabled_ == enabled) return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(SaveUserDisabled(!enabled), kTag,
                        "Saving Wi-Fi power state failed");
    ESP_RETURN_ON_ERROR(SaveUserOverride(true), kTag,
                        "Saving Wi-Fi user choice failed");
    if (!enabled) {
        CancelScan();
        esp_err_t err = ESP_OK;
        if (external_stack_owner_) {
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
            MatterWifiRequest request{};
            request.power_only = true;
            request.enabled = false;
            err = RunMatterWifiRequest(&request);
#else
            err = ESP_ERR_NOT_SUPPORTED;
#endif
        } else {
            err = esp_wifi_stop();
        }
        std::lock_guard<std::mutex> lock(mutex_);
        enabled_ = false;
        user_disabled_ = true;
        state_ = WifiConnectionState::kIdle;
        stage_ = WifiConnectStage::kIdle;
        ipv4_address_.clear();
        ipv6_addresses_.clear();
        rssi_ = -127;
        message_ = err == ESP_OK ? "Wi-Fi is off" : "Could not turn Wi-Fi off";
        return err;
    }
    esp_err_t err = ESP_OK;
    if (external_stack_owner_) {
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
        MatterWifiRequest request{};
        request.power_only = true;
        request.enabled = true;
        err = RunMatterWifiRequest(&request);
#else
        err = ESP_ERR_NOT_SUPPORTED;
#endif
    } else {
        err = esp_wifi_start();
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        enabled_ = err == ESP_OK;
        user_disabled_ = err != ESP_OK;
        message_ = err == ESP_OK ? "Wi-Fi is on" : "Could not turn Wi-Fi on";
    }
    return err == ESP_OK ? Reconnect() : err;
}

esp_err_t WifiManager::Reconnect()
{
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
    bool external_owner = false;
#endif
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!enabled_) return ESP_ERR_INVALID_STATE;
        if (!provisioned_ && ssid_.empty()) return ESP_ERR_NOT_FOUND;
        state_ = WifiConnectionState::kConnecting;
        stage_ = WifiConnectStage::kAssociating;
        retry_count_ = 0;
        message_ = "Reconnecting...";
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
        external_owner = external_stack_owner_;
#endif
    }
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
    if (external_owner) {
        MatterWifiRequest request{};
        request.power_only = true;
        request.enabled = true;
        return RunMatterWifiRequest(&request);
    }
#endif
    return esp_wifi_connect();
}

void WifiManager::RestorePreviousNetwork(const char *reason)
{
    std::string ssid;
    std::string password;
    wifi_auth_mode_t auth_mode = WIFI_AUTH_OPEN;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!previous_network_valid_) {
            state_ = WifiConnectionState::kFailed;
            stage_ = WifiConnectStage::kFailed;
            message_ = reason;
            switch_transaction_active_ = false;
            ClearSecret(pending_password_);
            return;
        }
        ssid = previous_ssid_;
        password = previous_password_;
        auth_mode = previous_auth_mode_;
        switch_transaction_active_ = false;
        previous_network_valid_ = false;
    }
    SensitiveWifiConfig config;
    std::memcpy(config.value.sta.ssid, ssid.data(), ssid.size());
    std::memcpy(config.value.sta.password, password.data(), password.size());
    config.value.sta.threshold.authmode = auth_mode;
    config.value.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    config.value.sta.pmf_cfg.capable = true;
    config.value.sta.pmf_cfg.required =
        auth_mode == WIFI_AUTH_WPA3_PSK || auth_mode == WIFI_AUTH_OWE;
    esp_err_t connect_err = ESP_OK;
    if (external_stack_owner_) {
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
        MatterWifiRequest request{};
        request.ssid = ssid.c_str();
        request.password = password.c_str();
        request.ssid_length = static_cast<uint8_t>(ssid.size());
        request.password_length = static_cast<uint8_t>(password.size());
        connect_err = RunMatterWifiRequest(&request);
#else
        connect_err = ESP_ERR_NOT_SUPPORTED;
#endif
    } else {
        const esp_err_t set_err = esp_wifi_set_config(WIFI_IF_STA, &config.value);
        connect_err = set_err == ESP_OK ? esp_wifi_connect() : set_err;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ssid_ = ssid;
        auth_mode_ = auth_mode;
        state_ = connect_err == ESP_OK ? WifiConnectionState::kConnecting
                                      : WifiConnectionState::kFailed;
        stage_ = connect_err == ESP_OK ? WifiConnectStage::kAssociating
                                      : WifiConnectStage::kFailed;
        message_ = connect_err == ESP_OK
                       ? std::string(reason) + "; restoring previous network"
                       : std::string(reason) + "; restore failed";
        ClearSecret(pending_password_);
        ClearSecret(previous_password_);
        previous_ssid_.clear();
    }
    ClearSecret(password);
}

esp_err_t WifiManager::ForgetNetwork()
{
    bool had_active_connection = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        had_active_connection =
            state_ == WifiConnectionState::kConnecting ||
            state_ == WifiConnectionState::kConnected;
        state_ = WifiConnectionState::kIdle;
        retry_count_ = CONFIG_APP_WIFI_MAXIMUM_RETRY;
        ssid_.clear();
        ClearSecret(pending_password_);
        ipv4_address_.clear();
        ipv6_addresses_.clear();
        provisioned_ = false;
        persist_on_success_ = false;
        switch_transaction_active_ = false;
        previous_network_valid_ = false;
        previous_ssid_.clear();
        ClearSecret(previous_password_);
        message_ = "Forgetting saved network...";
    }
    esp_err_t disconnect_err = had_active_connection
                                   ? DisconnectIntentionally()
                                   : ESP_OK;
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
    if (external_stack_owner_) {
        MatterWifiRequest request{};
        const esp_err_t clear_err = RunMatterWifiRequest(&request);
        if (clear_err != ESP_OK) disconnect_err = clear_err;
    }
#endif

    nvs_handle_t handle;
    esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_erase_key(handle, kNvsSsid);
        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
        if (err == ESP_OK) err = nvs_erase_key(handle, kNvsPassword);
        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
        if (err == ESP_OK) err = nvs_erase_key(handle, kNvsAuthMode);
        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
        if (err == ESP_OK) err = nvs_set_u8(handle, kNvsUserOverride, 1);
        if (err == ESP_OK) err = nvs_set_u8(handle, kNvsDisabled, 0);
        if (err == ESP_OK) err = nvs_commit(handle);
        nvs_close(handle);
    }
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        message_ = err == ESP_OK ? "Saved network forgotten"
                                 : "Could not erase saved network";
    }
    return err != ESP_OK ? err : disconnect_err;
}

WifiSnapshot WifiManager::GetSnapshot() const
{
    wifi_ap_record_t ap = {};
    const bool have_ap = esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
    std::lock_guard<std::mutex> lock(mutex_);
    return {state_, stage_, enabled_, provisioned_, user_disabled_, scanning_,
            ssid_, CONFIG_APP_WIFI_HOSTNAME, ipv4_address_, ipv6_addresses_,
            have_ap ? ap.rssi : rssi_, have_ap ? ap.authmode : auth_mode_,
            message_, networks_,
            scan_generation_};
}

bool WifiManager::HasConfiguredNetwork() const
{
    std::string ssid;
    std::string password;
    wifi_auth_mode_t auth_mode = WIFI_AUTH_OPEN;
    const bool has_stored_credentials =
        LoadCredentials(ssid, password, auth_mode);
    ClearSecret(password);
    bool provisioned = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        provisioned = provisioned_;
    }
    return has_stored_credentials || provisioned ||
           (!HasUserOverride() && std::strlen(CONFIG_APP_WIFI_DEV_SSID) > 0);
}

void WifiManager::EventHandler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    static_cast<WifiManager *>(arg)->HandleEvent(event_base, event_id,
                                                 event_data);
}

void WifiManager::HandleEvent(esp_event_base_t event_base, int32_t event_id,
                              void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_CONNECTED) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (enabled_) {
            state_ = WifiConnectionState::kConnecting;
            stage_ = WifiConnectStage::kDhcp;
            message_ = "Connected; requesting an IP address...";
        }
        return;
    }

    if (event_base == IP_EVENT && event_id == IP_EVENT_GOT_IP6) {
        const auto *got_ip6 = static_cast<const ip_event_got_ip6_t *>(event_data);
        char address[IP6ADDR_STRLEN_MAX] = {};
        ip6addr_ntoa_r(reinterpret_cast<const ip6_addr_t *>(
                           &got_ip6->ip6_info.ip),
                       address, sizeof(address));
        std::lock_guard<std::mutex> lock(mutex_);
        if (std::find(ipv6_addresses_.begin(), ipv6_addresses_.end(), address) ==
            ipv6_addresses_.end()) {
            ipv6_addresses_.push_back(address);
        }
        return;
    }

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_SCAN_DONE) {
        uint16_t count = 0;
        esp_err_t err = esp_wifi_scan_get_ap_num(&count);
        if (err != ESP_OK) {
            ESP_LOGE(kTag, "Reading Wi-Fi scan count failed: %s",
                     esp_err_to_name(err));
            std::lock_guard<std::mutex> lock(mutex_);
            networks_.clear();
            scanning_ = false;
            ++scan_generation_;
            message_ = "Could not read Wi-Fi scan results";
            return;
        }

        const uint16_t scanned_count = count;
        std::vector<wifi_ap_record_t> records(count);
        if (count > 0) {
            err = esp_wifi_scan_get_ap_records(&count, records.data());
            if (err != ESP_OK) {
                ESP_LOGE(kTag, "Reading Wi-Fi scan records failed: %s",
                         esp_err_to_name(err));
                std::lock_guard<std::mutex> lock(mutex_);
                networks_.clear();
                scanning_ = false;
                ++scan_generation_;
                message_ = "Could not read Wi-Fi scan results";
                return;
            }
            records.resize(count);
        }

        std::vector<WifiNetwork> networks;
        networks.reserve(count);
        for (const auto &record : records) {
            const char *ssid_bytes =
                reinterpret_cast<const char *>(record.ssid);
            std::string ssid(
                ssid_bytes, strnlen(ssid_bytes, sizeof(record.ssid)));
            if (ssid.empty()) {
                continue;
            }
            auto duplicate = std::find_if(networks.begin(), networks.end(),
                                          [&ssid](const WifiNetwork &network) {
                                              return network.ssid == ssid;
                                          });
            if (duplicate == networks.end()) {
                networks.push_back({ssid, record.rssi, record.authmode,
                                    IsSupportedAuthMode(record.authmode)});
            } else if (AuthStrength(record.authmode) >
                           AuthStrength(duplicate->auth_mode) ||
                       (record.authmode == duplicate->auth_mode &&
                        record.rssi > duplicate->rssi)) {
                duplicate->rssi = record.rssi;
                duplicate->auth_mode = record.authmode;
                duplicate->supported = IsSupportedAuthMode(record.authmode);
            }
        }
        std::sort(networks.begin(), networks.end(),
                  [](const WifiNetwork &left, const WifiNetwork &right) {
                      return left.rssi > right.rssi;
                  });
        if (networks.size() > kMaximumScanResults) {
            networks.resize(kMaximumScanResults);
        }

        std::lock_guard<std::mutex> lock(mutex_);
        networks_ = std::move(networks);
        scanning_ = false;
        stage_ = state_ == WifiConnectionState::kConnected
                     ? WifiConnectStage::kConnected
                     : WifiConnectStage::kIdle;
        ++scan_generation_;
        if (!networks_.empty()) {
            message_ = "Select a network";
        } else if (scanned_count == 0) {
            message_ = "No 2.4 GHz networks found";
        } else {
            message_ = "No WPA2/WPA3 networks found";
        }
        ESP_LOGI(kTag, "Wi-Fi scan complete: scanned=%u supported=%u",
                 static_cast<unsigned>(scanned_count),
                 static_cast<unsigned>(networks_.size()));
        return;
    }

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        bool should_retry = false;
        bool delegated_to_external_owner = false;
        bool restore_previous = false;
        const auto *disconnected =
            static_cast<const wifi_event_sta_disconnected_t *>(event_data);
        const char *failure = DisconnectReason(disconnected != nullptr
                                                   ? disconnected->reason
                                                   : 0);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (intentional_disconnect_pending_) {
                intentional_disconnect_pending_ = false;
                xEventGroupSetBits(disconnect_event_,
                                   kIntentionalDisconnectComplete);
                return;
            }
            if (switch_transaction_active_ &&
                retry_count_ >= CONFIG_APP_WIFI_MAXIMUM_RETRY) {
                restore_previous = true;
            } else if (switch_transaction_active_) {
                ++retry_count_;
                state_ = WifiConnectionState::kConnecting;
                stage_ = WifiConnectStage::kAuthenticating;
                message_ = failure;
                ipv4_address_.clear();
                should_retry = true;
            } else if (external_stack_owner_) {
                state_ = ssid_.empty() ? WifiConnectionState::kIdle
                                       : WifiConnectionState::kConnecting;
                message_ = ssid_.empty()
                               ? "Ready to configure"
                               : "Connection lost; Matter is retrying...";
                ipv4_address_.clear();
                delegated_to_external_owner = true;
            } else if ((state_ == WifiConnectionState::kConnecting ||
                 state_ == WifiConnectionState::kConnected) &&
                retry_count_ < CONFIG_APP_WIFI_MAXIMUM_RETRY) {
                ++retry_count_;
                state_ = WifiConnectionState::kConnecting;
                stage_ = WifiConnectStage::kAuthenticating;
                message_ = "Connection lost; retrying...";
                ipv4_address_.clear();
                should_retry = true;
            } else if (state_ != WifiConnectionState::kIdle) {
                state_ = WifiConnectionState::kFailed;
                stage_ = WifiConnectStage::kFailed;
                message_ = failure;
                ipv4_address_.clear();
                persist_on_success_ = false;
                ClearSecret(pending_password_);
            }
        }
        if (restore_previous) {
            RestorePreviousNetwork(failure);
            return;
        }
        if (delegated_to_external_owner) {
            return;
        }
        if (should_retry) {
            if (external_stack_owner_) {
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
                MatterWifiRequest request{};
                request.power_only = true;
                request.enabled = true;
                RunMatterWifiRequest(&request);
#endif
            } else {
                esp_wifi_connect();
            }
        }
        return;
    }

    if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        const auto *got_ip = static_cast<const ip_event_got_ip_t *>(event_data);
        char address[16];
        std::snprintf(address, sizeof(address), IPSTR,
                      IP2STR(&got_ip->ip_info.ip));

        bool persist = false;
        bool external_stack_owner = false;
        std::string ssid;
        std::string password;
        wifi_auth_mode_t auth_mode = WIFI_AUTH_OPEN;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            external_stack_owner = external_stack_owner_;
        }
        std::string observed_ssid;
        if (external_stack_owner) {
            SensitiveWifiConfig current;
            if (esp_wifi_get_config(WIFI_IF_STA, &current.value) == ESP_OK) {
                const char *ssid_bytes =
                    reinterpret_cast<const char *>(current.value.sta.ssid);
                observed_ssid.assign(
                    ssid_bytes,
                    strnlen(ssid_bytes, sizeof(current.value.sta.ssid)));
            }
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (state_ != WifiConnectionState::kConnecting &&
                state_ != WifiConnectionState::kConnected &&
                (!external_stack_owner || observed_ssid.empty())) {
                ESP_LOGW(kTag, "Ignoring stale IP event after disconnect");
                return;
            }
            if (!observed_ssid.empty()) {
                ssid_ = observed_ssid;
            }
            state_ = WifiConnectionState::kConnected;
            stage_ = persist_on_success_ ? WifiConnectStage::kCommitting
                                         : WifiConnectStage::kConnected;
            retry_count_ = 0;
            ipv4_address_ = address;
            message_ = "Connected to " + ssid_ + " (" + ipv4_address_ + ")";
            persist = persist_on_success_;
            ssid = ssid_;
            password = pending_password_;
            auth_mode = auth_mode_;
            persist_on_success_ = false;
        }
        if (persist) {
            esp_err_t save_err = external_stack_owner
                                     ? EraseApplicationCredentials()
                                     : SaveCredentials(ssid, password, auth_mode);
            if (save_err != ESP_OK) {
                ESP_LOGE(kTag, "Connected, but saving credentials failed: %s",
                         esp_err_to_name(save_err));
                std::lock_guard<std::mutex> lock(mutex_);
                message_ = "Connected, but credentials were not saved";
                stage_ = WifiConnectStage::kFailed;
            } else {
                SaveUserOverride(true);
            }
        }
        ClearSecret(password);
        std::lock_guard<std::mutex> lock(mutex_);
        ClearSecret(pending_password_);
        ClearSecret(previous_password_);
        previous_ssid_.clear();
        previous_network_valid_ = false;
        switch_transaction_active_ = false;
        provisioned_ = true;
        stage_ = WifiConnectStage::kConnected;
    }
}

bool WifiManager::LoadCredentials(std::string &ssid,
                                  std::string &password,
                                  wifi_auth_mode_t &auth_mode) const
{
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }
    ssid = ReadNvsString(handle, kNvsSsid);
    password = ReadNvsString(handle, kNvsPassword);
    uint8_t stored_auth_mode = 0;
    if (nvs_get_u8(handle, kNvsAuthMode, &stored_auth_mode) == ESP_OK &&
        stored_auth_mode < WIFI_AUTH_MAX &&
        IsSupportedAuthMode(static_cast<wifi_auth_mode_t>(stored_auth_mode))) {
        auth_mode = static_cast<wifi_auth_mode_t>(stored_auth_mode);
    } else {
        auth_mode = DefaultAuthMode(password);
    }
    nvs_close(handle);

    const bool password_valid =
        auth_mode == WIFI_AUTH_OPEN || auth_mode == WIFI_AUTH_OWE ||
        password.size() >= 8;
    const bool credentials_valid = !ssid.empty() && ssid.size() <= 32 &&
                                   password.size() <= 64 && password_valid;
    if (!credentials_valid) {
        ESP_LOGW(kTag, "Ignoring invalid credentials stored in NVS");
        ssid.clear();
        ClearSecret(password);
    }
    return credentials_valid;
}

esp_err_t WifiManager::SaveCredentials(const std::string &ssid,
                                       const std::string &password,
                                       wifi_auth_mode_t auth_mode) const
{
    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open(kNvsNamespace, NVS_READWRITE, &handle),
                        kTag, "Opening Wi-Fi NVS namespace failed");
    esp_err_t err = nvs_set_str(handle, kNvsSsid, ssid.c_str());
    if (err == ESP_OK) {
        err = nvs_set_str(handle, kNvsPassword, password.c_str());
    }
    if (err == ESP_OK) {
        err = nvs_set_u8(handle, kNvsAuthMode,
                         static_cast<uint8_t>(auth_mode));
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}

bool WifiManager::LoadUserDisabled() const
{
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) return false;
    uint8_t disabled = 0;
    const esp_err_t err = nvs_get_u8(handle, kNvsDisabled, &disabled);
    nvs_close(handle);
    return err == ESP_OK && disabled != 0;
}

esp_err_t WifiManager::SaveUserDisabled(bool disabled) const
{
    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open(kNvsNamespace, NVS_READWRITE, &handle),
                        kTag, "Opening Wi-Fi preferences failed");
    esp_err_t err = nvs_set_u8(handle, kNvsDisabled, disabled ? 1 : 0);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

bool WifiManager::HasUserOverride() const
{
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) return false;
    uint8_t value = 0;
    const esp_err_t err = nvs_get_u8(handle, kNvsUserOverride, &value);
    nvs_close(handle);
    return err == ESP_OK && value != 0;
}

esp_err_t WifiManager::SaveUserOverride(bool value) const
{
    nvs_handle_t handle;
    ESP_RETURN_ON_ERROR(nvs_open(kNvsNamespace, NVS_READWRITE, &handle),
                        kTag, "Opening Wi-Fi preferences failed");
    esp_err_t err = nvs_set_u8(handle, kNvsUserOverride, value ? 1 : 0);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

void WifiManager::SetFailure(const char *message)
{
    std::lock_guard<std::mutex> lock(mutex_);
    state_ = WifiConnectionState::kFailed;
    stage_ = WifiConnectStage::kFailed;
    message_ = message;
    persist_on_success_ = false;
    switch_transaction_active_ = false;
    previous_network_valid_ = false;
    previous_ssid_.clear();
    ClearSecret(pending_password_);
    ClearSecret(previous_password_);
}
