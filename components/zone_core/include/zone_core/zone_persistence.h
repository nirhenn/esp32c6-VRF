#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "zone_core/zone_registry.h"
#include "zone_core/zone_types.h"

namespace zone_core {

constexpr uint16_t kZonePersistenceSchemaVersion = 1;
constexpr std::size_t kZonePersistenceSlotCount = 2;
constexpr std::size_t kMaxZonePersistenceRecordSize = 6144;

class ZoneBlobStore {
public:
    virtual ~ZoneBlobStore() = default;
    virtual Status Read(std::size_t slot, uint8_t *data, std::size_t capacity,
                        std::size_t *size) = 0;
    virtual Status Write(std::size_t slot, const uint8_t *data,
                         std::size_t size) = 0;
};

class ZonePersistence {
public:
    explicit ZonePersistence(ZoneBlobStore &store);

    Status Save(const ZoneRegistry &registry);
    Status Load(ZoneRegistry *registry);

private:
    struct DecodedRecord {
        bool valid = false;
        Status status = Status::kNotFound;
        uint32_t generation = 0;
        ControllerBinding binding{};
        std::size_t zone_count = 0;
        std::array<ZoneConfiguration, kMaxDiscoveredZones> zones{};
    };

    Status ReadAndDecode(std::size_t slot, DecodedRecord *record);
    static Status Encode(uint32_t generation,
                         const ControllerBinding &binding,
                         const ZoneConfiguration *zones,
                         std::size_t zone_count, uint8_t *output,
                         std::size_t capacity, std::size_t *size);
    static Status Decode(const uint8_t *data, std::size_t size,
                         DecodedRecord *record);

    ZoneBlobStore &store_;
    std::mutex mutex_;
    std::array<uint8_t, kMaxZonePersistenceRecordSize> buffer_{};
    // Persistence is expected to be long-lived/static on the device. Keep the
    // maximum-sized decode workspace here instead of consuming the ESP task
    // stack during save and boot-time recovery.
    DecodedRecord decoded_{};
};

}  // namespace zone_core
