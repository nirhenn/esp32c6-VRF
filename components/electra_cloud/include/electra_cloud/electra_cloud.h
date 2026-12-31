#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>

#include "electra_cloud/benchmark.h"
#include "esp_err.h"
#include "electra_cloud/http_transport.h"

namespace electra_cloud {

constexpr std::size_t kMaximumDevices = 20;
constexpr std::size_t kMaximumSelectedDevices = 6;
constexpr std::size_t kPhoneCapacity = 16;
constexpr std::size_t kOtpCapacity = 9;

enum class ProvisioningState : uint8_t {
    kStarting,
    kAccountRequired,
    kRequestingOtp,
    kAwaitingOtp,
    kValidatingOtp,
    kDiscovering,
    kSelectingDevices,
    kReady,
    kLockedOut,
    kFailed,
};

struct Device {
    std::array<char, 40> id{};
    std::array<char, 48> name{};
    bool selected = false;
    bool telemetry_valid = false;
    bool online = false;
    bool power = false;
    bool updating = false;
    bool command_indeterminate = false;
    int age_seconds = -1;
    uint64_t telemetry_updated_us = 0;
    int16_t room_temperature_centi_c = 0;
    int16_t setpoint_centi_c = 2200;
    uint8_t mode = 0;
    uint8_t fan = 0;
};

struct Snapshot {
    ProvisioningState state = ProvisioningState::kStarting;
    std::array<Device, kMaximumDevices> devices{};
    std::size_t device_count = 0;
    std::size_t selected_count = 0;
    uint32_t generation = 0;
    uint32_t retry_after_seconds = 0;
    CommandTiming last_command_timing{};
    std::array<char, 128> message{};
};

bool IsValidPhone(const char *phone);
bool IsValidOtp(const char *otp);

class Manager {
public:
    static Manager &Instance();

    esp_err_t Initialize();
    esp_err_t RequestOtp(const char *phone);
    esp_err_t SubmitOtp(const char *otp);
    esp_err_t ResendOtp();
    esp_err_t SetSelected(std::size_t index, bool selected);
    esp_err_t CommitSelection();
    esp_err_t RefreshDevices();
    esp_err_t SetPower(std::size_t index, bool power,
                       int64_t action_enqueued_us = 0,
                       const char *expected_device_id = nullptr);
    esp_err_t SetMode(std::size_t index, uint8_t mode,
                      int64_t action_enqueued_us = 0,
                      const char *expected_device_id = nullptr);
    esp_err_t SetFan(std::size_t index, uint8_t fan,
                     int64_t action_enqueued_us = 0,
                     const char *expected_device_id = nullptr);
    esp_err_t SetSetpoint(std::size_t index, int16_t centi_celsius,
                          int64_t action_enqueued_us = 0,
                          const char *expected_device_id = nullptr);
    esp_err_t CancelProvisioning();
    esp_err_t ResetAccount();
#if CONFIG_APP_ELECTRA_RECOVERY_PROBE
    esp_err_t QueueRecovery();
#endif
    void NotifyNetworkLost();
    Snapshot GetSnapshot() const;

private:
    Manager() = default;
    static void WorkerEntry(void *context);
    void Worker();
    void SetState(ProvisioningState state, const char *message);

    mutable std::mutex mutex_;
    Snapshot snapshot_{};
    NetworkLossSignal network_loss_{};
    void *queue_ = nullptr;
    bool initialized_ = false;
};

}  // namespace electra_cloud
