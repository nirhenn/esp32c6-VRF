#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "esp_err.h"
#include "esp_event.h"
#include "esp_wifi_types.h"
#include "freertos/event_groups.h"

enum class WifiConnectionState {
    kIdle,
    kConnecting,
    kConnected,
    kFailed,
};

struct WifiNetwork {
    std::string ssid;
    int8_t rssi;
    wifi_auth_mode_t auth_mode;
};

struct WifiSnapshot {
    WifiConnectionState state;
    bool scanning;
    std::string ssid;
    std::string ip_address;
    std::string message;
    std::vector<WifiNetwork> networks;
    uint32_t scan_generation;
};

class WifiManager {
public:
    static WifiManager &Instance();

    esp_err_t Initialize();
    // Attach to a Wi-Fi station already initialized by ESP-Matter/CHIP. This
    // never creates a second netif, initializes Wi-Fi, or changes its mode.
    esp_err_t InitializeExistingStack();
    esp_err_t Scan();
    esp_err_t Connect(const WifiNetwork &network,
                      const std::string &password);
    esp_err_t ForgetNetwork();

    WifiSnapshot GetSnapshot() const;
    bool HasConfiguredNetwork() const;

private:
    WifiManager() = default;
    WifiManager(const WifiManager &) = delete;
    WifiManager &operator=(const WifiManager &) = delete;

    static void EventHandler(void *arg, esp_event_base_t event_base,
                             int32_t event_id, void *event_data);
    void HandleEvent(esp_event_base_t event_base, int32_t event_id,
                     void *event_data);
    esp_err_t ConnectInternal(const std::string &ssid,
                              const std::string &password,
                              wifi_auth_mode_t auth_mode,
                              bool persist_on_success);
    esp_err_t DisconnectIntentionally();
    bool LoadCredentials(std::string &ssid, std::string &password,
                         wifi_auth_mode_t &auth_mode) const;
    esp_err_t SaveCredentials(const std::string &ssid,
                              const std::string &password,
                              wifi_auth_mode_t auth_mode) const;
    void SetFailure(const char *message);

    mutable std::mutex mutex_;
    WifiConnectionState state_ = WifiConnectionState::kIdle;
    bool initialized_ = false;
    bool external_stack_owner_ = false;
    bool scanning_ = false;
    bool intentional_disconnect_pending_ = false;
    bool persist_on_success_ = false;
    unsigned retry_count_ = 0;
    wifi_auth_mode_t auth_mode_ = WIFI_AUTH_OPEN;
    EventGroupHandle_t disconnect_event_ = nullptr;
    std::string pending_password_;
    std::string ssid_;
    std::string ip_address_;
    std::string message_ = "Not connected";
    std::vector<WifiNetwork> networks_;
    uint32_t scan_generation_ = 0;
};
