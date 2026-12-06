#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace zone_core {

constexpr std::size_t kMaxDiscoveredZones = 64;
constexpr std::size_t kMaxEnabledZones = 8;
constexpr std::size_t kZoneNameCapacity = 32;
constexpr std::size_t kRoomNameCapacity = 32;
constexpr std::size_t kControllerAddressCapacity = 64;
constexpr std::size_t kCommandResultCapacity = 32;
constexpr int16_t kMinimumTemperatureCentiC = -4000;
constexpr int16_t kMaximumTemperatureCentiC = 8500;
constexpr int16_t kMinimumSetpointCentiC = 1600;
constexpr int16_t kMaximumSetpointCentiC = 3000;
constexpr int16_t kMinimumDeadbandCentiC = 200;

using ZoneId = uint64_t;
using FieldMask = uint16_t;
using CapabilityMask = uint16_t;

constexpr ZoneId kInvalidZoneId = 0;

enum class Status : uint8_t {
    kOk = 0,
    kInvalidArgument,
    kNotFound,
    kAlreadyExists,
    kCapacityExceeded,
    kDisabled,
    kUnsupported,
    kConflict,
    kCorrupt,
    kUnknownVersion,
    kStorageError,
};

enum class HvacMode : uint8_t {
    kOff = 0,
    kAuto,
    kCool,
    kHeat,
    kFanOnly,
    kDry,
};

enum class FanMode : uint8_t {
    kOff = 0,
    kLow,
    kMedium,
    kHigh,
    kAuto,
};

enum class CommandOrigin : uint8_t {
    kUi = 0,
    kZigbee,
    kMatter,
    kHap,
    kInternal,
};

enum class CommandStatus : uint8_t {
    kNone = 0,
    kPending,
    kDispatched,
    kConfirmed,
    kRejected,
    kSuperseded,
    kTimedOut,
    kFailed,
};

enum Capability : CapabilityMask {
    kCapabilityPower = 1U << 0,
    kCapabilityMode = 1U << 1,
    kCapabilityFan = 1U << 2,
    kCapabilityCoolingSetpoint = 1U << 3,
    kCapabilityHeatingSetpoint = 1U << 4,
    kCapabilityLocalTemperature = 1U << 5,
};

enum CommandField : FieldMask {
    kFieldPower = 1U << 0,
    kFieldMode = 1U << 1,
    kFieldFan = 1U << 2,
    kFieldCoolingSetpoint = 1U << 3,
    kFieldHeatingSetpoint = 1U << 4,
};

constexpr FieldMask kAllCommandFields =
    kFieldPower | kFieldMode | kFieldFan | kFieldCoolingSetpoint |
    kFieldHeatingSetpoint;

struct ControllerBinding {
    uint64_t identity = 0;
    std::array<char, kControllerAddressCapacity> address{};
    uint16_t port = 0;
};

struct ProtocolAssignments {
    uint8_t zigbee_endpoint = 0;
    uint16_t matter_endpoint = 0;
    uint32_t hap_accessory_id = 0;
};

struct ZoneConfiguration {
    ZoneId id = kInvalidZoneId;
    uint8_t ccm_index = 0;
    bool enabled = false;
    bool favorite = false;
    CapabilityMask capabilities = 0;
    std::array<char, kZoneNameCapacity> name{};
    std::array<char, kRoomNameCapacity> room{};
    ProtocolAssignments assignments{};
};

struct HvacValues {
    bool power = false;
    HvacMode mode = HvacMode::kOff;
    FanMode fan = FanMode::kAuto;
    int16_t cooling_setpoint_centi_c = 2400;
    int16_t heating_setpoint_centi_c = 2000;
};

struct ConfirmedZoneState {
    bool initialized = false;
    bool online = false;
    bool missing = false;
    HvacValues values{};
    int16_t local_temperature_centi_c = 0;
    uint32_t version = 0;
    int64_t last_success_us = 0;
    int32_t last_error = 0;
};

struct RequestedZoneState {
    FieldMask fields = 0;
    uint64_t sequence = 0;
    CommandOrigin origin = CommandOrigin::kInternal;
    CommandStatus status = CommandStatus::kNone;
    int64_t deadline_us = 0;
    HvacValues values{};
    int32_t result_error = 0;
};

struct ZoneSnapshot {
    ZoneConfiguration configuration{};
    ConfirmedZoneState confirmed{};
    RequestedZoneState requested{};
    bool stale = false;
    uint32_t configuration_version = 0;
};

struct HvacCommand {
    ZoneId zone_id = kInvalidZoneId;
    uint64_t sequence = 0;
    CommandOrigin origin = CommandOrigin::kInternal;
    FieldMask fields = 0;
    int64_t deadline_us = 0;
    HvacValues values{};
};

struct CommandResult {
    ZoneId zone_id = kInvalidZoneId;
    uint64_t sequence = 0;
    FieldMask fields = 0;
    CommandStatus status = CommandStatus::kNone;
    int32_t error = 0;
};

struct FreshnessPolicy {
    int64_t stale_after_us = 90LL * 1000 * 1000;
    int64_t offline_after_us = 180LL * 1000 * 1000;
};

bool IsValidHvacMode(HvacMode mode);
bool IsValidFanMode(FanMode mode);
bool IsValidTemperature(int16_t centi_c);
bool IsValidSetpoint(int16_t centi_c);
bool IsValidDeadband(const HvacValues &values);
bool IsValidFieldMask(FieldMask fields);
CapabilityMask CapabilityForField(CommandField field);

static_assert(std::is_trivially_copyable<ZoneSnapshot>::value,
              "Zone snapshots must remain value-copyable");
static_assert(kMaxEnabledZones <= kMaxDiscoveredZones,
              "Enabled capacity cannot exceed discovered capacity");

}  // namespace zone_core
