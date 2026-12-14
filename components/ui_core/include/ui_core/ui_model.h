#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "zone_core/zone_types.h"

namespace ui_core {

constexpr std::size_t kDashboardCardsPerPage = 4;
constexpr std::size_t kMaximumDashboardPages =
    (zone_core::kMaxEnabledZones + kDashboardCardsPerPage - 1) /
    kDashboardCardsPerPage;

enum class UiProfile : uint8_t {
    kZigbeeMatter = 0,
    kZigbeeHap,
    kZigbeeProbe,
};

enum class UiScreen : uint8_t {
    kHome = 0,
    kZones,
    kZoneDetail,
    kIdle,
    kSetup,
    kWifi,
    kHvac,
    kZigbee,
    kMatterOrHap,
    kDisplay,
    kDevice,
    kDiagnostics,
    kRecovery,
};

enum class UiSubsystemState : uint8_t {
    kNotConfigured = 0,
    kConnecting,
    kReady,
    kAttention,
    kOffline,
};

enum class UiZoneState : uint8_t {
    kWaiting = 0,
    kConfirmed,
    kSending,
    kRejected,
    kStale,
    kOffline,
    kMissing,
};

enum class UiFault : uint8_t {
    kNone = 0,
    kActionQueueFull,
    kCommandTimedOut,
    kCommandRejected,
    kControllerUnavailable,
    kInvalidConfiguration,
};

enum UiChange : uint32_t {
    kUiChangeNone = 0,
    kUiChangeNavigation = 1U << 0,
    kUiChangeZones = 1U << 1,
    kUiChangeConnectivity = 1U << 2,
    kUiChangeSetup = 1U << 3,
    kUiChangeFault = 1U << 4,
    kUiChangeDisplay = 1U << 5,
    kUiChangeProfile = 1U << 6,
    kUiChangeAll = (1U << 7) - 1U,
};

struct UiConnectivity {
    UiSubsystemState wifi = UiSubsystemState::kNotConfigured;
    UiSubsystemState ccm = UiSubsystemState::kNotConfigured;
    UiSubsystemState zigbee = UiSubsystemState::kNotConfigured;
    UiSubsystemState ecosystem = UiSubsystemState::kNotConfigured;
};

struct UiZoneModel {
    zone_core::ZoneId id = zone_core::kInvalidZoneId;
    std::array<char, zone_core::kZoneNameCapacity> name{};
    std::array<char, zone_core::kRoomNameCapacity> room{};
    UiZoneState state = UiZoneState::kWaiting;
    zone_core::HvacMode confirmed_mode = zone_core::HvacMode::kOff;
    zone_core::FanMode confirmed_fan = zone_core::FanMode::kAuto;
    bool confirmed_power = false;
    int16_t local_temperature_centi_c = 0;
    int16_t confirmed_setpoint_centi_c = 0;
    int16_t requested_setpoint_centi_c = 0;
    zone_core::FieldMask requested_fields = 0;
    uint32_t confirmed_version = 0;
    int64_t last_success_us = 0;
};

struct UiModel {
    UiProfile profile = UiProfile::kZigbeeProbe;
    UiScreen screen = UiScreen::kHome;
    UiScreen screen_before_idle = UiScreen::kHome;
    UiConnectivity connectivity{};
    std::array<UiZoneModel, zone_core::kMaxEnabledZones> zones{};
    std::size_t zone_count = 0;
    std::size_t dashboard_page = 0;
    std::size_t selected_zone = 0;
    uint8_t setup_step = 0;
    bool setup_complete = false;
    bool display_dimmed = false;
    bool display_off = false;
    bool wallpaper_enabled = true;
    UiFault fault = UiFault::kNone;
};

enum class UiModelStatus : uint8_t {
    kOk = 0,
    kInvalidArgument,
    kCapacityExceeded,
};

UiZoneState DeriveZoneState(const zone_core::ZoneSnapshot &snapshot);
const char *ZoneStateLabel(UiZoneState state);
std::size_t DashboardPageCount(std::size_t enabled_zone_count);
UiModelStatus BuildZoneModels(const zone_core::ZoneSnapshot *snapshots,
                              std::size_t count, UiModel *model);
uint32_t CalculateChangeMask(const UiModel &before, const UiModel &after);

static_assert(std::is_trivially_copyable<UiModel>::value,
              "UI snapshots must remain fixed and value-copyable");

}  // namespace ui_core
