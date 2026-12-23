#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>

#include "ui_core/ui_action_queue.h"
#include "ui_core/display_idle.h"
#include "ui_core/ui_model.h"
#include "ui_core/setup_flow.h"

using namespace ui_core;
using namespace zone_core;

namespace {

ZoneSnapshot Snapshot(std::size_t index)
{
    ZoneSnapshot snapshot{};
    snapshot.configuration.id = 100 + index;
    snapshot.configuration.ccm_index = static_cast<uint8_t>(index);
    snapshot.configuration.enabled = true;
    std::snprintf(snapshot.configuration.name.data(),
                  snapshot.configuration.name.size(), "Zone %u",
                  static_cast<unsigned>(index + 1));
    std::snprintf(snapshot.configuration.room.data(),
                  snapshot.configuration.room.size(), "Room %u",
                  static_cast<unsigned>(index + 1));
    snapshot.confirmed.initialized = true;
    snapshot.confirmed.online = true;
    snapshot.confirmed.values.power = true;
    snapshot.confirmed.values.mode = HvacMode::kCool;
    snapshot.confirmed.values.fan = FanMode::kAuto;
    snapshot.confirmed.values.cooling_setpoint_centi_c = 2400;
    snapshot.confirmed.values.heating_setpoint_centi_c = 2000;
    snapshot.confirmed.local_temperature_centi_c = 2250;
    snapshot.confirmed.version = static_cast<uint32_t>(index + 1);
    snapshot.confirmed.last_success_us = 1000 + index;
    return snapshot;
}

void VerifyPopulationsAndPages()
{
    std::array<ZoneSnapshot, 9> snapshots{};
    for (std::size_t index = 0; index < snapshots.size(); ++index) {
        snapshots[index] = Snapshot(index);
    }

    for (const std::size_t count : {0U, 1U, 4U, 6U}) {
        UiModel model{};
        assert(BuildZoneModels(snapshots.data(), count, &model) ==
               UiModelStatus::kOk);
        assert(model.zone_count == count);
        assert(DashboardPageCount(count) == (count <= 4 ? 1 : 2));
        for (std::size_t index = 0; index < count; ++index) {
            assert(model.zones[index].id == snapshots[index].configuration.id);
            assert(model.zones[index].state == UiZoneState::kConfirmed);
        }
    }

    UiModel unchanged{};
    unchanged.zone_count = 3;
    unchanged.dashboard_page = 1;
    assert(BuildZoneModels(snapshots.data(), snapshots.size(), &unchanged) ==
           UiModelStatus::kCapacityExceeded);
    assert(unchanged.zone_count == 3);
    assert(unchanged.dashboard_page == 1);

    UiModel clamped{};
    clamped.dashboard_page = 1;
    clamped.selected_zone = 7;
    assert(BuildZoneModels(snapshots.data(), 1, &clamped) ==
           UiModelStatus::kOk);
    assert(clamped.dashboard_page == 0);
    assert(clamped.selected_zone == 0);

    snapshots[0].configuration.enabled = false;
    assert(BuildZoneModels(snapshots.data(), 1, &clamped) ==
           UiModelStatus::kInvalidArgument);
    snapshots[0] = Snapshot(0);
    snapshots[1] = Snapshot(0);
    assert(BuildZoneModels(snapshots.data(), 2, &clamped) ==
           UiModelStatus::kInvalidArgument);
}

void VerifyStateSemantics()
{
    ZoneSnapshot snapshot = Snapshot(0);
    assert(DeriveZoneState(snapshot) == UiZoneState::kConfirmed);
    assert(std::strcmp(ZoneStateLabel(UiZoneState::kConfirmed), "Online") == 0);

    snapshot.confirmed.initialized = false;
    assert(DeriveZoneState(snapshot) == UiZoneState::kWaiting);
    snapshot.confirmed.initialized = true;

    snapshot.confirmed.online = false;
    assert(DeriveZoneState(snapshot) == UiZoneState::kOffline);
    snapshot.confirmed.online = true;

    snapshot.stale = true;
    assert(DeriveZoneState(snapshot) == UiZoneState::kStale);
    snapshot.stale = false;

    snapshot.requested.status = CommandStatus::kPending;
    snapshot.requested.fields = kFieldCoolingSetpoint;
    snapshot.requested.values.cooling_setpoint_centi_c = 2100;
    assert(DeriveZoneState(snapshot) == UiZoneState::kSending);

    UiModel model{};
    assert(BuildZoneModels(&snapshot, 1, &model) == UiModelStatus::kOk);
    assert(model.zones[0].confirmed_setpoint_centi_c == 2400);
    assert(model.zones[0].requested_setpoint_centi_c == 2100);
    assert(model.zones[0].requested_fields == kFieldCoolingSetpoint);

    snapshot.requested.status = CommandStatus::kTimedOut;
    assert(DeriveZoneState(snapshot) == UiZoneState::kRejected);
    assert(BuildZoneModels(&snapshot, 1, &model) == UiModelStatus::kOk);
    assert(model.zones[0].confirmed_setpoint_centi_c == 2400);
    assert(model.zones[0].requested_fields == 0);

    snapshot.requested.status = CommandStatus::kNone;
    snapshot.confirmed.missing = true;
    snapshot.confirmed.online = false;
    assert(DeriveZoneState(snapshot) == UiZoneState::kMissing);
}

void VerifyTypedQueue()
{
    UiActionQueue queue;
    UiAction invalid_zone{};
    invalid_zone.type = UiActionType::kOpenZone;
    assert(queue.Push(invalid_zone) == UiActionStatus::kInvalid);

    UiAction invalid_page{};
    invalid_page.type = UiActionType::kSelectDashboardPage;
    invalid_page.value = 2;
    assert(queue.Push(invalid_page) == UiActionStatus::kInvalid);

    for (std::size_t index = 0; index < kUiActionQueueCapacity; ++index) {
        UiAction action{};
        action.type = UiActionType::kOpenZone;
        action.zone_id = 1000 + index;
        assert(queue.Push(action) == UiActionStatus::kOk);
    }
    assert(queue.Size() == kUiActionQueueCapacity);
    UiAction extra{};
    extra.type = UiActionType::kBeginSetup;
    assert(queue.Push(extra) == UiActionStatus::kFull);

    for (std::size_t index = 0; index < kUiActionQueueCapacity; ++index) {
        UiAction action{};
        assert(queue.Pop(&action) == UiActionStatus::kOk);
        assert(action.zone_id == 1000 + index);
    }
    assert(queue.Empty());
    UiAction empty{};
    assert(queue.Pop(&empty) == UiActionStatus::kEmpty);

    // Exercise ring wrap without changing FIFO order.
    for (std::size_t index = 0; index < 8; ++index) {
        UiAction action{};
        action.type = UiActionType::kOpenZone;
        action.zone_id = 2000 + index;
        assert(queue.Push(action) == UiActionStatus::kOk);
    }
    for (std::size_t index = 0; index < 4; ++index) {
        UiAction action{};
        assert(queue.Pop(&action) == UiActionStatus::kOk);
        assert(action.zone_id == 2000 + index);
    }
    for (std::size_t index = 0; index < 4; ++index) {
        UiAction action{};
        action.type = UiActionType::kOpenZone;
        action.zone_id = 3000 + index;
        assert(queue.Push(action) == UiActionStatus::kOk);
    }
    for (std::size_t index = 4; index < 8; ++index) {
        UiAction action{};
        assert(queue.Pop(&action) == UiActionStatus::kOk);
        assert(action.zone_id == 2000 + index);
    }
    for (std::size_t index = 0; index < 4; ++index) {
        UiAction action{};
        assert(queue.Pop(&action) == UiActionStatus::kOk);
        assert(action.zone_id == 3000 + index);
    }
}

void VerifyActionValidation()
{
    UiAction setpoint{};
    setpoint.type = UiActionType::kSetCoolingSetpoint;
    setpoint.zone_id = 1;
    setpoint.value = 2300;
    assert(IsValidAction(setpoint));
    setpoint.value = 3100;
    assert(!IsValidAction(setpoint));
    setpoint.value = 65536 + 2300;
    assert(!IsValidAction(setpoint));

    UiAction reset{};
    reset.type = UiActionType::kConfirmScopedReset;
    assert(!IsValidAction(reset));
    reset.reset_scope = UiResetScope::kMatter;
    assert(IsValidAction(reset));
    reset.reset_scope = UiResetScope::kZone;
    assert(!IsValidAction(reset));
    reset.zone_id = 9;
    assert(IsValidAction(reset));

    UiAction electra_device{};
    electra_device.type = UiActionType::kElectraToggleDevice;
    electra_device.value = 0;
    assert(IsValidAction(electra_device));
    electra_device.value = 19;
    assert(IsValidAction(electra_device));
    electra_device.value = 20;
    assert(!IsValidAction(electra_device));
    electra_device.value = -1;
    assert(!IsValidAction(electra_device));

    UiAction electra_exit{};
    electra_exit.type = UiActionType::kElectraExit;
    assert(IsValidAction(electra_exit));

    UiAction unknown{};
    unknown.type = static_cast<UiActionType>(255);
    assert(!IsValidAction(unknown));
}

void VerifyChangeMasks()
{
    UiModel before{};
    UiModel after = before;
    assert(CalculateChangeMask(before, after) == kUiChangeNone);

    after.screen = UiScreen::kZones;
    after.connectivity.wifi = UiSubsystemState::kReady;
    after.fault = UiFault::kActionQueueFull;
    after.wallpaper_enabled = false;
    after.profile = UiProfile::kZigbeeMatter;
    uint32_t changes = CalculateChangeMask(before, after);
    assert((changes & kUiChangeNavigation) != 0);
    assert((changes & kUiChangeConnectivity) != 0);
    assert((changes & kUiChangeFault) != 0);
    assert((changes & kUiChangeDisplay) != 0);
    assert((changes & kUiChangeProfile) != 0);

    std::array<ZoneSnapshot, 1> snapshots{Snapshot(0)};
    assert(BuildZoneModels(snapshots.data(), snapshots.size(), &after) ==
           UiModelStatus::kOk);
    changes = CalculateChangeMask(before, after);
    assert((changes & kUiChangeZones) != 0);
}

void VerifyDisplayIdlePowerStates()
{
    assert(DisplayPowerStateForIdle(-1) == DisplayPowerState::kActive);
    assert(DisplayPowerStateForIdle(kDisplayDimAfterUs - 1) ==
           DisplayPowerState::kActive);
    assert(DisplayPowerStateForIdle(kDisplayDimAfterUs) ==
           DisplayPowerState::kDim);
    assert(DisplayPowerStateForIdle(kDisplayOffAfterUs - 1) ==
           DisplayPowerState::kDim);
    assert(DisplayPowerStateForIdle(kDisplayOffAfterUs) ==
           DisplayPowerState::kOff);
}

void VerifyRestartSafeSetupFlow()
{
    SetupProgress matter = NewSetupProgress(UiProfile::kZigbeeMatter);
    assert(ValidateSetupProgress(matter, UiProfile::kZigbeeMatter));
    assert(NextSetupStep(matter.profile, matter.step) == SetupStep::kEcosystem);
    matter.step = SetupStep::kWifi;
    matter.deferred = true;
    SealSetupProgress(&matter);
    SetupProgress resumed = matter;
    assert(NormalizeSetupProgress(&resumed, UiProfile::kZigbeeMatter));
    assert(resumed.step == SetupStep::kWifi);
    assert(resumed.deferred);

    SetupProgress hap = NewSetupProgress(UiProfile::kZigbeeHap);
    assert(NextSetupStep(hap.profile, hap.step) == SetupStep::kWifi);
    assert(NextSetupStep(hap.profile, SetupStep::kZones) ==
           SetupStep::kEcosystem);

    resumed.checksum ^= 1U;
    assert(!NormalizeSetupProgress(&resumed, UiProfile::kZigbeeMatter));
    assert(resumed.step == SetupStep::kWelcome);
    assert(!resumed.complete && !resumed.deferred);

    SetupProgress wrong_profile = NewSetupProgress(UiProfile::kZigbeeHap);
    assert(!NormalizeSetupProgress(&wrong_profile, UiProfile::kZigbeeMatter));
    assert(wrong_profile.profile == UiProfile::kZigbeeMatter);

    SetupProgress complete = NewSetupProgress(UiProfile::kZigbeeMatter);
    complete.step = SetupStep::kComplete;
    complete.complete = true;
    SealSetupProgress(&complete);
    assert(ValidateSetupProgress(complete, UiProfile::kZigbeeMatter));
}

}  // namespace

int main()
{
    VerifyPopulationsAndPages();
    VerifyStateSemantics();
    VerifyTypedQueue();
    VerifyActionValidation();
    VerifyChangeMasks();
    VerifyDisplayIdlePowerStates();
    VerifyRestartSafeSetupFlow();
    std::puts("ui_core tests passed");
    return 0;
}
