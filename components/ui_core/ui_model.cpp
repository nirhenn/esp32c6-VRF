#include "ui_core/ui_model.h"

#include <algorithm>
#include <cstring>

namespace ui_core {
namespace {

bool IsPending(zone_core::CommandStatus status)
{
    return status == zone_core::CommandStatus::kPending ||
           status == zone_core::CommandStatus::kDispatched;
}

bool IsRejected(zone_core::CommandStatus status)
{
    return status == zone_core::CommandStatus::kRejected ||
           status == zone_core::CommandStatus::kTimedOut ||
           status == zone_core::CommandStatus::kFailed;
}

int16_t ConfirmedSetpoint(const zone_core::ZoneSnapshot &snapshot)
{
    return snapshot.confirmed.values.mode == zone_core::HvacMode::kHeat
               ? snapshot.confirmed.values.heating_setpoint_centi_c
               : snapshot.confirmed.values.cooling_setpoint_centi_c;
}

int16_t RequestedSetpoint(const zone_core::ZoneSnapshot &snapshot)
{
    if ((snapshot.requested.fields & zone_core::kFieldHeatingSetpoint) != 0) {
        return snapshot.requested.values.heating_setpoint_centi_c;
    }
    return snapshot.requested.values.cooling_setpoint_centi_c;
}

bool ConnectivityEqual(const UiConnectivity &left, const UiConnectivity &right)
{
    return left.wifi == right.wifi && left.ccm == right.ccm &&
           left.zigbee == right.zigbee && left.ecosystem == right.ecosystem;
}

bool ZoneEqual(const UiZoneModel &left, const UiZoneModel &right)
{
    return left.id == right.id && left.name == right.name &&
           left.room == right.room && left.state == right.state &&
           left.confirmed_mode == right.confirmed_mode &&
           left.confirmed_fan == right.confirmed_fan &&
           left.confirmed_power == right.confirmed_power &&
           left.local_temperature_centi_c == right.local_temperature_centi_c &&
           left.confirmed_setpoint_centi_c ==
               right.confirmed_setpoint_centi_c &&
           left.requested_setpoint_centi_c ==
               right.requested_setpoint_centi_c &&
           left.requested_fields == right.requested_fields &&
           left.confirmed_version == right.confirmed_version &&
           left.last_success_us == right.last_success_us;
}

bool ZonesEqual(const UiModel &left, const UiModel &right)
{
    if (left.zone_count != right.zone_count) {
        return false;
    }
    for (std::size_t index = 0; index < left.zone_count; ++index) {
        if (!ZoneEqual(left.zones[index], right.zones[index])) {
            return false;
        }
    }
    return true;
}

}  // namespace

UiZoneState DeriveZoneState(const zone_core::ZoneSnapshot &snapshot)
{
    if (snapshot.confirmed.missing) {
        return UiZoneState::kMissing;
    }
    if (!snapshot.confirmed.initialized) {
        return UiZoneState::kWaiting;
    }
    if (!snapshot.confirmed.online) {
        return UiZoneState::kOffline;
    }
    if (snapshot.stale) {
        return UiZoneState::kStale;
    }
    if (IsPending(snapshot.requested.status)) {
        return UiZoneState::kSending;
    }
    if (IsRejected(snapshot.requested.status)) {
        return UiZoneState::kRejected;
    }
    return UiZoneState::kConfirmed;
}

const char *ZoneStateLabel(UiZoneState state)
{
    switch (state) {
        case UiZoneState::kWaiting: return "Waiting";
        case UiZoneState::kConfirmed: return "Online";
        case UiZoneState::kSending: return "Sending...";
        case UiZoneState::kRejected: return "Attention";
        case UiZoneState::kStale: return "Stale";
        case UiZoneState::kOffline: return "Offline";
        case UiZoneState::kMissing: return "Missing";
    }
    return "Attention";
}

std::size_t DashboardPageCount(std::size_t enabled_zone_count)
{
    const std::size_t bounded =
        std::min(enabled_zone_count, zone_core::kMaxEnabledZones);
    return bounded == 0
               ? 1
               : (bounded + kDashboardCardsPerPage - 1) /
                     kDashboardCardsPerPage;
}

UiModelStatus BuildZoneModels(const zone_core::ZoneSnapshot *snapshots,
                              std::size_t count, UiModel *model)
{
    if (model == nullptr || (snapshots == nullptr && count != 0)) {
        return UiModelStatus::kInvalidArgument;
    }
    if (count > zone_core::kMaxEnabledZones) {
        return UiModelStatus::kCapacityExceeded;
    }

    std::array<UiZoneModel, zone_core::kMaxEnabledZones> next{};
    for (std::size_t index = 0; index < count; ++index) {
        const auto &snapshot = snapshots[index];
        if (!snapshot.configuration.enabled ||
            snapshot.configuration.id == zone_core::kInvalidZoneId) {
            return UiModelStatus::kInvalidArgument;
        }
        for (std::size_t prior = 0; prior < index; ++prior) {
            if (snapshots[prior].configuration.id ==
                snapshot.configuration.id) {
                return UiModelStatus::kInvalidArgument;
            }
        }
        UiZoneModel &zone = next[index];
        zone.id = snapshot.configuration.id;
        zone.name = snapshot.configuration.name;
        zone.room = snapshot.configuration.room;
        zone.state = DeriveZoneState(snapshot);
        zone.confirmed_mode = snapshot.confirmed.values.mode;
        zone.confirmed_fan = snapshot.confirmed.values.fan;
        zone.confirmed_power = snapshot.confirmed.values.power;
        zone.local_temperature_centi_c =
            snapshot.confirmed.local_temperature_centi_c;
        zone.confirmed_setpoint_centi_c = ConfirmedSetpoint(snapshot);
        zone.requested_setpoint_centi_c = RequestedSetpoint(snapshot);
        zone.requested_fields = IsPending(snapshot.requested.status)
                                    ? snapshot.requested.fields
                                    : 0;
        zone.confirmed_version = snapshot.confirmed.version;
        zone.last_success_us = snapshot.confirmed.last_success_us;
    }

    model->zones = next;
    model->zone_count = count;
    const std::size_t page_count = DashboardPageCount(count);
    if (model->dashboard_page >= page_count) {
        model->dashboard_page = page_count - 1;
    }
    if (count == 0) {
        model->selected_zone = 0;
    } else if (model->selected_zone >= count) {
        model->selected_zone = count - 1;
    }
    return UiModelStatus::kOk;
}

uint32_t CalculateChangeMask(const UiModel &before, const UiModel &after)
{
    uint32_t changes = kUiChangeNone;
    if (before.screen != after.screen ||
        before.screen_before_idle != after.screen_before_idle ||
        before.dashboard_page != after.dashboard_page ||
        before.selected_zone != after.selected_zone) {
        changes |= kUiChangeNavigation;
    }
    if (!ZonesEqual(before, after)) {
        changes |= kUiChangeZones;
    }
    if (!ConnectivityEqual(before.connectivity, after.connectivity)) {
        changes |= kUiChangeConnectivity;
    }
    if (before.setup_step != after.setup_step ||
        before.setup_complete != after.setup_complete) {
        changes |= kUiChangeSetup;
    }
    if (before.fault != after.fault) {
        changes |= kUiChangeFault;
    }
    if (before.display_dimmed != after.display_dimmed ||
        before.display_off != after.display_off ||
        before.wallpaper_enabled != after.wallpaper_enabled) {
        changes |= kUiChangeDisplay;
    }
    if (before.profile != after.profile) {
        changes |= kUiChangeProfile;
    }
    return changes;
}

}  // namespace ui_core
