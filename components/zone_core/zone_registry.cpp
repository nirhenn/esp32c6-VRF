#include "zone_core/zone_registry.h"

#include <algorithm>
#include <cstring>

namespace zone_core {
namespace {

bool IsTerminated(const char *text, std::size_t capacity)
{
    return text != nullptr && std::memchr(text, '\0', capacity) != nullptr;
}

template <std::size_t Capacity>
bool CopyText(std::array<char, Capacity> *destination, const char *source)
{
    if (destination == nullptr || !IsTerminated(source, Capacity)) {
        return false;
    }
    const std::size_t length = std::strlen(source);
    destination->fill('\0');
    std::memcpy(destination->data(), source, length);
    return true;
}

bool IsValidCapabilities(CapabilityMask capabilities)
{
    constexpr CapabilityMask kAllCapabilities =
        kCapabilityPower | kCapabilityMode | kCapabilityFan |
        kCapabilityCoolingSetpoint | kCapabilityHeatingSetpoint |
        kCapabilityLocalTemperature;
    return (capabilities & ~kAllCapabilities) == 0;
}

bool IsValidConfirmedState(const ConfirmedZoneState &state)
{
    return IsValidHvacMode(state.values.mode) &&
           IsValidFanMode(state.values.fan) &&
           IsValidSetpoint(state.values.cooling_setpoint_centi_c) &&
           IsValidSetpoint(state.values.heating_setpoint_centi_c) &&
           IsValidDeadband(state.values) &&
           IsValidTemperature(state.local_temperature_centi_c);
}

bool IsFieldMatch(FieldMask field, const RequestedZoneState &requested,
                  const ConfirmedZoneState &confirmed)
{
    switch (field) {
        case kFieldPower:
            return requested.values.power == confirmed.values.power;
        case kFieldMode:
            return requested.values.mode == confirmed.values.mode;
        case kFieldFan:
            return requested.values.fan == confirmed.values.fan;
        case kFieldCoolingSetpoint:
            return requested.values.cooling_setpoint_centi_c ==
                   confirmed.values.cooling_setpoint_centi_c;
        case kFieldHeatingSetpoint:
            return requested.values.heating_setpoint_centi_c ==
                   confirmed.values.heating_setpoint_centi_c;
        default:
            return false;
    }
}

void CopyRequestedFields(RequestedZoneState *requested,
                         const HvacCommand &command)
{
    if ((command.fields & kFieldPower) != 0) {
        requested->values.power = command.values.power;
    }
    if ((command.fields & kFieldMode) != 0) {
        requested->values.mode = command.values.mode;
    }
    if ((command.fields & kFieldFan) != 0) {
        requested->values.fan = command.values.fan;
    }
    if ((command.fields & kFieldCoolingSetpoint) != 0) {
        requested->values.cooling_setpoint_centi_c =
            command.values.cooling_setpoint_centi_c;
    }
    if ((command.fields & kFieldHeatingSetpoint) != 0) {
        requested->values.heating_setpoint_centi_c =
            command.values.heating_setpoint_centi_c;
    }
}

}  // namespace

ZoneRegistry::ZoneRegistry(ZoneIdGenerator generator, void *generator_context,
                           FreshnessPolicy freshness)
    : generator_(generator),
      generator_context_(generator_context),
      freshness_(freshness)
{
    if (freshness_.stale_after_us <= 0 ||
        freshness_.offline_after_us < freshness_.stale_after_us) {
        freshness_ = FreshnessPolicy{};
    }
}

Status ZoneRegistry::BindController(const ControllerBinding &binding,
                                    bool allow_identity_change)
{
    if (binding.identity == 0 || binding.port == 0 ||
        !IsTerminated(binding.address.data(), binding.address.size())) {
        return Status::kInvalidArgument;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (has_controller_ && controller_.identity != binding.identity &&
        !allow_identity_change) {
        return Status::kConflict;
    }
    const bool changed_identity =
        has_controller_ && controller_.identity != binding.identity;
    controller_ = binding;
    has_controller_ = true;
    if (changed_identity) {
        for (ZoneRecord &record : zones_) {
            if (record.used) {
                record.confirmed.missing = true;
                record.confirmed.online = false;
            }
        }
    }
    ++configuration_version_;
    return Status::kOk;
}

bool ZoneRegistry::GetControllerBinding(ControllerBinding *binding) const
{
    if (binding == nullptr) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (!has_controller_) {
        return false;
    }
    *binding = controller_;
    return true;
}

int ZoneRegistry::IndexForIdLocked(ZoneId zone_id) const
{
    if (zone_id == kInvalidZoneId) {
        return -1;
    }
    for (std::size_t index = 0; index < zones_.size(); ++index) {
        if (zones_[index].used && zones_[index].configuration.id == zone_id) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

ZoneId ZoneRegistry::GenerateUniqueIdLocked()
{
    for (std::size_t attempt = 0; attempt <= kMaxDiscoveredZones; ++attempt) {
        ZoneId candidate = generator_ != nullptr
                               ? generator_(generator_context_)
                               : fallback_next_id_++;
        if (candidate != kInvalidZoneId && IndexForIdLocked(candidate) < 0) {
            return candidate;
        }
    }
    return kInvalidZoneId;
}

Status ZoneRegistry::DiscoverZone(uint8_t ccm_index,
                                  CapabilityMask capabilities,
                                  const char *name, const char *room,
                                  ZoneId *zone_id)
{
    if (zone_id == nullptr || ccm_index >= kMaxDiscoveredZones ||
        !IsValidCapabilities(capabilities) ||
        !IsTerminated(name, kZoneNameCapacity) ||
        !IsTerminated(room, kRoomNameCapacity)) {
        return Status::kInvalidArgument;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    ZoneRecord &record = zones_[ccm_index];
    if (record.used) {
        record.confirmed.missing = false;
        record.configuration.capabilities = capabilities;
        if (!CopyText(&record.configuration.name, name) ||
            !CopyText(&record.configuration.room, room)) {
            return Status::kInvalidArgument;
        }
        *zone_id = record.configuration.id;
        ++configuration_version_;
        return Status::kOk;
    }
    if (discovered_count_ >= kMaxDiscoveredZones) {
        return Status::kCapacityExceeded;
    }
    const ZoneId generated = GenerateUniqueIdLocked();
    if (generated == kInvalidZoneId) {
        return Status::kCapacityExceeded;
    }
    ZoneRecord candidate{};
    candidate.used = true;
    candidate.configuration.id = generated;
    candidate.configuration.ccm_index = ccm_index;
    candidate.configuration.capabilities = capabilities;
    if (!CopyText(&candidate.configuration.name, name) ||
        !CopyText(&candidate.configuration.room, room)) {
        return Status::kInvalidArgument;
    }
    record = candidate;
    ++discovered_count_;
    ++configuration_version_;
    *zone_id = generated;
    return Status::kOk;
}

Status ZoneRegistry::RemoveZone(ZoneId zone_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const int index = IndexForIdLocked(zone_id);
    if (index < 0) {
        return Status::kNotFound;
    }
    if (zones_[index].configuration.enabled) {
        --enabled_count_;
    }
    zones_[index] = ZoneRecord{};
    --discovered_count_;
    ++configuration_version_;
    return Status::kOk;
}

Status ZoneRegistry::SetZoneEnabled(ZoneId zone_id, bool enabled)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const int index = IndexForIdLocked(zone_id);
    if (index < 0) {
        return Status::kNotFound;
    }
    ZoneRecord &record = zones_[index];
    if (record.configuration.enabled == enabled) {
        return Status::kOk;
    }
    if (enabled && enabled_count_ >= kMaxEnabledZones) {
        return Status::kCapacityExceeded;
    }
    record.configuration.enabled = enabled;
    if (enabled) {
        ++enabled_count_;
    } else {
        --enabled_count_;
    }
    if (!enabled) {
        record.configuration.favorite = false;
        record.requested = RequestedZoneState{};
    }
    ++configuration_version_;
    return Status::kOk;
}

Status ZoneRegistry::ConfigureZone(ZoneId zone_id, const char *name,
                                   const char *room,
                                   CapabilityMask capabilities)
{
    if (!IsValidCapabilities(capabilities) ||
        !IsTerminated(name, kZoneNameCapacity) ||
        !IsTerminated(room, kRoomNameCapacity)) {
        return Status::kInvalidArgument;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const int index = IndexForIdLocked(zone_id);
    if (index < 0) {
        return Status::kNotFound;
    }
    ZoneConfiguration candidate = zones_[index].configuration;
    if (!CopyText(&candidate.name, name) || !CopyText(&candidate.room, room)) {
        return Status::kInvalidArgument;
    }
    candidate.capabilities = capabilities;
    zones_[index].configuration = candidate;
    ++configuration_version_;
    return Status::kOk;
}

bool ZoneRegistry::AssignmentsUniqueLocked(
    ZoneId zone_id, const ProtocolAssignments &assignments) const
{
    for (const ZoneRecord &record : zones_) {
        if (!record.used || record.configuration.id == zone_id) {
            continue;
        }
        const ProtocolAssignments &other = record.configuration.assignments;
        if ((assignments.zigbee_endpoint != 0 &&
             assignments.zigbee_endpoint == other.zigbee_endpoint) ||
            (assignments.matter_endpoint != 0 &&
             assignments.matter_endpoint == other.matter_endpoint) ||
            (assignments.hap_accessory_id != 0 &&
             assignments.hap_accessory_id == other.hap_accessory_id)) {
            return false;
        }
    }
    return true;
}

Status ZoneRegistry::SetProtocolAssignments(
    ZoneId zone_id, const ProtocolAssignments &assignments)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const int index = IndexForIdLocked(zone_id);
    if (index < 0) {
        return Status::kNotFound;
    }
    if (!AssignmentsUniqueLocked(zone_id, assignments)) {
        return Status::kConflict;
    }
    zones_[index].configuration.assignments = assignments;
    ++configuration_version_;
    return Status::kOk;
}

Status ZoneRegistry::SetFavorite(ZoneId zone_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const int index = IndexForIdLocked(zone_id);
    if (index < 0 || !zones_[index].configuration.enabled) {
        return index < 0 ? Status::kNotFound : Status::kDisabled;
    }
    for (ZoneRecord &record : zones_) {
        if (record.used) {
            record.configuration.favorite = false;
        }
    }
    zones_[index].configuration.favorite = true;
    ++configuration_version_;
    return Status::kOk;
}

Status ZoneRegistry::MarkMissing(ZoneId zone_id, bool missing)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const int index = IndexForIdLocked(zone_id);
    if (index < 0) {
        return Status::kNotFound;
    }
    zones_[index].confirmed.missing = missing;
    if (missing) {
        zones_[index].confirmed.online = false;
    }
    return Status::kOk;
}

void ZoneRegistry::MatchRequestedLocked(ZoneRecord *record)
{
    if (record == nullptr || record->requested.fields == 0) {
        return;
    }
    FieldMask matched = 0;
    constexpr FieldMask kFields[] = {
        kFieldPower, kFieldMode, kFieldFan, kFieldCoolingSetpoint,
        kFieldHeatingSetpoint,
    };
    for (FieldMask field : kFields) {
        if ((record->requested.fields & field) != 0 &&
            IsFieldMatch(field, record->requested, record->confirmed)) {
            matched |= field;
        }
    }
    record->requested.fields &= ~matched;
    if (record->requested.fields == 0) {
        record->requested.status = CommandStatus::kConfirmed;
        record->requested.result_error = 0;
    }
}

Status ZoneRegistry::ApplyConfirmedState(ZoneId zone_id,
                                         const ConfirmedZoneState &confirmed,
                                         int64_t now_us)
{
    if (now_us < 0 || !IsValidConfirmedState(confirmed)) {
        return Status::kInvalidArgument;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const int index = IndexForIdLocked(zone_id);
    if (index < 0) {
        return Status::kNotFound;
    }
    ZoneRecord &record = zones_[index];
    const uint32_t next_version = record.confirmed.version + 1;
    record.confirmed = confirmed;
    record.confirmed.initialized = true;
    record.confirmed.online = true;
    record.confirmed.missing = false;
    record.confirmed.version = next_version;
    record.confirmed.last_success_us = now_us;
    record.confirmed.last_error = 0;
    MatchRequestedLocked(&record);
    return Status::kOk;
}

Status ZoneRegistry::RecordError(ZoneId zone_id, int32_t error)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const int index = IndexForIdLocked(zone_id);
    if (index < 0) {
        return Status::kNotFound;
    }
    zones_[index].confirmed.last_error = error;
    return Status::kOk;
}

Status ZoneRegistry::SetRequestedState(const HvacCommand &command)
{
    if (command.sequence == 0 || command.deadline_us <= 0 ||
        !IsValidFieldMask(command.fields)) {
        return Status::kInvalidArgument;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const int index = IndexForIdLocked(command.zone_id);
    if (index < 0) {
        return Status::kNotFound;
    }
    ZoneRecord &record = zones_[index];
    if (!record.configuration.enabled) {
        return Status::kDisabled;
    }
    CopyRequestedFields(&record.requested, command);
    record.requested.fields |= command.fields;
    record.requested.sequence = command.sequence;
    record.requested.origin = command.origin;
    record.requested.status = CommandStatus::kPending;
    record.requested.deadline_us = command.deadline_us;
    record.requested.result_error = 0;
    return Status::kOk;
}

Status ZoneRegistry::ReplaceRequestedState(
    ZoneId zone_id, const RequestedZoneState &requested)
{
    if ((requested.fields != 0 && !IsValidFieldMask(requested.fields)) ||
        (requested.fields != 0 && requested.sequence == 0) ||
        (requested.fields != 0 && requested.deadline_us <= 0)) {
        return Status::kInvalidArgument;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const int index = IndexForIdLocked(zone_id);
    if (index < 0) {
        return Status::kNotFound;
    }
    if (!zones_[index].configuration.enabled && requested.fields != 0) {
        return Status::kDisabled;
    }
    zones_[index].requested = requested;
    return Status::kOk;
}

Status ZoneRegistry::SetRequestedResult(ZoneId zone_id, uint64_t sequence,
                                        FieldMask fields,
                                        CommandStatus status, int32_t error)
{
    if (sequence == 0 || !IsValidFieldMask(fields) ||
        status == CommandStatus::kNone || status == CommandStatus::kPending) {
        return Status::kInvalidArgument;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const int index = IndexForIdLocked(zone_id);
    if (index < 0) {
        return Status::kNotFound;
    }
    RequestedZoneState &requested = zones_[index].requested;
    if (requested.sequence != sequence) {
        return Status::kConflict;
    }
    requested.fields &= ~fields;
    requested.status = status;
    requested.result_error = error;
    return Status::kOk;
}

ZoneSnapshot ZoneRegistry::MakeSnapshotLocked(const ZoneRecord &record,
                                              int64_t now_us) const
{
    ZoneSnapshot snapshot{};
    snapshot.configuration = record.configuration;
    snapshot.confirmed = record.confirmed;
    snapshot.requested = record.requested;
    snapshot.configuration_version = configuration_version_;
    if (snapshot.confirmed.missing) {
        snapshot.confirmed.online = false;
        snapshot.stale = true;
    } else if (snapshot.confirmed.initialized &&
               now_us >= snapshot.confirmed.last_success_us) {
        const int64_t age = now_us - snapshot.confirmed.last_success_us;
        snapshot.stale = age >= freshness_.stale_after_us;
        if (age >= freshness_.offline_after_us) {
            snapshot.confirmed.online = false;
        }
    }
    return snapshot;
}

Status ZoneRegistry::Snapshot(ZoneId zone_id, int64_t now_us,
                              ZoneSnapshot *snapshot) const
{
    if (snapshot == nullptr || now_us < 0) {
        return Status::kInvalidArgument;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const int index = IndexForIdLocked(zone_id);
    if (index < 0) {
        return Status::kNotFound;
    }
    *snapshot = MakeSnapshotLocked(zones_[index], now_us);
    return Status::kOk;
}

std::size_t ZoneRegistry::SnapshotDiscovered(ZoneSnapshot *snapshots,
                                             std::size_t capacity,
                                             int64_t now_us) const
{
    if (snapshots == nullptr || capacity == 0 || now_us < 0) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    std::size_t written = 0;
    for (const ZoneRecord &record : zones_) {
        if (record.used && written < capacity) {
            snapshots[written++] = MakeSnapshotLocked(record, now_us);
        }
    }
    return written;
}

std::size_t ZoneRegistry::SnapshotEnabled(ZoneSnapshot *snapshots,
                                          std::size_t capacity,
                                          int64_t now_us) const
{
    if (snapshots == nullptr || capacity == 0 || now_us < 0) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    std::size_t written = 0;
    for (const ZoneRecord &record : zones_) {
        if (record.used && record.configuration.enabled && written < capacity) {
            snapshots[written++] = MakeSnapshotLocked(record, now_us);
        }
    }
    return written;
}

Status ZoneRegistry::ExportConfiguration(
    ControllerBinding *binding, ZoneConfiguration *configurations,
    std::size_t capacity, std::size_t *count) const
{
    if (binding == nullptr || configurations == nullptr || count == nullptr ||
        capacity < kMaxDiscoveredZones) {
        return Status::kInvalidArgument;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (!has_controller_) {
        return Status::kNotFound;
    }
    *binding = controller_;
    std::size_t written = 0;
    for (const ZoneRecord &record : zones_) {
        if (record.used && written < capacity) {
            configurations[written++] = record.configuration;
        }
    }
    *count = written;
    return Status::kOk;
}

Status ZoneRegistry::RestoreConfiguration(
    const ControllerBinding &binding,
    const ZoneConfiguration *configurations, std::size_t count)
{
    if (binding.identity == 0 || binding.port == 0 ||
        !IsTerminated(binding.address.data(), binding.address.size()) ||
        count > kMaxDiscoveredZones ||
        (count != 0 && configurations == nullptr)) {
        return Status::kInvalidArgument;
    }

    std::size_t enabled_count = 0;
    std::size_t favorite_count = 0;
    for (std::size_t index = 0; index < count; ++index) {
        const ZoneConfiguration &configuration = configurations[index];
        if (configuration.id == kInvalidZoneId ||
            configuration.ccm_index >= kMaxDiscoveredZones ||
            !IsValidCapabilities(configuration.capabilities) ||
            !IsTerminated(configuration.name.data(), configuration.name.size()) ||
            !IsTerminated(configuration.room.data(), configuration.room.size()) ||
            (configuration.favorite && !configuration.enabled)) {
            return Status::kCorrupt;
        }
        enabled_count += configuration.enabled ? 1 : 0;
        favorite_count += configuration.favorite ? 1 : 0;
        if (enabled_count > kMaxEnabledZones || favorite_count > 1) {
            return Status::kCorrupt;
        }
        for (std::size_t other_index = 0; other_index < index; ++other_index) {
            const ZoneConfiguration &other = configurations[other_index];
            if (configuration.id == other.id ||
                configuration.ccm_index == other.ccm_index ||
                (configuration.assignments.zigbee_endpoint != 0 &&
                 configuration.assignments.zigbee_endpoint ==
                     other.assignments.zigbee_endpoint) ||
                (configuration.assignments.matter_endpoint != 0 &&
                 configuration.assignments.matter_endpoint ==
                     other.assignments.matter_endpoint) ||
                (configuration.assignments.hap_accessory_id != 0 &&
                 configuration.assignments.hap_accessory_id ==
                     other.assignments.hap_accessory_id)) {
                return Status::kCorrupt;
            }
        }
    }

    std::lock_guard<std::mutex> lock(mutex_);
    zones_ = {};
    for (std::size_t index = 0; index < count; ++index) {
        const ZoneConfiguration &configuration = configurations[index];
        ZoneRecord &record = zones_[configuration.ccm_index];
        record.used = true;
        record.configuration = configuration;
    }
    controller_ = binding;
    has_controller_ = true;
    discovered_count_ = count;
    enabled_count_ = enabled_count;
    ++configuration_version_;
    return Status::kOk;
}

std::size_t ZoneRegistry::DiscoveredCount() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return discovered_count_;
}

std::size_t ZoneRegistry::EnabledCount() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return enabled_count_;
}

uint32_t ZoneRegistry::ConfigurationVersion() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return configuration_version_;
}

}  // namespace zone_core
