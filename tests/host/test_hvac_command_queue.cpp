#include <array>
#include <cassert>
#include <cstdio>

#include "zone_core/hvac_command_queue.h"

using namespace zone_core;

namespace {

ZoneId NextId(void *context)
{
    auto *next = static_cast<ZoneId *>(context);
    return (*next)++;
}

CapabilityMask AllCapabilities()
{
    return kCapabilityPower | kCapabilityMode | kCapabilityFan |
           kCapabilityCoolingSetpoint | kCapabilityHeatingSetpoint |
           kCapabilityLocalTemperature;
}

ConfirmedZoneState Confirmed()
{
    ConfirmedZoneState state{};
    state.values.heating_setpoint_centi_c = 2000;
    state.values.cooling_setpoint_centi_c = 2400;
    state.values.fan = FanMode::kAuto;
    state.local_temperature_centi_c = 2200;
    return state;
}

HvacCommand Power(ZoneId zone_id, bool power, int64_t deadline)
{
    HvacCommand command{};
    command.zone_id = zone_id;
    command.origin = CommandOrigin::kMatter;
    command.fields = kFieldPower;
    command.deadline_us = deadline;
    command.values.power = power;
    return command;
}

}  // namespace

int main()
{
    ZoneId next_id = 1000;
    ZoneRegistry registry(NextId, &next_id);
    std::array<ZoneId, 3> ids{};
    for (std::size_t index = 0; index < ids.size(); ++index) {
        char name[16] = {};
        std::snprintf(name, sizeof(name), "Zone %u",
                      static_cast<unsigned>(index + 1));
        assert(registry.DiscoverZone(static_cast<uint8_t>(index),
                                     AllCapabilities(), name, "Test",
                                     &ids[index]) == Status::kOk);
        assert(registry.SetZoneEnabled(ids[index], true) == Status::kOk);
        assert(registry.ApplyConfirmedState(ids[index], Confirmed(), 1) ==
               Status::kOk);
    }

    HvacCommandQueue queue(registry);
    HvacCommand first = Power(ids[0], true, 1000);
    assert(queue.Submit(&first, 10) == Status::kOk);
    assert(first.sequence != 0);

    ZoneSnapshot snapshot{};
    assert(registry.Snapshot(ids[0], 10, &snapshot) == Status::kOk);
    assert(!snapshot.confirmed.values.power);
    assert(snapshot.requested.values.power);
    assert(snapshot.requested.status == CommandStatus::kPending);

    HvacCommand replacement = Power(ids[0], false, 1100);
    assert(queue.Submit(&replacement, 11) == Status::kOk);
    assert(replacement.sequence > first.sequence);

    std::array<CommandResult, kCommandResultCapacity> results{};
    std::size_t count = queue.SnapshotResults(results.data(), results.size());
    assert(count == 1);
    assert(results[0].sequence == first.sequence);
    assert(results[0].status == CommandStatus::kSuperseded);

    HvacCommand zone_two = Power(ids[1], true, 1200);
    assert(queue.Submit(&zone_two, 12) == Status::kOk);
    HvacCommand dispatched{};
    assert(queue.DequeueNext(13, &dispatched));
    assert(dispatched.zone_id == ids[0]);
    assert(!dispatched.values.power);
    assert(queue.CompleteDispatched(ids[0], dispatched.sequence,
                                    CommandStatus::kConfirmed, 0, 13) ==
           Status::kConflict);

    HvacCommand newer_inflight = Power(ids[0], true, 1300);
    assert(queue.Submit(&newer_inflight, 14) == Status::kOk);
    ConfirmedZoneState zone_zero_confirmed = Confirmed();
    zone_zero_confirmed.values.power = false;
    assert(registry.ApplyConfirmedState(ids[0], zone_zero_confirmed, 15) ==
           Status::kOk);
    assert(queue.CompleteDispatched(ids[0], dispatched.sequence,
                                    CommandStatus::kConfirmed, 0, 15) ==
           Status::kOk);
    assert(queue.DequeueNext(15, &dispatched));
    assert(dispatched.zone_id == ids[1]);
    ConfirmedZoneState zone_one_confirmed = Confirmed();
    zone_one_confirmed.values.power = true;
    assert(registry.ApplyConfirmedState(ids[1], zone_one_confirmed, 16) ==
           Status::kOk);
    assert(queue.CompleteDispatched(ids[1], dispatched.sequence,
                                    CommandStatus::kConfirmed, 0, 16) ==
           Status::kOk);
    assert(queue.DequeueNext(16, &dispatched));
    assert(dispatched.zone_id == ids[0]);
    assert(dispatched.sequence == newer_inflight.sequence);
    assert(dispatched.values.power);
    zone_zero_confirmed.values.power = true;
    assert(registry.ApplyConfirmedState(ids[0], zone_zero_confirmed, 17) ==
           Status::kOk);
    assert(queue.CompleteDispatched(ids[0], dispatched.sequence,
                                    CommandStatus::kConfirmed, 0, 17) ==
           Status::kOk);
    assert(queue.PendingZoneCount() == 0);

    HvacCommand mode{};
    mode.zone_id = ids[0];
    mode.origin = CommandOrigin::kUi;
    mode.fields = kFieldMode | kFieldCoolingSetpoint;
    mode.deadline_us = 2000;
    mode.values.mode = HvacMode::kCool;
    mode.values.cooling_setpoint_centi_c = 2100;
    assert(queue.Submit(&mode, 20) == Status::kConflict);

    HvacCommand invalid_zone = Power(999999, true, 2000);
    assert(queue.Submit(&invalid_zone, 20) == Status::kNotFound);
    assert(invalid_zone.sequence != 0);

    HvacCommand expires = Power(ids[2], true, 30);
    assert(queue.Submit(&expires, 20) == Status::kOk);
    queue.Expire(30);
    assert(queue.PendingZoneCount() == 0);
    count = queue.SnapshotResults(results.data(), results.size());
    assert(count >= 1);
    assert(results[count - 1].sequence == expires.sequence);
    assert(results[count - 1].status == CommandStatus::kTimedOut);

    HvacCommand inflight_expires = Power(ids[2], true, 50);
    assert(queue.Submit(&inflight_expires, 40) == Status::kOk);
    assert(queue.DequeueNext(41, &dispatched));
    assert(dispatched.zone_id == ids[2]);
    queue.Expire(50);
    assert(queue.PendingZoneCount() == 0);
    assert(queue.CompleteDispatched(ids[2], inflight_expires.sequence,
                                    CommandStatus::kTimedOut, 0, 50) ==
           Status::kNotFound);

    HvacCommand disabled_before_dispatch = Power(ids[2], true, 1000);
    assert(queue.Submit(&disabled_before_dispatch, 60) == Status::kOk);
    assert(registry.SetZoneEnabled(ids[2], false) == Status::kOk);
    assert(!queue.DequeueNext(61, &dispatched));
    assert(queue.PendingZoneCount() == 0);
    count = queue.SnapshotResults(results.data(), results.size());
    assert(count >= 1);
    assert(results[count - 1].sequence == disabled_before_dispatch.sequence);
    assert(results[count - 1].status == CommandStatus::kRejected);
    assert(results[count - 1].error == static_cast<int32_t>(Status::kDisabled));

    // A replacement must not overwrite the timeout identity of an older
    // in-flight field, and a late completion must not complete newer work.
    assert(registry.SetZoneEnabled(ids[2], true) == Status::kOk);
    HvacCommand old_dispatch = Power(ids[2], true, 80);
    assert(queue.Submit(&old_dispatch, 70) == Status::kOk);
    assert(queue.DequeueNext(71, &dispatched));
    const uint64_t old_dispatch_token = dispatched.sequence;
    HvacCommand queued_replacement = Power(ids[2], false, 100);
    assert(queue.Submit(&queued_replacement, 72) == Status::kOk);
    queue.Expire(80);
    assert(registry.Snapshot(ids[2], 80, &snapshot) == Status::kOk);
    assert(snapshot.requested.sequence == queued_replacement.sequence);
    assert(snapshot.requested.status == CommandStatus::kPending);
    assert(queue.DequeueNext(81, &dispatched));
    assert(dispatched.sequence == queued_replacement.sequence);
    assert(queue.CompleteDispatched(ids[2], old_dispatch_token,
                                    CommandStatus::kFailed, -1, 82) ==
           Status::kConflict);
    assert(queue.CompleteDispatched(ids[2], dispatched.sequence,
                                    CommandStatus::kFailed, -1, 82) ==
           Status::kOk);

    // Expiring one half of a valid pending deadband must not dispatch the
    // remaining half when it conflicts with confirmed state.
    HvacCommand cooling{};
    cooling.zone_id = ids[0];
    cooling.origin = CommandOrigin::kUi;
    cooling.fields = kFieldCoolingSetpoint;
    cooling.deadline_us = 200;
    cooling.values.cooling_setpoint_centi_c = 2800;
    assert(queue.Submit(&cooling, 90) == Status::kOk);
    HvacCommand heating{};
    heating.zone_id = ids[0];
    heating.origin = CommandOrigin::kUi;
    heating.fields = kFieldHeatingSetpoint;
    heating.deadline_us = 300;
    heating.values.heating_setpoint_centi_c = 2500;
    assert(queue.Submit(&heating, 91) == Status::kOk);
    assert(!queue.DequeueNext(200, &dispatched));
    assert(queue.PendingZoneCount() == 0);

    for (std::size_t index = 0; index < kCommandResultCapacity + 5; ++index) {
        HvacCommand rejected = Power(999999, true, 3000 + index);
        assert(queue.Submit(&rejected, 100) == Status::kNotFound);
    }
    count = queue.SnapshotResults(results.data(), results.size());
    assert(count == kCommandResultCapacity);
    for (std::size_t index = 1; index < count; ++index) {
        assert(results[index].sequence > results[index - 1].sequence);
    }
    return 0;
}
