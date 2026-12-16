#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>

#include "zone_core/zone_persistence.h"

using namespace zone_core;

namespace {

class MemoryBlobStore final : public ZoneBlobStore {
public:
    struct Slot {
        bool exists = false;
        std::size_t size = 0;
        std::array<uint8_t, kMaxZonePersistenceRecordSize> data{};
    };

    Status Read(std::size_t slot, uint8_t *data, std::size_t capacity,
                std::size_t *size) override
    {
        if (slot >= slots.size() || data == nullptr || size == nullptr) {
            return Status::kInvalidArgument;
        }
        const Slot &source = slots[slot];
        if (!source.exists) {
            return Status::kNotFound;
        }
        if (source.size > capacity) {
            return Status::kCapacityExceeded;
        }
        std::copy_n(source.data.begin(), source.size, data);
        *size = source.size;
        return Status::kOk;
    }

    Status Write(std::size_t slot, const uint8_t *data,
                 std::size_t size) override
    {
        if (slot >= slots.size() || data == nullptr || size == 0 ||
            size > slots[slot].data.size()) {
            return Status::kInvalidArgument;
        }
        Slot &destination = slots[slot];
        destination.exists = true;
        destination.size = interrupt_next_write ? size / 2 : size;
        std::copy_n(data, destination.size, destination.data.begin());
        interrupt_next_write = false;
        return Status::kOk;
    }

    void Flip(std::size_t slot, std::size_t offset)
    {
        assert(slot < slots.size());
        assert(slots[slot].exists && offset < slots[slot].size);
        slots[slot].data[offset] ^= 0x5AU;
    }

    void SetSchemaVersion(std::size_t slot, uint16_t version)
    {
        assert(slot < slots.size());
        assert(slots[slot].exists && slots[slot].size >= 6);
        slots[slot].data[4] = static_cast<uint8_t>(version);
        slots[slot].data[5] = static_cast<uint8_t>(version >> 8);
        RewriteCrc(slot);
    }

    void Truncate(std::size_t slot, std::size_t size)
    {
        assert(slot < slots.size());
        assert(slots[slot].exists && size <= slots[slot].size);
        slots[slot].size = size;
    }

    void EnablePersistedZone(std::size_t slot, std::size_t zone_index)
    {
        constexpr std::size_t kHeaderSize = 24;
        constexpr std::size_t kControllerPayloadSize =
            sizeof(uint64_t) + sizeof(uint16_t) +
            kControllerAddressCapacity + 1;
        constexpr std::size_t kZonePayloadSize =
            sizeof(uint64_t) + 1 + 1 + sizeof(uint16_t) +
            kZoneNameCapacity + kRoomNameCapacity + 1 + sizeof(uint16_t) +
            sizeof(uint32_t);
        constexpr std::size_t kFlagsOffset = sizeof(uint64_t) + 1;
        assert(slot < slots.size());
        Slot &target = slots[slot];
        assert(target.exists);
        const std::size_t zone_count_offset =
            kHeaderSize + sizeof(uint64_t) + sizeof(uint16_t) +
            kControllerAddressCapacity;
        assert(zone_count_offset < target.size);
        assert(zone_index < target.data[zone_count_offset]);
        const std::size_t flags_offset =
            kHeaderSize + kControllerPayloadSize +
            zone_index * kZonePayloadSize + kFlagsOffset;
        assert(flags_offset < target.size);
        target.data[flags_offset] |= 1U;
        RewriteCrc(slot);
    }

    void RewriteCrc(std::size_t slot)
    {
        assert(slot < slots.size());
        Slot &target = slots[slot];
        assert(target.exists && target.size >= 24);
        uint32_t crc = 0xFFFFFFFFU;
        const auto update = [&crc](const uint8_t *data, std::size_t size) {
            for (std::size_t index = 0; index < size; ++index) {
                crc ^= data[index];
                for (int bit = 0; bit < 8; ++bit) {
                    const uint32_t mask = 0U - (crc & 1U);
                    crc = (crc >> 1) ^ (0xEDB88320U & mask);
                }
            }
        };
        update(target.data.data(), 20);
        update(target.data.data() + 24, target.size - 24);
        crc = ~crc;
        for (std::size_t index = 0; index < 4; ++index) {
            target.data[20 + index] =
                static_cast<uint8_t>(crc >> (index * 8));
        }
    }

    std::array<Slot, kZonePersistenceSlotCount> slots{};
    bool interrupt_next_write = false;
};

ZoneId NextId(void *context)
{
    auto *next = static_cast<ZoneId *>(context);
    return (*next)++;
}

ControllerBinding Binding()
{
    ControllerBinding binding{};
    binding.identity = 0x43434D0000000001ULL;
    binding.port = 502;
    std::snprintf(binding.address.data(), binding.address.size(), "%s",
                  "ccm-vrf.local");
    return binding;
}

CapabilityMask AllCapabilities()
{
    return kCapabilityPower | kCapabilityMode | kCapabilityFan |
           kCapabilityCoolingSetpoint | kCapabilityHeatingSetpoint |
           kCapabilityLocalTemperature;
}

std::array<ZoneId, 6> SeedSixZones(ZoneRegistry *registry)
{
    assert(registry != nullptr);
    assert(registry->BindController(Binding()) == Status::kOk);
    std::array<ZoneId, 6> ids{};
    for (std::size_t index = 0; index < ids.size(); ++index) {
        char name[kZoneNameCapacity] = {};
        char room[kRoomNameCapacity] = {};
        std::snprintf(name, sizeof(name), "AC %u",
                      static_cast<unsigned>(index + 1));
        std::snprintf(room, sizeof(room), "Room %u",
                      static_cast<unsigned>(index + 1));
        assert(registry->DiscoverZone(static_cast<uint8_t>(index),
                                      AllCapabilities(), name, room,
                                      &ids[index]) == Status::kOk);
        assert(registry->SetZoneEnabled(ids[index], true) == Status::kOk);
        const ProtocolAssignments assignments{
            static_cast<uint8_t>(10 + index),
            static_cast<uint16_t>(2 + index),
            static_cast<uint32_t>(2 + index),
        };
        assert(registry->SetProtocolAssignments(ids[index], assignments) ==
               Status::kOk);
    }
    assert(registry->SetFavorite(ids[2]) == Status::kOk);
    return ids;
}

void AddVolatileState(ZoneRegistry *registry, ZoneId zone_id)
{
    ConfirmedZoneState confirmed{};
    confirmed.values.power = true;
    confirmed.values.mode = HvacMode::kCool;
    confirmed.values.fan = FanMode::kAuto;
    confirmed.values.cooling_setpoint_centi_c = 2300;
    confirmed.values.heating_setpoint_centi_c = 2000;
    confirmed.local_temperature_centi_c = 2250;
    assert(registry->ApplyConfirmedState(zone_id, confirmed, 1000) ==
           Status::kOk);

    HvacCommand command{};
    command.zone_id = zone_id;
    command.sequence = 42;
    command.origin = CommandOrigin::kMatter;
    command.fields = kFieldCoolingSetpoint;
    command.deadline_us = 2000;
    command.values.cooling_setpoint_centi_c = 2200;
    assert(registry->SetRequestedState(command) == Status::kOk);
}

void AssertRestoredSixZones(ZoneRegistry *registry,
                            const std::array<ZoneId, 6> &ids)
{
    assert(registry->DiscoveredCount() == ids.size());
    assert(registry->EnabledCount() == ids.size());
    ControllerBinding binding{};
    assert(registry->GetControllerBinding(&binding));
    assert(binding.identity == Binding().identity);
    assert(std::strcmp(binding.address.data(), "ccm-vrf.local") == 0);

    for (std::size_t index = 0; index < ids.size(); ++index) {
        ZoneSnapshot snapshot{};
        assert(registry->Snapshot(ids[index], 0, &snapshot) == Status::kOk);
        assert(snapshot.configuration.ccm_index == index);
        assert(snapshot.configuration.enabled);
        assert(snapshot.configuration.favorite == (index == 2));
        assert(snapshot.configuration.assignments.zigbee_endpoint ==
               10 + index);
        assert(snapshot.configuration.assignments.matter_endpoint ==
               2 + index);
        assert(!snapshot.confirmed.initialized);
        assert(snapshot.requested.fields == 0);
        assert(snapshot.requested.status == CommandStatus::kNone);
    }
}

}  // namespace

int main()
{
    // Normal round-trip persists identity/configuration only.
    MemoryBlobStore store;
    ZoneId next_id = 100;
    ZoneRegistry source(NextId, &next_id);
    const auto ids = SeedSixZones(&source);
    AddVolatileState(&source, ids[0]);
    ZonePersistence persistence(store);
    assert(persistence.Save(source) == Status::kOk);

    ZoneRegistry restored;
    assert(persistence.Load(&restored) == Status::kOk);
    AssertRestoredSixZones(&restored, ids);

    // A structurally valid record from the former eight-zone contract must
    // fail atomically when it contains a seventh enabled zone. Never silently
    // discard or remap an enabled zone during the six-zone migration.
    MemoryBlobStore legacy_store;
    ZonePersistence legacy_persistence(legacy_store);
    ZoneId legacy_next_id = 700;
    ZoneRegistry legacy_source(NextId, &legacy_next_id);
    SeedSixZones(&legacy_source);
    ZoneId seventh_id = kInvalidZoneId;
    assert(legacy_source.DiscoverZone(6, AllCapabilities(), "AC 7", "Room 7",
                                      &seventh_id) == Status::kOk);
    assert(legacy_persistence.Save(legacy_source) == Status::kOk);
    legacy_store.EnablePersistedZone(0, 6);
    ZoneId legacy_target_next_id = 800;
    ZoneRegistry legacy_target(NextId, &legacy_target_next_id);
    const auto legacy_target_ids = SeedSixZones(&legacy_target);
    assert(legacy_persistence.Load(&legacy_target) == Status::kCorrupt);
    assert(legacy_target.DiscoveredCount() == legacy_target_ids.size());
    assert(legacy_target.EnabledCount() == legacy_target_ids.size());

    // Disabling the favorite clears the favorite invariant before encoding.
    MemoryBlobStore favorite_store;
    ZonePersistence favorite_persistence(favorite_store);
    ZoneId favorite_next_id = 150;
    ZoneRegistry favorite_source(NextId, &favorite_next_id);
    const auto favorite_ids = SeedSixZones(&favorite_source);
    assert(favorite_source.SetZoneEnabled(favorite_ids[2], false) ==
           Status::kOk);
    assert(favorite_persistence.Save(favorite_source) == Status::kOk);
    ZoneRegistry favorite_disabled;
    assert(favorite_persistence.Load(&favorite_disabled) == Status::kOk);
    ZoneSnapshot favorite_snapshot{};
    assert(favorite_disabled.Snapshot(favorite_ids[2], 0,
                                      &favorite_snapshot) ==
           Status::kOk);
    assert(!favorite_snapshot.configuration.enabled);
    assert(!favorite_snapshot.configuration.favorite);

    // A corrupt newest slot falls back to the previous valid generation.
    assert(source.ConfigureZone(ids[0], "Updated AC", "Updated Room",
                                AllCapabilities()) == Status::kOk);
    assert(persistence.Save(source) == Status::kOk);
    store.Flip(1, 24);
    ZoneRegistry recovered;
    assert(persistence.Load(&recovered) == Status::kOk);
    ZoneSnapshot snapshot{};
    assert(recovered.Snapshot(ids[0], 0, &snapshot) == Status::kOk);
    assert(std::strcmp(snapshot.configuration.name.data(), "AC 1") == 0);

    // A torn write is rejected by readback and leaves the older slot usable.
    MemoryBlobStore interrupted_store;
    ZonePersistence interrupted(interrupted_store);
    ZoneId interrupted_next_id = 200;
    ZoneRegistry interrupted_source(NextId, &interrupted_next_id);
    const auto interrupted_ids = SeedSixZones(&interrupted_source);
    assert(interrupted.Save(interrupted_source) == Status::kOk);
    assert(interrupted_source.ConfigureZone(interrupted_ids[0], "New Name",
                                            "New Room",
                                            AllCapabilities()) == Status::kOk);
    interrupted_store.interrupt_next_write = true;
    assert(interrupted.Save(interrupted_source) == Status::kStorageError);
    ZoneRegistry interrupted_recovery;
    assert(interrupted.Load(&interrupted_recovery) == Status::kOk);
    assert(interrupted_recovery.Snapshot(interrupted_ids[0], 0, &snapshot) ==
           Status::kOk);
    assert(std::strcmp(snapshot.configuration.name.data(), "AC 1") == 0);

    // Truncated data fails atomically and does not replace an existing registry.
    MemoryBlobStore truncated_store;
    ZonePersistence truncated(truncated_store);
    ZoneId truncated_next_id = 300;
    ZoneRegistry truncated_source(NextId, &truncated_next_id);
    SeedSixZones(&truncated_source);
    assert(truncated.Save(truncated_source) == Status::kOk);
    truncated_store.Truncate(0, 12);
    ZoneId sentinel_next_id = 900;
    ZoneRegistry sentinel(NextId, &sentinel_next_id);
    const auto sentinel_ids = SeedSixZones(&sentinel);
    assert(truncated.Load(&sentinel) == Status::kCorrupt);
    assert(sentinel.Snapshot(sentinel_ids[0], 0, &snapshot) == Status::kOk);

    // A future schema fails safely, and a newer future generation prevents a
    // stale known record from being loaded.
    MemoryBlobStore future_store;
    ZonePersistence future(future_store);
    ZoneId future_next_id = 400;
    ZoneRegistry future_source(NextId, &future_next_id);
    const auto future_ids = SeedSixZones(&future_source);
    assert(future.Save(future_source) == Status::kOk);
    assert(future_source.ConfigureZone(future_ids[0], "Future AC",
                                       "Future Room",
                                       AllCapabilities()) == Status::kOk);
    assert(future.Save(future_source) == Status::kOk);
    future_store.SetSchemaVersion(1, kZonePersistenceSchemaVersion + 1);
    ZoneRegistry future_target;
    assert(future.Load(&future_target) == Status::kUnknownVersion);
    assert(future_target.DiscoveredCount() == 0);

    future_store.SetSchemaVersion(0, kZonePersistenceSchemaVersion + 1);
    assert(future.Load(&future_target) == Status::kUnknownVersion);
    return 0;
}
