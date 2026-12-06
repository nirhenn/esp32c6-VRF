#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "zone_core/zone_registry.h"
#include "zone_core/zone_types.h"

namespace zone_core {

class HvacCommandQueue {
public:
    explicit HvacCommandQueue(ZoneRegistry &registry);

    Status Submit(HvacCommand *command, int64_t now_us);
    bool DequeueNext(int64_t now_us, HvacCommand *command);
    Status CompleteDispatched(ZoneId zone_id, uint64_t dispatch_sequence,
                              CommandStatus status, int32_t error,
                              int64_t now_us);
    void Expire(int64_t now_us);

    std::size_t PendingZoneCount() const;
    std::size_t SnapshotResults(CommandResult *results,
                                std::size_t capacity) const;

private:
    static constexpr std::size_t kFieldCount = 5;

    struct PendingBucket {
        bool active = false;
        bool in_flight = false;
        ZoneId zone_id = kInvalidZoneId;
        FieldMask fields = 0;
        HvacValues values{};
        std::array<uint64_t, kFieldCount> sequences{};
        std::array<int64_t, kFieldCount> deadlines{};
        std::array<CommandOrigin, kFieldCount> origins{};
        FieldMask dispatched_fields = 0;
        HvacValues dispatched_values{};
        uint32_t dispatched_confirmed_version = 0;
        uint64_t dispatched_command_sequence = 0;
        std::array<uint64_t, kFieldCount> dispatched_sequences{};
        std::array<int64_t, kFieldCount> dispatched_deadlines{};
    };

    static int FieldIndex(FieldMask field);
    static FieldMask FieldForIndex(std::size_t index);
    int BucketForZoneLocked(ZoneId zone_id) const;
    int EmptyBucketLocked() const;
    void PushResultLocked(const CommandResult &result);
    void ExpireLocked(int64_t now_us);
    void RefreshRegistryRequestedLocked(PendingBucket *bucket);
    void ClearFieldLocked(PendingBucket *bucket, std::size_t field_index);
    bool DispatchedMatchesConfirmedLocked(const PendingBucket &bucket,
                                          int64_t now_us) const;
    Status ValidateLocked(const HvacCommand &command, int64_t now_us,
                          const ZoneSnapshot &snapshot,
                          const PendingBucket *bucket) const;

    ZoneRegistry &registry_;
    mutable std::mutex mutex_;
    std::array<PendingBucket, kMaxEnabledZones> buckets_{};
    std::array<CommandResult, kCommandResultCapacity> results_{};
    std::size_t result_head_ = 0;
    std::size_t result_count_ = 0;
    std::size_t next_dequeue_index_ = 0;
    uint64_t next_sequence_ = 1;
};

}  // namespace zone_core
