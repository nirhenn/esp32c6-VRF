#include <array>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <thread>

#include "zone_core/hvac_command_queue.h"

using namespace zone_core;

namespace {

constexpr CapabilityMask kAllCapabilities =
    kCapabilityPower | kCapabilityMode | kCapabilityFan |
    kCapabilityCoolingSetpoint | kCapabilityHeatingSetpoint |
    kCapabilityLocalTemperature;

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

ConfirmedZoneState Confirmed(bool power = false)
{
    ConfirmedZoneState state{};
    state.online = true;
    state.values.power = power;
    state.values.mode = HvacMode::kCool;
    state.values.fan = FanMode::kAuto;
    state.values.cooling_setpoint_centi_c = 2400;
    state.values.heating_setpoint_centi_c = 2000;
    state.local_temperature_centi_c = 2200;
    return state;
}

HvacCommand Power(ZoneId zone_id, bool power, int64_t deadline_us)
{
    HvacCommand command{};
    command.zone_id = zone_id;
    command.origin = CommandOrigin::kInternal;
    command.fields = kFieldPower;
    command.deadline_us = deadline_us;
    command.values.power = power;
    return command;
}

void Discover(ZoneRegistry *registry, std::size_t count,
              std::array<ZoneId, kMaxDiscoveredZones> *ids)
{
    for (std::size_t index = 0; index < count; ++index) {
        char name[kZoneNameCapacity] = {};
        std::snprintf(name, sizeof(name), "Zone %u",
                      static_cast<unsigned>(index + 1));
        assert(registry->DiscoverZone(static_cast<uint8_t>(index),
                                      kAllCapabilities, name, "Test",
                                      &(*ids)[index]) == Status::kOk);
    }
}

void VerifyPopulation(std::size_t discovered, std::size_t enabled)
{
    ZoneId next_id = 100;
    ZoneRegistry registry(NextId, &next_id);
    std::array<ZoneId, kMaxDiscoveredZones> ids{};
    Discover(&registry, discovered, &ids);
    for (std::size_t index = 0; index < enabled; ++index) {
        assert(registry.SetZoneEnabled(ids[index], true) == Status::kOk);
    }
    assert(registry.DiscoveredCount() == discovered);
    assert(registry.EnabledCount() == enabled);

    std::array<ZoneSnapshot, kMaxDiscoveredZones> snapshots{};
    assert(registry.SnapshotDiscovered(snapshots.data(), snapshots.size(), 0) ==
           discovered);
    for (std::size_t index = 0; index < discovered; ++index) {
        assert(snapshots[index].configuration.id == ids[index]);
        assert(snapshots[index].configuration.ccm_index == index);
    }
}

void VerifyPopulationBoundaries()
{
    VerifyPopulation(0, 0);
    VerifyPopulation(1, 1);
    VerifyPopulation(6, 6);
    VerifyPopulation(8, 6);

    ZoneId next_id = 500;
    ZoneRegistry registry(NextId, &next_id);
    std::array<ZoneId, kMaxDiscoveredZones> ids{};
    Discover(&registry, 9, &ids);
    for (std::size_t index = 0; index < kMaxEnabledZones; ++index) {
        assert(registry.SetZoneEnabled(ids[index], true) == Status::kOk);
    }
    assert(registry.SetZoneEnabled(ids[kMaxEnabledZones], true) ==
           Status::kCapacityExceeded);
    assert(registry.DiscoveredCount() == 9);
    assert(registry.EnabledCount() == kMaxEnabledZones);

    ZoneId next_full_id = 1000;
    ZoneRegistry full(NextId, &next_full_id);
    Discover(&full, kMaxDiscoveredZones, &ids);
    assert(full.DiscoveredCount() == kMaxDiscoveredZones);
    ZoneId rejected = kInvalidZoneId;
    assert(full.DiscoverZone(64, kAllCapabilities, "Zone 65", "Test",
                             &rejected) == Status::kInvalidArgument);
    assert(rejected == kInvalidZoneId);
    assert(full.DiscoveredCount() == kMaxDiscoveredZones);
}

void VerifyStableControllerAndZoneIdentity()
{
    ZoneId next_id = 2000;
    ZoneRegistry registry(NextId, &next_id);
    assert(registry.BindController(Binding(0x1234, "192.0.2.10")) ==
           Status::kOk);

    ZoneId original = kInvalidZoneId;
    assert(registry.DiscoverZone(3, kAllCapabilities, "Office", "North",
                                 &original) == Status::kOk);
    assert(registry.SetZoneEnabled(original, true) == Status::kOk);
    assert(registry.MarkMissing(original, true) == Status::kOk);

    // A DHCP address change is transport metadata, not a controller remap.
    assert(registry.BindController(Binding(0x1234, "192.0.2.99")) ==
           Status::kOk);
    ZoneId returned = kInvalidZoneId;
    assert(registry.DiscoverZone(3, kAllCapabilities, "Office", "North",
                                 &returned) == Status::kOk);
    assert(returned == original);
    ZoneSnapshot snapshot{};
    assert(registry.Snapshot(original, 0, &snapshot) == Status::kOk);
    assert(!snapshot.confirmed.missing);

    // A different physical CCM identity requires an explicit remap decision.
    assert(registry.BindController(Binding(0x5678, "198.51.100.5")) ==
           Status::kConflict);
    assert(registry.BindController(Binding(0x5678, "198.51.100.5"), true) ==
           Status::kOk);
}

void VerifyConcurrentSnapshotsAndCommands()
{
    ZoneId next_id = 3000;
    ZoneRegistry registry(NextId, &next_id);
    std::array<ZoneId, kMaxDiscoveredZones> ids{};
    Discover(&registry, 6, &ids);
    for (std::size_t index = 0; index < 6; ++index) {
        assert(registry.SetZoneEnabled(ids[index], true) == Status::kOk);
        assert(registry.ApplyConfirmedState(ids[index], Confirmed(), 1) ==
               Status::kOk);
    }

    HvacCommandQueue queue(registry);
    std::atomic<bool> start{false};
    std::atomic<bool> ok{true};
    std::thread reader([&]() {
        while (!start.load(std::memory_order_acquire)) {
        }
        std::array<ZoneSnapshot, kMaxEnabledZones> snapshots{};
        for (std::size_t iteration = 0; iteration < 2000; ++iteration) {
            const std::size_t count = registry.SnapshotEnabled(
                snapshots.data(), snapshots.size(), 100000 + iteration);
            if (count != 6 || queue.PendingZoneCount() > kMaxEnabledZones) {
                ok.store(false, std::memory_order_relaxed);
                return;
            }
            for (std::size_t index = 0; index < count; ++index) {
                if (snapshots[index].configuration.id == kInvalidZoneId) {
                    ok.store(false, std::memory_order_relaxed);
                    return;
                }
            }
        }
    });

    start.store(true, std::memory_order_release);
    for (std::size_t iteration = 0; iteration < 1000; ++iteration) {
        const ZoneId zone_id = ids[iteration % 6];
        const bool power = (iteration & 1U) != 0;
        const int64_t now_us = 1000 + static_cast<int64_t>(iteration) * 10;
        HvacCommand command = Power(zone_id, power, now_us + 1000);
        if (queue.Submit(&command, now_us) != Status::kOk) {
            ok.store(false, std::memory_order_relaxed);
            break;
        }
        HvacCommand dispatched{};
        if (!queue.DequeueNext(now_us + 1, &dispatched) ||
            dispatched.zone_id != zone_id) {
            ok.store(false, std::memory_order_relaxed);
            break;
        }
        if (registry.ApplyConfirmedState(zone_id, Confirmed(power), now_us + 2) !=
                Status::kOk ||
            queue.CompleteDispatched(zone_id, dispatched.sequence,
                                     CommandStatus::kConfirmed, 0,
                                     now_us + 2) != Status::kOk) {
            ok.store(false, std::memory_order_relaxed);
            break;
        }
    }
    reader.join();
    assert(ok.load(std::memory_order_relaxed));
    assert(queue.PendingZoneCount() == 0);
    assert(registry.DiscoveredCount() == 6);
    assert(registry.EnabledCount() == 6);
}

void VerifySustainedLoadFairness()
{
    ZoneId next_id = 4000;
    ZoneRegistry registry(NextId, &next_id);
    std::array<ZoneId, kMaxDiscoveredZones> ids{};
    Discover(&registry, 3, &ids);
    for (std::size_t index = 0; index < 3; ++index) {
        assert(registry.SetZoneEnabled(ids[index], true) == Status::kOk);
        assert(registry.ApplyConfirmedState(ids[index], Confirmed(), 1) ==
               Status::kOk);
    }

    HvacCommandQueue queue(registry);
    for (std::size_t index = 0; index < 3; ++index) {
        HvacCommand command = Power(ids[index], true, 10000);
        assert(queue.Submit(&command, 10) == Status::kOk);
    }

    for (std::size_t expected = 0; expected < 3; ++expected) {
        HvacCommand dispatched{};
        assert(queue.DequeueNext(20 + expected, &dispatched));
        assert(dispatched.zone_id == ids[expected]);

        // Replenish the busiest zone while it is in flight. Round-robin must
        // still service every other pending zone before returning to it.
        if (expected == 0) {
            HvacCommand hot_zone = Power(ids[0], false, 10000);
            assert(queue.Submit(&hot_zone, 21) == Status::kOk);
        }
        assert(registry.ApplyConfirmedState(ids[expected], Confirmed(true),
                                            30 + expected) == Status::kOk);
        assert(queue.CompleteDispatched(ids[expected],
                                        dispatched.sequence,
                                        CommandStatus::kConfirmed, 0,
                                        30 + expected) == Status::kOk);
    }

    HvacCommand final_hot_zone{};
    assert(queue.DequeueNext(40, &final_hot_zone));
    assert(final_hot_zone.zone_id == ids[0]);
    assert(!final_hot_zone.values.power);
    assert(registry.ApplyConfirmedState(ids[0], Confirmed(false), 41) ==
           Status::kOk);
    assert(queue.CompleteDispatched(ids[0], final_hot_zone.sequence,
                                    CommandStatus::kConfirmed, 0, 41) ==
           Status::kOk);
    assert(queue.PendingZoneCount() == 0);
}

}  // namespace

int main()
{
    static_assert(kMaxDiscoveredZones == 64,
                  "Phase 3 discovery capacity changed unexpectedly");
    static_assert(kMaxEnabledZones == 6,
                  "Six-zone product capacity changed unexpectedly");
    static_assert(kCommandResultCapacity == 32,
                  "Phase 3 result ledger capacity changed unexpectedly");

    VerifyPopulationBoundaries();
    VerifyStableControllerAndZoneIdentity();
    VerifyConcurrentSnapshotsAndCommands();
    VerifySustainedLoadFairness();
    return 0;
}
