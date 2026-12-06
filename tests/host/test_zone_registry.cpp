#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>

#include "zone_core/zone_registry.h"

using namespace zone_core;

namespace {

ZoneId NextId(void *context)
{
    auto *next = static_cast<ZoneId *>(context);
    return (*next)++;
}

ControllerBinding Binding(uint64_t identity, const char *address)
{
    ControllerBinding binding{};
    binding.identity = identity;
    binding.port = 80;
    std::snprintf(binding.address.data(), binding.address.size(), "%s", address);
    return binding;
}

CapabilityMask AllCapabilities()
{
    return kCapabilityPower | kCapabilityMode | kCapabilityFan |
           kCapabilityCoolingSetpoint | kCapabilityHeatingSetpoint |
           kCapabilityLocalTemperature;
}

ConfirmedZoneState Confirmed(int16_t temperature, HvacMode mode)
{
    ConfirmedZoneState state{};
    state.values.mode = mode;
    state.values.fan = FanMode::kAuto;
    state.values.heating_setpoint_centi_c = 2000;
    state.values.cooling_setpoint_centi_c = 2400;
    state.local_temperature_centi_c = temperature;
    return state;
}

}  // namespace

int main()
{
    ZoneId next_id = 100;
    ZoneRegistry registry(NextId, &next_id,
                          FreshnessPolicy{100, 200});
    assert(registry.DiscoveredCount() == 0);
    assert(registry.EnabledCount() == 0);

    assert(registry.BindController(Binding(1, "192.0.2.10")) == Status::kOk);
    assert(registry.BindController(Binding(1, "192.0.2.11")) == Status::kOk);
    assert(registry.BindController(Binding(2, "192.0.2.12")) ==
           Status::kConflict);

    std::array<ZoneId, kMaxDiscoveredZones> ids{};
    for (std::size_t index = 0; index < ids.size(); ++index) {
        char name[kZoneNameCapacity] = {};
        std::snprintf(name, sizeof(name), "Zone %u",
                      static_cast<unsigned>(index + 1));
        assert(registry.DiscoverZone(static_cast<uint8_t>(index),
                                     AllCapabilities(), name, "Test", &ids[index]) ==
               Status::kOk);
        assert(ids[index] == 100 + index);
    }
    assert(registry.DiscoveredCount() == kMaxDiscoveredZones);
    ZoneId ignored = 0;
    assert(registry.DiscoverZone(64, AllCapabilities(), "Overflow", "Test",
                                 &ignored) == Status::kInvalidArgument);

    for (std::size_t index = 0; index < kMaxEnabledZones; ++index) {
        assert(registry.SetZoneEnabled(ids[index], true) == Status::kOk);
    }
    assert(registry.EnabledCount() == kMaxEnabledZones);
    assert(registry.SetZoneEnabled(ids[kMaxEnabledZones], true) ==
           Status::kCapacityExceeded);
    assert(registry.EnabledCount() == kMaxEnabledZones);

    ProtocolAssignments first{10, 2, 2};
    ProtocolAssignments duplicate{10, 3, 3};
    assert(registry.SetProtocolAssignments(ids[0], first) == Status::kOk);
    assert(registry.SetProtocolAssignments(ids[1], duplicate) ==
           Status::kConflict);
    assert(registry.SetFavorite(ids[0]) == Status::kOk);

    HvacCommand requested{};
    requested.zone_id = ids[0];
    requested.sequence = 1;
    requested.origin = CommandOrigin::kMatter;
    requested.fields = kFieldMode | kFieldCoolingSetpoint;
    requested.deadline_us = 1000;
    requested.values.mode = HvacMode::kCool;
    requested.values.cooling_setpoint_centi_c = 2300;
    assert(registry.SetRequestedState(requested) == Status::kOk);

    assert(registry.ApplyConfirmedState(ids[0], Confirmed(2200, HvacMode::kOff),
                                        1000) == Status::kOk);
    ZoneSnapshot snapshot{};
    assert(registry.Snapshot(ids[0], 1000, &snapshot) == Status::kOk);
    assert(snapshot.confirmed.values.mode == HvacMode::kOff);
    assert(snapshot.requested.status == CommandStatus::kPending);
    assert(snapshot.requested.fields ==
           (kFieldMode | kFieldCoolingSetpoint));

    ConfirmedZoneState matching = Confirmed(2250, HvacMode::kCool);
    matching.values.cooling_setpoint_centi_c = 2300;
    assert(registry.ApplyConfirmedState(ids[0], matching, 1050) == Status::kOk);
    assert(registry.Snapshot(ids[0], 1050, &snapshot) == Status::kOk);
    assert(snapshot.requested.status == CommandStatus::kConfirmed);
    assert(snapshot.requested.fields == 0);
    assert(snapshot.confirmed.values.mode == HvacMode::kCool);

    assert(registry.Snapshot(ids[0], 1150, &snapshot) == Status::kOk);
    assert(snapshot.stale);
    assert(snapshot.confirmed.online);
    assert(registry.Snapshot(ids[0], 1250, &snapshot) == Status::kOk);
    assert(!snapshot.confirmed.online);

    const ZoneId stable_id = ids[0];
    assert(registry.MarkMissing(stable_id, true) == Status::kOk);
    assert(registry.Snapshot(stable_id, 1250, &snapshot) == Status::kOk);
    assert(snapshot.confirmed.missing);
    assert(!snapshot.confirmed.online);
    ZoneId rediscovered = 0;
    assert(registry.DiscoverZone(0, AllCapabilities(), "Zone 1", "Test",
                                 &rediscovered) == Status::kOk);
    assert(rediscovered == stable_id);

    assert(registry.BindController(Binding(2, "198.51.100.10"), true) ==
           Status::kOk);
    assert(registry.Snapshot(stable_id, 1250, &snapshot) == Status::kOk);
    assert(snapshot.confirmed.missing);

    std::array<ZoneSnapshot, kMaxEnabledZones> enabled{};
    assert(registry.SnapshotEnabled(enabled.data(), enabled.size(), 1250) ==
           kMaxEnabledZones);
    std::array<ZoneSnapshot, 6> first_six{};
    assert(registry.SnapshotDiscovered(first_six.data(), first_six.size(),
                                       1250) == first_six.size());
    return 0;
}
