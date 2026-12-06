#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "zone_core/zone_types.h"

namespace zone_core {

using ZoneIdGenerator = ZoneId (*)(void *context);

class ZoneRegistry {
public:
    explicit ZoneRegistry(ZoneIdGenerator generator = nullptr,
                          void *generator_context = nullptr,
                          FreshnessPolicy freshness = {});

    Status BindController(const ControllerBinding &binding,
                          bool allow_identity_change = false);
    bool GetControllerBinding(ControllerBinding *binding) const;

    Status DiscoverZone(uint8_t ccm_index, CapabilityMask capabilities,
                        const char *name, const char *room, ZoneId *zone_id);
    Status RemoveZone(ZoneId zone_id);
    Status SetZoneEnabled(ZoneId zone_id, bool enabled);
    Status ConfigureZone(ZoneId zone_id, const char *name, const char *room,
                         CapabilityMask capabilities);
    Status SetProtocolAssignments(ZoneId zone_id,
                                  const ProtocolAssignments &assignments);
    Status SetFavorite(ZoneId zone_id);
    Status MarkMissing(ZoneId zone_id, bool missing);

    Status ApplyConfirmedState(ZoneId zone_id,
                               const ConfirmedZoneState &confirmed,
                               int64_t now_us);
    Status RecordError(ZoneId zone_id, int32_t error);
    Status SetRequestedState(const HvacCommand &command);
    Status ReplaceRequestedState(ZoneId zone_id,
                                 const RequestedZoneState &requested);
    Status SetRequestedResult(ZoneId zone_id, uint64_t sequence,
                              FieldMask fields, CommandStatus status,
                              int32_t error);

    Status Snapshot(ZoneId zone_id, int64_t now_us,
                    ZoneSnapshot *snapshot) const;
    std::size_t SnapshotDiscovered(ZoneSnapshot *snapshots,
                                   std::size_t capacity,
                                   int64_t now_us) const;
    std::size_t SnapshotEnabled(ZoneSnapshot *snapshots, std::size_t capacity,
                                int64_t now_us) const;
    Status ExportConfiguration(ControllerBinding *binding,
                               ZoneConfiguration *configurations,
                               std::size_t capacity,
                               std::size_t *count) const;
    Status RestoreConfiguration(const ControllerBinding &binding,
                                const ZoneConfiguration *configurations,
                                std::size_t count);

    std::size_t DiscoveredCount() const;
    std::size_t EnabledCount() const;
    uint32_t ConfigurationVersion() const;

private:
    struct ZoneRecord {
        bool used = false;
        ZoneConfiguration configuration{};
        ConfirmedZoneState confirmed{};
        RequestedZoneState requested{};
    };

    int IndexForIdLocked(ZoneId zone_id) const;
    ZoneId GenerateUniqueIdLocked();
    ZoneSnapshot MakeSnapshotLocked(const ZoneRecord &record,
                                    int64_t now_us) const;
    bool AssignmentsUniqueLocked(ZoneId zone_id,
                                 const ProtocolAssignments &assignments) const;
    void MatchRequestedLocked(ZoneRecord *record);

    mutable std::mutex mutex_;
    std::array<ZoneRecord, kMaxDiscoveredZones> zones_{};
    ZoneIdGenerator generator_ = nullptr;
    void *generator_context_ = nullptr;
    ZoneId fallback_next_id_ = 1;
    FreshnessPolicy freshness_{};
    ControllerBinding controller_{};
    bool has_controller_ = false;
    std::size_t discovered_count_ = 0;
    std::size_t enabled_count_ = 0;
    uint32_t configuration_version_ = 0;
};

}  // namespace zone_core
