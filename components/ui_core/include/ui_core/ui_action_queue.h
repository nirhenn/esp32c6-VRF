#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "ui_core/ui_model.h"

namespace ui_core {

constexpr std::size_t kUiActionQueueCapacity = 16;

enum class UiActionType : uint8_t {
    kNavigate = 0,
    kSelectDashboardPage,
    kOpenZone,
    kSetPower,
    kSetMode,
    kSetFan,
    kSetCoolingSetpoint,
    kSetHeatingSetpoint,
    kRetryZone,
    kBeginSetup,
    kAdvanceSetup,
    kDeferSetup,
    kBeginWifiScan,
    kCancelWifiScan,
    kSetWifiEnabled,
    kReconnectWifi,
    kSelectWifiNetwork,
    kSubmitWifiPassword,
    kWifiBack,
    kForgetWifi,
    kBeginControllerScan,
    kCancelControllerScan,
    kBeginManualControllerEntry,
    kConfirmController,
    kElectraRequestOtp,
    kElectraSubmitOtp,
    kElectraResendOtp,
    kElectraCancel,
    kElectraExit,
    kElectraToggleDevice,
    kElectraCommitDevices,
    kElectraRefreshDevices,
    kElectraResetAccount,
    kBeginZigbeePairing,
    kBeginEcosystemPairing,
    kAdjustBrightness,
    kToggleWallpaper,
    kSetFavoriteZone,
    kPreviewIdle,
    kWakeDisplay,
    kConfirmScopedReset,
};

enum class UiResetScope : uint8_t {
    kNone = 0,
    kCcm,
    kWifi,
    kMatter,
    kHapPairings,
    kZigbee,
    kZone,
    kFactory,
};

struct UiAction {
    UiActionType type = UiActionType::kNavigate;
    zone_core::ZoneId zone_id = zone_core::kInvalidZoneId;
    UiScreen screen = UiScreen::kHome;
    UiResetScope reset_scope = UiResetScope::kNone;
    int32_t value = 0;
    // Monotonic timestamp captured at the production queue boundary. It is
    // diagnostic-only and contains no user, zone, or account identity.
    int64_t enqueued_at_us = 0;
};

enum class UiActionStatus : uint8_t {
    kOk = 0,
    kInvalid,
    kFull,
    kEmpty,
};

bool IsValidAction(const UiAction &action);

static_assert(std::is_trivially_copyable<UiAction>::value,
              "UI actions must contain values, never owned pointers");

class UiActionQueue {
public:
    UiActionStatus Push(const UiAction &action);
    UiActionStatus Pop(UiAction *action);
    std::size_t Size() const;
    bool Empty() const;

private:
    mutable std::mutex mutex_;
    std::array<UiAction, kUiActionQueueCapacity> actions_{};
    std::size_t head_ = 0;
    std::size_t size_ = 0;
};

}  // namespace ui_core
