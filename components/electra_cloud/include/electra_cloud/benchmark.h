#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "electra_cloud/transport_diagnostics.h"

namespace electra_cloud {

constexpr std::size_t kMaximumCommandReadbacks = 4;
constexpr std::size_t kMaximumBenchmarkSamples = 32;

enum class CommandOutcome : uint8_t {
    kNotRun,
    kPending,
    kConfirmed,
    kIndeterminate,
    kError,
};

// Contains timings and resource counters only. It deliberately has no zone,
// account, device, credential, payload, or network identity fields.
struct CommandTiming {
    uint32_t sequence = 0;
    CommandOutcome outcome = CommandOutcome::kNotRun;
    uint64_t action_enqueued_us = 0;
    uint64_t worker_dequeued_us = 0;
    uint64_t command_started_us = 0;
    uint64_t cloud_acknowledged_us = 0;
    uint64_t completed_us = 0;
    uint32_t queue_ms = 0;
    uint32_t validate_ms = 0;
    uint32_t cloud_ack_ms = 0;
    HttpRequestTiming validation_http{};
    HttpRequestTiming command_http{};
    uint8_t readback_count = 0;
    std::array<HttpRequestTiming, kMaximumCommandReadbacks> readback_http{};
    std::array<uint32_t, kMaximumCommandReadbacks> readback_elapsed_ms{};
    uint32_t total_ms = 0;
    uint32_t free_heap = 0;
    uint32_t minimum_heap = 0;
    uint32_t largest_block = 0;
    uint32_t worker_stack_high_water = 0;
    uint32_t runner_stack_high_water = 0;
    uint32_t writes = 0;
    TransportCounters transport{};
    int32_t reset_reason = 0;
    bool watchdog_enabled = false;
    bool watchdog_healthy = false;
};

struct BenchmarkSummary {
    std::size_t sample_count = 0;
    std::size_t confirmed_count = 0;
    std::size_t indeterminate_count = 0;
    std::size_t error_count = 0;
    TransportCounters transport{};
    uint32_t watchdog_unhealthy_count = 0;
    uint32_t median_queue_ms = 0;
    uint32_t median_cloud_ack_ms = 0;
    uint32_t median_total_ms = 0;
    uint32_t p90_total_ms = 0;
    uint32_t maximum_total_ms = 0;
    uint32_t minimum_heap = 0;
    uint32_t minimum_largest_block = 0;
    uint32_t writes = 0;
    uint32_t minimum_runner_stack_high_water = 0;
    uint32_t minimum_worker_stack_high_water = 0;
};

const char *CommandOutcomeName(CommandOutcome outcome);

// Summaries are bounded to the first 32 samples and allocate no heap. Latency
// percentiles include confirmed commands only; outcome and request counts
// include every supplied sample.
BenchmarkSummary SummarizeBenchmark(const CommandTiming *samples,
                                    std::size_t sample_count);

enum class RunIdReadResult : uint8_t {
    kValue,
    kMissing,
    kCorrupt,
    kError,
};

class RunIdStore {
public:
    virtual ~RunIdStore() = default;
    virtual RunIdReadResult Read(int32_t *value) = 0;
    virtual bool Write(int32_t value) = 0;
    virtual bool Commit() = 0;
};

enum class RunClaimResult : uint8_t {
    kClaimed,
    kAlreadyConsumed,
    kInvalidConfiguredId,
    kReadFailed,
    kWriteFailed,
    kCommitFailed,
};

// Run IDs are monotonic safety epochs. Equal and newer stored IDs consume an
// older image's configured run, preventing rollback from replaying HVAC writes.
RunClaimResult ClaimBenchmarkRun(RunIdStore *store, int32_t configured_id);

struct BenchmarkTargetCandidate {
    const char *name = nullptr;
    bool selected = false;
    bool telemetry_valid = false;
    bool online = false;
    bool telemetry_fresh = false;
    bool updating = false;
};

enum class TargetSelectionResult : uint8_t {
    kReady,
    kMissing,
    kDuplicate,
    kNotReady,
};

TargetSelectionResult SelectUniqueBenchmarkTarget(
    const BenchmarkTargetCandidate *candidates, std::size_t candidate_count,
    const char *exact_name, std::size_t *selected_index);

enum class BenchmarkCommandKind : uint8_t {
    kSetFan,
    kSetpoint,
};

struct BenchmarkCommand {
    BenchmarkCommandKind kind = BenchmarkCommandKind::kSetFan;
    int32_t value = 0;
};

bool BuildBenchmarkMatrixCommand(std::size_t index, uint8_t initial_fan,
                                 int16_t initial_setpoint,
                                 BenchmarkCommand *command);

class BenchmarkSafetyLedger {
public:
    explicit BenchmarkSafetyLedger(bool initially_powered)
        : initially_powered_(initially_powered) {}

    bool CanSendMatrixCommand() const;
    void RecordMatrixOutcome(CommandOutcome outcome);
    bool TakeFinalPowerOff();
    std::size_t matrix_command_count() const { return matrix_command_count_; }

private:
    bool initially_powered_ = false;
    bool stopped_ = false;
    bool final_power_off_taken_ = false;
    std::size_t matrix_command_count_ = 0;
};

// Centralizes the fail-closed gate checked before the first physical write.
bool BenchmarkWritesMayBegin(TargetSelectionResult target_result,
                             bool allocation_succeeded,
                             RunClaimResult claim_result);

}  // namespace electra_cloud
