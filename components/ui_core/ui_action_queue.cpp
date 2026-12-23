#include "ui_core/ui_action_queue.h"

namespace ui_core {
namespace {

bool RequiresZone(UiActionType type)
{
    switch (type) {
        case UiActionType::kOpenZone:
        case UiActionType::kSetPower:
        case UiActionType::kSetMode:
        case UiActionType::kSetFan:
        case UiActionType::kSetCoolingSetpoint:
        case UiActionType::kSetHeatingSetpoint:
        case UiActionType::kRetryZone:
            return true;
        default:
            return false;
    }
}

bool IsKnownActionType(UiActionType type)
{
    switch (type) {
        case UiActionType::kNavigate:
        case UiActionType::kSelectDashboardPage:
        case UiActionType::kOpenZone:
        case UiActionType::kSetPower:
        case UiActionType::kSetMode:
        case UiActionType::kSetFan:
        case UiActionType::kSetCoolingSetpoint:
        case UiActionType::kSetHeatingSetpoint:
        case UiActionType::kRetryZone:
        case UiActionType::kBeginSetup:
        case UiActionType::kAdvanceSetup:
        case UiActionType::kDeferSetup:
        case UiActionType::kBeginWifiScan:
        case UiActionType::kCancelWifiScan:
        case UiActionType::kSetWifiEnabled:
        case UiActionType::kReconnectWifi:
        case UiActionType::kSelectWifiNetwork:
        case UiActionType::kSubmitWifiPassword:
        case UiActionType::kWifiBack:
        case UiActionType::kForgetWifi:
        case UiActionType::kBeginControllerScan:
        case UiActionType::kCancelControllerScan:
        case UiActionType::kBeginManualControllerEntry:
        case UiActionType::kConfirmController:
        case UiActionType::kElectraRequestOtp:
        case UiActionType::kElectraSubmitOtp:
        case UiActionType::kElectraResendOtp:
        case UiActionType::kElectraCancel:
        case UiActionType::kElectraExit:
        case UiActionType::kElectraToggleDevice:
        case UiActionType::kElectraCommitDevices:
        case UiActionType::kElectraRefreshDevices:
        case UiActionType::kElectraResetAccount:
        case UiActionType::kBeginZigbeePairing:
        case UiActionType::kBeginEcosystemPairing:
        case UiActionType::kAdjustBrightness:
        case UiActionType::kToggleWallpaper:
        case UiActionType::kSetFavoriteZone:
        case UiActionType::kPreviewIdle:
        case UiActionType::kWakeDisplay:
        case UiActionType::kConfirmScopedReset:
            return true;
    }
    return false;
}

bool IsKnownScreen(UiScreen screen)
{
    return screen >= UiScreen::kHome && screen <= UiScreen::kRecovery;
}

bool IsKnownResetScope(UiResetScope scope)
{
    return scope >= UiResetScope::kCcm && scope <= UiResetScope::kFactory;
}

}  // namespace

bool IsValidAction(const UiAction &action)
{
    if (!IsKnownActionType(action.type)) {
        return false;
    }
    if (RequiresZone(action.type) &&
        action.zone_id == zone_core::kInvalidZoneId) {
        return false;
    }
    switch (action.type) {
        case UiActionType::kNavigate:
            return IsKnownScreen(action.screen);
        case UiActionType::kSelectDashboardPage:
            return action.value >= 0 &&
                   static_cast<std::size_t>(action.value) <
                       kMaximumDashboardPages;
        case UiActionType::kSetPower:
            return action.value == 0 || action.value == 1;
        case UiActionType::kSetWifiEnabled:
            return action.value == 0 || action.value == 1;
        case UiActionType::kSelectWifiNetwork:
            return action.value >= 0 && action.value < 20;
        case UiActionType::kElectraToggleDevice:
            return action.value >= 0 && action.value < 20;
        case UiActionType::kSetMode:
            return zone_core::IsValidHvacMode(
                static_cast<zone_core::HvacMode>(action.value));
        case UiActionType::kSetFan:
            return zone_core::IsValidFanMode(
                static_cast<zone_core::FanMode>(action.value));
        case UiActionType::kSetCoolingSetpoint:
        case UiActionType::kSetHeatingSetpoint:
            return action.value >= zone_core::kMinimumSetpointCentiC &&
                   action.value <= zone_core::kMaximumSetpointCentiC;
        case UiActionType::kConfirmScopedReset:
            return IsKnownResetScope(action.reset_scope) &&
                   (action.reset_scope != UiResetScope::kZone ||
                    action.zone_id != zone_core::kInvalidZoneId);
        case UiActionType::kAdjustBrightness:
            return action.value >= -20 && action.value <= 20;
        case UiActionType::kSetFavoriteZone:
            return action.value >= 0 &&
                   static_cast<std::size_t>(action.value) <
                       zone_core::kMaxEnabledZones;
        default:
            return true;
    }
}

UiActionStatus UiActionQueue::Push(const UiAction &action)
{
    if (!IsValidAction(action)) {
        return UiActionStatus::kInvalid;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (size_ == actions_.size()) {
        return UiActionStatus::kFull;
    }
    const std::size_t tail = (head_ + size_) % actions_.size();
    actions_[tail] = action;
    ++size_;
    return UiActionStatus::kOk;
}

UiActionStatus UiActionQueue::Pop(UiAction *action)
{
    if (action == nullptr) {
        return UiActionStatus::kInvalid;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (size_ == 0) {
        return UiActionStatus::kEmpty;
    }
    *action = actions_[head_];
    head_ = (head_ + 1) % actions_.size();
    --size_;
    return UiActionStatus::kOk;
}

std::size_t UiActionQueue::Size() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return size_;
}

bool UiActionQueue::Empty() const
{
    return Size() == 0;
}

}  // namespace ui_core
