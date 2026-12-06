#include "zone_core/hvac_command_queue.h"

#include <algorithm>
#include <limits>

namespace zone_core {
namespace {

constexpr std::array<FieldMask, 5> kFields = {
    kFieldPower,
    kFieldMode,
    kFieldFan,
    kFieldCoolingSetpoint,
    kFieldHeatingSetpoint,
};

bool IsValidOrigin(CommandOrigin origin)
{
    switch (origin) {
        case CommandOrigin::kUi:
        case CommandOrigin::kZigbee:
        case CommandOrigin::kMatter:
        case CommandOrigin::kHap:
        case CommandOrigin::kInternal:
            return true;
    }
    return false;
}

void CopyFieldValue(HvacValues *destination, const HvacValues &source,
                    FieldMask field)
{
    switch (field) {
        case kFieldPower:
            destination->power = source.power;
            break;
        case kFieldMode:
            destination->mode = source.mode;
            break;
        case kFieldFan:
            destination->fan = source.fan;
            break;
        case kFieldCoolingSetpoint:
            destination->cooling_setpoint_centi_c =
                source.cooling_setpoint_centi_c;
            break;
        case kFieldHeatingSetpoint:
            destination->heating_setpoint_centi_c =
                source.heating_setpoint_centi_c;
            break;
        default:
            break;
    }
}

}  // namespace

HvacCommandQueue::HvacCommandQueue(ZoneRegistry &registry) : registry_(registry)
{
}

int HvacCommandQueue::FieldIndex(FieldMask field)
{
    for (std::size_t index = 0; index < kFields.size(); ++index) {
        if (kFields[index] == field) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

FieldMask HvacCommandQueue::FieldForIndex(std::size_t index)
{
    return index < kFields.size() ? kFields[index] : 0;
}

int HvacCommandQueue::BucketForZoneLocked(ZoneId zone_id) const
{
    for (std::size_t index = 0; index < buckets_.size(); ++index) {
        if (buckets_[index].active && buckets_[index].zone_id == zone_id) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

int HvacCommandQueue::EmptyBucketLocked() const
{
    for (std::size_t index = 0; index < buckets_.size(); ++index) {
        if (!buckets_[index].active) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

void HvacCommandQueue::PushResultLocked(const CommandResult &result)
{
    results_[result_head_] = result;
    result_head_ = (result_head_ + 1) % results_.size();
    if (result_count_ < results_.size()) {
        ++result_count_;
    }
}

Status HvacCommandQueue::ValidateLocked(const HvacCommand &command,
                                        int64_t now_us,
                                        const ZoneSnapshot &snapshot,
                                        const PendingBucket *bucket) const
{
    if (command.zone_id == kInvalidZoneId ||
        !IsValidFieldMask(command.fields) || !IsValidOrigin(command.origin) ||
        command.deadline_us <= now_us) {
        return Status::kInvalidArgument;
    }
    if (!snapshot.configuration.enabled) {
        return Status::kDisabled;
    }
    for (FieldMask field : kFields) {
        if ((command.fields & field) == 0) {
            continue;
        }
        const CapabilityMask required =
            CapabilityForField(static_cast<CommandField>(field));
        if ((snapshot.configuration.capabilities & required) == 0) {
            return Status::kUnsupported;
        }
    }
    if ((command.fields & kFieldMode) != 0 &&
        !IsValidHvacMode(command.values.mode)) {
        return Status::kInvalidArgument;
    }
    if ((command.fields & kFieldFan) != 0 &&
        !IsValidFanMode(command.values.fan)) {
        return Status::kInvalidArgument;
    }
    if ((command.fields & kFieldCoolingSetpoint) != 0 &&
        !IsValidSetpoint(command.values.cooling_setpoint_centi_c)) {
        return Status::kInvalidArgument;
    }
    if ((command.fields & kFieldHeatingSetpoint) != 0 &&
        !IsValidSetpoint(command.values.heating_setpoint_centi_c)) {
        return Status::kInvalidArgument;
    }

    HvacValues effective = snapshot.confirmed.values;
    if (bucket != nullptr) {
        for (FieldMask field : kFields) {
            if ((bucket->fields & field) != 0) {
                CopyFieldValue(&effective, bucket->values, field);
            }
        }
    }
    for (FieldMask field : kFields) {
        if ((command.fields & field) != 0) {
            CopyFieldValue(&effective, command.values, field);
        }
    }
    if (!IsValidDeadband(effective)) {
        return Status::kConflict;
    }
    return Status::kOk;
}

void HvacCommandQueue::RefreshRegistryRequestedLocked(PendingBucket *bucket)
{
    if (bucket == nullptr || !bucket->active) {
        return;
    }
    RequestedZoneState requested{};
    requested.fields = bucket->fields;
    requested.values = bucket->values;
    if (bucket->fields != 0) {
        uint64_t latest_sequence = 0;
        int64_t earliest_deadline = std::numeric_limits<int64_t>::max();
        for (std::size_t index = 0; index < kFieldCount; ++index) {
            if ((bucket->fields & FieldForIndex(index)) == 0) {
                continue;
            }
            if (bucket->sequences[index] >= latest_sequence) {
                latest_sequence = bucket->sequences[index];
                requested.origin = bucket->origins[index];
            }
            earliest_deadline =
                std::min(earliest_deadline, bucket->deadlines[index]);
        }
        requested.sequence = latest_sequence;
        requested.deadline_us = earliest_deadline;
        requested.status = bucket->in_flight ? CommandStatus::kDispatched
                                             : CommandStatus::kPending;
    }
    (void)registry_.ReplaceRequestedState(bucket->zone_id, requested);
}

void HvacCommandQueue::ClearFieldLocked(PendingBucket *bucket,
                                        std::size_t field_index)
{
    const FieldMask field = FieldForIndex(field_index);
    bucket->fields &= ~field;
    bucket->sequences[field_index] = 0;
    bucket->deadlines[field_index] = 0;
    bucket->origins[field_index] = CommandOrigin::kInternal;
}

Status HvacCommandQueue::Submit(HvacCommand *command, int64_t now_us)
{
    if (command == nullptr || now_us < 0) {
        return Status::kInvalidArgument;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    command->sequence = next_sequence_++;
    if (next_sequence_ == 0) {
        next_sequence_ = 1;
    }

    ZoneSnapshot snapshot{};
    const Status snapshot_status =
        registry_.Snapshot(command->zone_id, now_us, &snapshot);
    if (snapshot_status != Status::kOk) {
        PushResultLocked(CommandResult{command->zone_id, command->sequence,
                                       command->fields,
                                       CommandStatus::kRejected,
                                       static_cast<int32_t>(snapshot_status)});
        return snapshot_status;
    }

    int bucket_index = BucketForZoneLocked(command->zone_id);
    const PendingBucket *existing =
        bucket_index >= 0 ? &buckets_[bucket_index] : nullptr;
    const Status validation = ValidateLocked(*command, now_us, snapshot, existing);
    if (validation != Status::kOk) {
        PushResultLocked(CommandResult{command->zone_id, command->sequence,
                                       command->fields,
                                       CommandStatus::kRejected,
                                       static_cast<int32_t>(validation)});
        return validation;
    }
    if (bucket_index < 0) {
        bucket_index = EmptyBucketLocked();
        if (bucket_index < 0) {
            PushResultLocked(CommandResult{command->zone_id, command->sequence,
                                           command->fields,
                                           CommandStatus::kRejected,
                                           static_cast<int32_t>(
                                               Status::kCapacityExceeded)});
            return Status::kCapacityExceeded;
        }
        buckets_[bucket_index] = PendingBucket{};
        buckets_[bucket_index].active = true;
        buckets_[bucket_index].zone_id = command->zone_id;
        buckets_[bucket_index].values = snapshot.confirmed.values;
    }

    PendingBucket &bucket = buckets_[bucket_index];
    for (std::size_t index = 0; index < kFieldCount; ++index) {
        const FieldMask field = FieldForIndex(index);
        if ((command->fields & field) == 0) {
            continue;
        }
        const bool already_dispatched =
            bucket.in_flight && (bucket.dispatched_fields & field) != 0 &&
            bucket.dispatched_sequences[index] == bucket.sequences[index];
        if ((bucket.fields & field) != 0 && bucket.sequences[index] != 0 &&
            !already_dispatched) {
            PushResultLocked(CommandResult{
                bucket.zone_id, bucket.sequences[index], field,
                CommandStatus::kSuperseded, 0});
        }
        bucket.fields |= field;
        bucket.sequences[index] = command->sequence;
        bucket.deadlines[index] = command->deadline_us;
        bucket.origins[index] = command->origin;
        CopyFieldValue(&bucket.values, command->values, field);
    }
    RefreshRegistryRequestedLocked(&bucket);
    return Status::kOk;
}

void HvacCommandQueue::ExpireLocked(int64_t now_us)
{
    for (PendingBucket &bucket : buckets_) {
        if (!bucket.active) {
            continue;
        }
        for (std::size_t index = 0; index < kFieldCount; ++index) {
            const FieldMask field = FieldForIndex(index);
            if ((bucket.dispatched_fields & field) != 0 &&
                bucket.dispatched_deadlines[index] <= now_us) {
                const uint64_t dispatched_sequence =
                    bucket.dispatched_sequences[index];
                PushResultLocked(CommandResult{
                    bucket.zone_id, dispatched_sequence, field,
                    CommandStatus::kTimedOut, 0});
                bucket.dispatched_fields &= ~field;
                bucket.dispatched_sequences[index] = 0;
                bucket.dispatched_deadlines[index] = 0;
                if ((bucket.fields & field) != 0 &&
                    bucket.sequences[index] == dispatched_sequence) {
                    ClearFieldLocked(&bucket, index);
                }
            }
            if ((bucket.fields & field) == 0 ||
                bucket.deadlines[index] > now_us) {
                continue;
            }
            const uint64_t sequence = bucket.sequences[index];
            PushResultLocked(CommandResult{bucket.zone_id, sequence, field,
                                           CommandStatus::kTimedOut, 0});
            ClearFieldLocked(&bucket, index);
        }
        if (bucket.dispatched_fields == 0) {
            bucket.in_flight = false;
            bucket.dispatched_command_sequence = 0;
        }
        RefreshRegistryRequestedLocked(&bucket);
        if (bucket.fields == 0 && !bucket.in_flight) {
            bucket = PendingBucket{};
        }
    }
}

void HvacCommandQueue::Expire(int64_t now_us)
{
    if (now_us < 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    ExpireLocked(now_us);
}

bool HvacCommandQueue::DequeueNext(int64_t now_us, HvacCommand *command)
{
    if (command == nullptr || now_us < 0) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    ExpireLocked(now_us);
    for (std::size_t offset = 0; offset < buckets_.size(); ++offset) {
        const std::size_t index =
            (next_dequeue_index_ + offset) % buckets_.size();
        PendingBucket &bucket = buckets_[index];
        if (!bucket.active || bucket.in_flight || bucket.fields == 0) {
            continue;
        }
        ZoneSnapshot dispatch_snapshot{};
        const Status snapshot_status =
            registry_.Snapshot(bucket.zone_id, now_us, &dispatch_snapshot);
        if (snapshot_status != Status::kOk ||
            !dispatch_snapshot.configuration.enabled) {
            const Status rejection = snapshot_status == Status::kOk
                                         ? Status::kDisabled
                                         : snapshot_status;
            for (std::size_t field_index = 0; field_index < kFieldCount;
                 ++field_index) {
                const FieldMask field = FieldForIndex(field_index);
                if ((bucket.fields & field) != 0) {
                    PushResultLocked(CommandResult{
                        bucket.zone_id, bucket.sequences[field_index], field,
                        CommandStatus::kRejected,
                        static_cast<int32_t>(rejection)});
                }
            }
            (void)registry_.ReplaceRequestedState(bucket.zone_id,
                                                   RequestedZoneState{});
            bucket = PendingBucket{};
            continue;
        }
        *command = HvacCommand{};
        command->zone_id = bucket.zone_id;
        command->fields = bucket.fields;
        command->values = bucket.values;
        command->deadline_us = std::numeric_limits<int64_t>::max();
        for (std::size_t field_index = 0; field_index < kFieldCount;
             ++field_index) {
            const FieldMask field = FieldForIndex(field_index);
            if ((bucket.fields & field) == 0) {
                continue;
            }
            if (bucket.sequences[field_index] >= command->sequence) {
                command->sequence = bucket.sequences[field_index];
                command->origin = bucket.origins[field_index];
            }
            command->deadline_us =
                std::min(command->deadline_us, bucket.deadlines[field_index]);
            bucket.dispatched_sequences[field_index] =
                bucket.sequences[field_index];
            bucket.dispatched_deadlines[field_index] =
                bucket.deadlines[field_index];
        }
        const Status validation =
            ValidateLocked(*command, now_us, dispatch_snapshot, nullptr);
        if (validation != Status::kOk) {
            for (std::size_t field_index = 0; field_index < kFieldCount;
                 ++field_index) {
                const FieldMask field = FieldForIndex(field_index);
                if ((bucket.fields & field) != 0) {
                    PushResultLocked(CommandResult{
                        bucket.zone_id, bucket.sequences[field_index], field,
                        CommandStatus::kRejected,
                        static_cast<int32_t>(validation)});
                }
            }
            (void)registry_.ReplaceRequestedState(bucket.zone_id,
                                                   RequestedZoneState{});
            bucket = PendingBucket{};
            continue;
        }
        bucket.dispatched_fields = bucket.fields;
        bucket.dispatched_values = command->values;
        bucket.dispatched_confirmed_version =
            dispatch_snapshot.confirmed.version;
        bucket.dispatched_command_sequence = command->sequence;
        bucket.in_flight = true;
        next_dequeue_index_ = (index + 1) % buckets_.size();
        RefreshRegistryRequestedLocked(&bucket);
        return true;
    }
    return false;
}

bool HvacCommandQueue::DispatchedMatchesConfirmedLocked(
    const PendingBucket &bucket, int64_t now_us) const
{
    ZoneSnapshot snapshot{};
    if (registry_.Snapshot(bucket.zone_id, now_us, &snapshot) != Status::kOk) {
        return false;
    }
    if (snapshot.confirmed.version <= bucket.dispatched_confirmed_version) {
        return false;
    }
    for (std::size_t index = 0; index < kFieldCount; ++index) {
        const FieldMask field = FieldForIndex(index);
        if ((bucket.dispatched_fields & field) == 0) {
            continue;
        }
        switch (field) {
            case kFieldPower:
                if (snapshot.confirmed.values.power !=
                    bucket.dispatched_values.power) {
                    return false;
                }
                break;
            case kFieldMode:
                if (snapshot.confirmed.values.mode !=
                    bucket.dispatched_values.mode) {
                    return false;
                }
                break;
            case kFieldFan:
                if (snapshot.confirmed.values.fan !=
                    bucket.dispatched_values.fan) {
                    return false;
                }
                break;
            case kFieldCoolingSetpoint:
                if (snapshot.confirmed.values.cooling_setpoint_centi_c !=
                    bucket.dispatched_values.cooling_setpoint_centi_c) {
                    return false;
                }
                break;
            case kFieldHeatingSetpoint:
                if (snapshot.confirmed.values.heating_setpoint_centi_c !=
                    bucket.dispatched_values.heating_setpoint_centi_c) {
                    return false;
                }
                break;
            default:
                return false;
        }
    }
    return true;
}

Status HvacCommandQueue::CompleteDispatched(ZoneId zone_id,
                                            uint64_t dispatch_sequence,
                                            CommandStatus status,
                                            int32_t error,
                                            int64_t now_us)
{
    if (status != CommandStatus::kConfirmed &&
        status != CommandStatus::kFailed &&
        status != CommandStatus::kTimedOut) {
        return Status::kInvalidArgument;
    }
    if (dispatch_sequence == 0 || now_us < 0) {
        return Status::kInvalidArgument;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const int bucket_index = BucketForZoneLocked(zone_id);
    if (bucket_index < 0 || !buckets_[bucket_index].in_flight) {
        return Status::kNotFound;
    }
    PendingBucket &bucket = buckets_[bucket_index];
    if (bucket.dispatched_command_sequence != dispatch_sequence) {
        return Status::kConflict;
    }
    if (status == CommandStatus::kConfirmed &&
        !DispatchedMatchesConfirmedLocked(bucket, now_us)) {
        return Status::kConflict;
    }
    for (std::size_t index = 0; index < kFieldCount; ++index) {
        const FieldMask field = FieldForIndex(index);
        if ((bucket.dispatched_fields & field) == 0) {
            continue;
        }
        const uint64_t dispatched_sequence =
            bucket.dispatched_sequences[index];
        PushResultLocked(CommandResult{zone_id, dispatched_sequence, field,
                                       status, error});
        if ((bucket.fields & field) != 0 &&
            bucket.sequences[index] == dispatched_sequence) {
            ClearFieldLocked(&bucket, index);
        }
        bucket.dispatched_sequences[index] = 0;
        bucket.dispatched_deadlines[index] = 0;
    }
    bucket.dispatched_fields = 0;
    bucket.in_flight = false;
    bucket.dispatched_command_sequence = 0;
    RefreshRegistryRequestedLocked(&bucket);
    if (bucket.fields == 0) {
        bucket = PendingBucket{};
    }
    return Status::kOk;
}

std::size_t HvacCommandQueue::PendingZoneCount() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count = 0;
    for (const PendingBucket &bucket : buckets_) {
        if (bucket.active && (bucket.fields != 0 || bucket.in_flight)) {
            ++count;
        }
    }
    return count;
}

std::size_t HvacCommandQueue::SnapshotResults(CommandResult *results,
                                              std::size_t capacity) const
{
    if (results == nullptr || capacity == 0) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const std::size_t written = std::min(capacity, result_count_);
    const std::size_t oldest =
        (result_head_ + results_.size() - result_count_) % results_.size();
    const std::size_t skip = result_count_ - written;
    for (std::size_t index = 0; index < written; ++index) {
        results[index] = results_[(oldest + skip + index) % results_.size()];
    }
    return written;
}

}  // namespace zone_core
