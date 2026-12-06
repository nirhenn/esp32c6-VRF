#include "zone_core/zone_persistence.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace zone_core {
namespace {

constexpr std::array<uint8_t, 4> kMagic = {'Z', 'C', 'R', '3'};
constexpr std::size_t kHeaderSize = 24;
constexpr std::size_t kControllerPayloadSize =
    sizeof(uint64_t) + sizeof(uint16_t) + kControllerAddressCapacity + 1;
constexpr std::size_t kZonePayloadSize =
    sizeof(uint64_t) + 1 + 1 + sizeof(uint16_t) + kZoneNameCapacity +
    kRoomNameCapacity + 1 + sizeof(uint16_t) + sizeof(uint32_t);

void PutU16(uint8_t *destination, uint16_t value)
{
    destination[0] = static_cast<uint8_t>(value);
    destination[1] = static_cast<uint8_t>(value >> 8);
}

void PutU32(uint8_t *destination, uint32_t value)
{
    for (std::size_t index = 0; index < 4; ++index) {
        destination[index] = static_cast<uint8_t>(value >> (index * 8));
    }
}

void PutU64(uint8_t *destination, uint64_t value)
{
    for (std::size_t index = 0; index < 8; ++index) {
        destination[index] = static_cast<uint8_t>(value >> (index * 8));
    }
}

uint16_t GetU16(const uint8_t *source)
{
    return static_cast<uint16_t>(source[0]) |
           (static_cast<uint16_t>(source[1]) << 8);
}

uint32_t GetU32(const uint8_t *source)
{
    uint32_t value = 0;
    for (std::size_t index = 0; index < 4; ++index) {
        value |= static_cast<uint32_t>(source[index]) << (index * 8);
    }
    return value;
}

uint64_t GetU64(const uint8_t *source)
{
    uint64_t value = 0;
    for (std::size_t index = 0; index < 8; ++index) {
        value |= static_cast<uint64_t>(source[index]) << (index * 8);
    }
    return value;
}

uint32_t RecordCrc32(const uint8_t *data, std::size_t size)
{
    if (size < kHeaderSize) {
        return 0;
    }
    uint32_t crc = 0xFFFFFFFFU;
    const auto update = [&crc](const uint8_t *part, std::size_t part_size) {
        for (std::size_t index = 0; index < part_size; ++index) {
            crc ^= part[index];
            for (int bit = 0; bit < 8; ++bit) {
                const uint32_t mask = 0U - (crc & 1U);
                crc = (crc >> 1) ^ (0xEDB88320U & mask);
            }
        }
    };
    update(data, 20);
    update(data + kHeaderSize, size - kHeaderSize);
    return ~crc;
}

bool IsTerminated(const char *text, std::size_t capacity)
{
    return text != nullptr && std::memchr(text, '\0', capacity) != nullptr;
}

bool ValidCapabilities(CapabilityMask capabilities)
{
    constexpr CapabilityMask kAllCapabilities =
        kCapabilityPower | kCapabilityMode | kCapabilityFan |
        kCapabilityCoolingSetpoint | kCapabilityHeatingSetpoint |
        kCapabilityLocalTemperature;
    return (capabilities & ~kAllCapabilities) == 0;
}

}  // namespace

ZonePersistence::ZonePersistence(ZoneBlobStore &store) : store_(store)
{
}

Status ZonePersistence::Encode(uint32_t generation,
                               const ControllerBinding &binding,
                               const ZoneConfiguration *zones,
                               std::size_t zone_count, uint8_t *output,
                               std::size_t capacity, std::size_t *size)
{
    if (generation == 0 || binding.identity == 0 || binding.port == 0 ||
        !IsTerminated(binding.address.data(), binding.address.size()) ||
        zone_count > kMaxDiscoveredZones ||
        (zone_count != 0 && zones == nullptr) || output == nullptr ||
        size == nullptr) {
        return Status::kInvalidArgument;
    }
    const std::size_t payload_size =
        kControllerPayloadSize + zone_count * kZonePayloadSize;
    const std::size_t total_size = kHeaderSize + payload_size;
    if (total_size > capacity || total_size > kMaxZonePersistenceRecordSize) {
        return Status::kCapacityExceeded;
    }

    std::fill(output, output + total_size, 0);
    std::memcpy(output, kMagic.data(), kMagic.size());
    PutU16(output + 4, kZonePersistenceSchemaVersion);
    PutU16(output + 6, static_cast<uint16_t>(kHeaderSize));
    PutU32(output + 8, static_cast<uint32_t>(total_size));
    PutU32(output + 12, generation);
    PutU32(output + 16, static_cast<uint32_t>(payload_size));

    uint8_t *cursor = output + kHeaderSize;
    PutU64(cursor, binding.identity);
    cursor += sizeof(uint64_t);
    PutU16(cursor, binding.port);
    cursor += sizeof(uint16_t);
    std::memcpy(cursor, binding.address.data(), binding.address.size());
    cursor += binding.address.size();
    *cursor++ = static_cast<uint8_t>(zone_count);

    for (std::size_t index = 0; index < zone_count; ++index) {
        const ZoneConfiguration &zone = zones[index];
        PutU64(cursor, zone.id);
        cursor += sizeof(uint64_t);
        *cursor++ = zone.ccm_index;
        *cursor++ = static_cast<uint8_t>((zone.enabled ? 1U : 0U) |
                                         (zone.favorite ? 2U : 0U));
        PutU16(cursor, zone.capabilities);
        cursor += sizeof(uint16_t);
        std::memcpy(cursor, zone.name.data(), zone.name.size());
        cursor += zone.name.size();
        std::memcpy(cursor, zone.room.data(), zone.room.size());
        cursor += zone.room.size();
        *cursor++ = zone.assignments.zigbee_endpoint;
        PutU16(cursor, zone.assignments.matter_endpoint);
        cursor += sizeof(uint16_t);
        PutU32(cursor, zone.assignments.hap_accessory_id);
        cursor += sizeof(uint32_t);
    }
    PutU32(output + 20, RecordCrc32(output, total_size));
    *size = total_size;
    return Status::kOk;
}

Status ZonePersistence::Decode(const uint8_t *data, std::size_t size,
                               DecodedRecord *record)
{
    if (data == nullptr || record == nullptr || size < kHeaderSize) {
        return Status::kCorrupt;
    }
    *record = DecodedRecord{};
    if (!std::equal(kMagic.begin(), kMagic.end(), data)) {
        return Status::kCorrupt;
    }
    if (GetU16(data + 6) != kHeaderSize || GetU32(data + 8) != size ||
        GetU32(data + 16) != size - kHeaderSize) {
        return Status::kCorrupt;
    }
    const uint32_t generation = GetU32(data + 12);
    if (generation == 0 || GetU32(data + 20) != RecordCrc32(data, size)) {
        return Status::kCorrupt;
    }
    // Preserve the generation for a structurally valid future schema. Load()
    // uses it to avoid silently rolling back to an older known record.
    record->generation = generation;
    if (GetU16(data + 4) != kZonePersistenceSchemaVersion) {
        return Status::kUnknownVersion;
    }
    if (size < kHeaderSize + kControllerPayloadSize) {
        return Status::kCorrupt;
    }

    const uint8_t *cursor = data + kHeaderSize;
    record->binding.identity = GetU64(cursor);
    cursor += sizeof(uint64_t);
    record->binding.port = GetU16(cursor);
    cursor += sizeof(uint16_t);
    std::memcpy(record->binding.address.data(), cursor,
                record->binding.address.size());
    cursor += record->binding.address.size();
    const std::size_t zone_count = *cursor++;
    const std::size_t expected_size =
        kHeaderSize + kControllerPayloadSize + zone_count * kZonePayloadSize;
    if (zone_count > kMaxDiscoveredZones || expected_size != size ||
        record->binding.identity == 0 || record->binding.port == 0 ||
        !IsTerminated(record->binding.address.data(),
                      record->binding.address.size())) {
        return Status::kCorrupt;
    }

    std::size_t enabled_count = 0;
    std::size_t favorite_count = 0;
    for (std::size_t index = 0; index < zone_count; ++index) {
        ZoneConfiguration &zone = record->zones[index];
        zone.id = GetU64(cursor);
        cursor += sizeof(uint64_t);
        zone.ccm_index = *cursor++;
        const uint8_t flags = *cursor++;
        if ((flags & ~3U) != 0) {
            return Status::kCorrupt;
        }
        zone.enabled = (flags & 1U) != 0;
        zone.favorite = (flags & 2U) != 0;
        zone.capabilities = GetU16(cursor);
        cursor += sizeof(uint16_t);
        std::memcpy(zone.name.data(), cursor, zone.name.size());
        cursor += zone.name.size();
        std::memcpy(zone.room.data(), cursor, zone.room.size());
        cursor += zone.room.size();
        zone.assignments.zigbee_endpoint = *cursor++;
        zone.assignments.matter_endpoint = GetU16(cursor);
        cursor += sizeof(uint16_t);
        zone.assignments.hap_accessory_id = GetU32(cursor);
        cursor += sizeof(uint32_t);

        if (zone.id == kInvalidZoneId ||
            zone.ccm_index >= kMaxDiscoveredZones ||
            !ValidCapabilities(zone.capabilities) ||
            !IsTerminated(zone.name.data(), zone.name.size()) ||
            !IsTerminated(zone.room.data(), zone.room.size()) ||
            (zone.favorite && !zone.enabled)) {
            return Status::kCorrupt;
        }
        enabled_count += zone.enabled ? 1 : 0;
        favorite_count += zone.favorite ? 1 : 0;
        if (enabled_count > kMaxEnabledZones || favorite_count > 1) {
            return Status::kCorrupt;
        }
        for (std::size_t other_index = 0; other_index < index; ++other_index) {
            const ZoneConfiguration &other = record->zones[other_index];
            if (zone.id == other.id || zone.ccm_index == other.ccm_index ||
                (zone.assignments.zigbee_endpoint != 0 &&
                 zone.assignments.zigbee_endpoint ==
                     other.assignments.zigbee_endpoint) ||
                (zone.assignments.matter_endpoint != 0 &&
                 zone.assignments.matter_endpoint ==
                     other.assignments.matter_endpoint) ||
                (zone.assignments.hap_accessory_id != 0 &&
                 zone.assignments.hap_accessory_id ==
                     other.assignments.hap_accessory_id)) {
                return Status::kCorrupt;
            }
        }
    }
    record->valid = true;
    record->status = Status::kOk;
    record->generation = generation;
    record->zone_count = zone_count;
    return Status::kOk;
}

Status ZonePersistence::ReadAndDecode(std::size_t slot,
                                      DecodedRecord *record)
{
    std::size_t size = 0;
    const Status read = store_.Read(slot, buffer_.data(), buffer_.size(), &size);
    if (read != Status::kOk) {
        *record = DecodedRecord{};
        record->status =
            read == Status::kCapacityExceeded ? Status::kCorrupt : read;
        return record->status;
    }
    const Status decoded = Decode(buffer_.data(), size, record);
    record->status = decoded;
    return decoded;
}

Status ZonePersistence::Save(const ZoneRegistry &registry)
{
    std::lock_guard<std::mutex> lock(mutex_);
    ControllerBinding binding{};
    int newest_slot = -1;
    uint32_t newest_generation = 0;
    uint32_t newest_unknown_generation = 0;
    for (std::size_t slot = 0; slot < kZonePersistenceSlotCount; ++slot) {
        const Status status = ReadAndDecode(slot, &decoded_);
        if (status == Status::kStorageError) {
            return status;
        }
        if (status == Status::kUnknownVersion) {
            newest_unknown_generation =
                std::max(newest_unknown_generation, decoded_.generation);
        }
        if (status == Status::kOk &&
            (newest_slot < 0 ||
             decoded_.generation > newest_generation)) {
            newest_slot = static_cast<int>(slot);
            newest_generation = decoded_.generation;
        }
    }
    if (newest_unknown_generation >= newest_generation &&
        newest_unknown_generation != 0) {
        return Status::kUnknownVersion;
    }
    if (newest_generation == std::numeric_limits<uint32_t>::max()) {
        return Status::kStorageError;
    }
    const uint32_t next_generation = newest_generation + 1;
    const std::size_t target_slot =
        newest_slot < 0 ? 0 : (static_cast<std::size_t>(newest_slot) + 1) % 2;
    std::size_t count = 0;
    Status result = registry.ExportConfiguration(
        &binding, decoded_.zones.data(), decoded_.zones.size(), &count);
    if (result != Status::kOk) {
        return result;
    }
    std::size_t encoded_size = 0;
    result = Encode(next_generation, binding, decoded_.zones.data(), count,
                    buffer_.data(), buffer_.size(), &encoded_size);
    if (result != Status::kOk) {
        return result;
    }
    result = store_.Write(target_slot, buffer_.data(), encoded_size);
    if (result != Status::kOk) {
        return result;
    }
    result = ReadAndDecode(target_slot, &decoded_);
    if (result != Status::kOk ||
        decoded_.generation != next_generation) {
        return Status::kStorageError;
    }
    return Status::kOk;
}

Status ZonePersistence::Load(ZoneRegistry *registry)
{
    if (registry == nullptr) {
        return Status::kInvalidArgument;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    int newest = -1;
    uint32_t newest_generation = 0;
    uint32_t newest_unknown_generation = 0;
    bool saw_corrupt = false;
    bool saw_storage_error = false;
    for (std::size_t slot = 0; slot < kZonePersistenceSlotCount; ++slot) {
        const Status status = ReadAndDecode(slot, &decoded_);
        if (status == Status::kUnknownVersion) {
            newest_unknown_generation =
                std::max(newest_unknown_generation, decoded_.generation);
        }
        saw_corrupt |= status == Status::kCorrupt ||
                       status == Status::kCapacityExceeded;
        saw_storage_error |= status == Status::kStorageError;
        if (status == Status::kOk &&
            (newest < 0 || decoded_.generation > newest_generation)) {
            newest = static_cast<int>(slot);
            newest_generation = decoded_.generation;
        }
    }
    if (saw_storage_error) {
        return Status::kStorageError;
    }
    if (newest < 0) {
        if (newest_unknown_generation != 0) {
            return Status::kUnknownVersion;
        }
        return saw_corrupt ? Status::kCorrupt : Status::kNotFound;
    }
    if (newest_unknown_generation >= newest_generation) {
        return Status::kUnknownVersion;
    }
    const Status status =
        ReadAndDecode(static_cast<std::size_t>(newest), &decoded_);
    if (status != Status::kOk || decoded_.generation != newest_generation) {
        return Status::kStorageError;
    }
    return registry->RestoreConfiguration(
        decoded_.binding, decoded_.zones.data(), decoded_.zone_count);
}

}  // namespace zone_core
