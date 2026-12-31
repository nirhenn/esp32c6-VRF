#include "electra_cloud/benchmark.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

namespace electra_cloud {
namespace {

uint32_t Percentile(std::array<uint32_t, kMaximumBenchmarkSamples> values,
                    std::size_t count, uint32_t numerator,
                    uint32_t denominator)
{
    if (count == 0) return 0;
    std::sort(values.begin(), values.begin() + count);
    const std::size_t rank =
        (static_cast<std::size_t>(numerator) * count + denominator - 1) /
        denominator;
    return values[rank == 0 ? 0 : rank - 1];
}

void AddTransport(TransportCounters *total, const TransportCounters &sample)
{
    total->request_count += sample.request_count;
    total->connection_count += sample.connection_count;
    total->reuse_count += sample.reuse_count;
    total->reconnect_count += sample.reconnect_count;
    total->transport_failure_count += sample.transport_failure_count;
    total->local_failure_count += sample.local_failure_count;
    total->response_rejection_count += sample.response_rejection_count;
}

}  // namespace

const char *CommandOutcomeName(CommandOutcome outcome)
{
    switch (outcome) {
        case CommandOutcome::kNotRun: return "not_run";
        case CommandOutcome::kPending: return "pending";
        case CommandOutcome::kConfirmed: return "confirmed";
        case CommandOutcome::kIndeterminate: return "indeterminate";
        case CommandOutcome::kError: return "error";
    }
    return "error";
}

BenchmarkSummary SummarizeBenchmark(const CommandTiming *samples,
                                    std::size_t sample_count)
{
    BenchmarkSummary summary{};
    if (samples == nullptr) return summary;
    const std::size_t bounded_count =
        std::min(sample_count, kMaximumBenchmarkSamples);
    summary.sample_count = bounded_count;
    if (bounded_count == 0) return summary;

    summary.minimum_heap = std::numeric_limits<uint32_t>::max();
    summary.minimum_largest_block = std::numeric_limits<uint32_t>::max();
    summary.minimum_worker_stack_high_water = std::numeric_limits<uint32_t>::max();
    std::array<uint32_t, kMaximumBenchmarkSamples> queue_values{};
    std::array<uint32_t, kMaximumBenchmarkSamples> ack_values{};
    std::array<uint32_t, kMaximumBenchmarkSamples> total_values{};
    std::size_t confirmed = 0;
    for (std::size_t index = 0; index < bounded_count; ++index) {
        const CommandTiming &sample = samples[index];
        summary.writes += sample.writes;
        summary.minimum_runner_stack_high_water = index == 0 ? sample.runner_stack_high_water :
            std::min(summary.minimum_runner_stack_high_water, sample.runner_stack_high_water);
        AddTransport(&summary.transport, sample.transport);
        if (sample.watchdog_enabled && !sample.watchdog_healthy) {
            ++summary.watchdog_unhealthy_count;
        }
        summary.minimum_heap = std::min(summary.minimum_heap,
                                        sample.minimum_heap);
        summary.minimum_largest_block = std::min(
            summary.minimum_largest_block, sample.largest_block);
        summary.minimum_worker_stack_high_water = std::min(
            summary.minimum_worker_stack_high_water, sample.worker_stack_high_water);
        if (sample.outcome == CommandOutcome::kConfirmed) {
            ++summary.confirmed_count;
            queue_values[confirmed] = sample.queue_ms;
            ack_values[confirmed] = sample.cloud_ack_ms;
            total_values[confirmed] = sample.total_ms;
            ++confirmed;
        } else if (sample.outcome == CommandOutcome::kIndeterminate) {
            ++summary.indeterminate_count;
        } else if (sample.outcome == CommandOutcome::kError) {
            ++summary.error_count;
        }
    }
    summary.median_queue_ms = Percentile(queue_values, confirmed, 50, 100);
    summary.median_cloud_ack_ms = Percentile(ack_values, confirmed, 50, 100);
    summary.median_total_ms = Percentile(total_values, confirmed, 50, 100);
    summary.p90_total_ms = Percentile(total_values, confirmed, 90, 100);
    summary.maximum_total_ms = Percentile(total_values, confirmed, 100, 100);
    return summary;
}

RunClaimResult ClaimBenchmarkRun(RunIdStore *store, int32_t configured_id)
{
    if (store == nullptr || configured_id <= 0) {
        return RunClaimResult::kInvalidConfiguredId;
    }
    int32_t stored_id = 0;
    const RunIdReadResult read = store->Read(&stored_id);
    if (read == RunIdReadResult::kCorrupt || read == RunIdReadResult::kError) {
        return RunClaimResult::kReadFailed;
    }
    if (read == RunIdReadResult::kValue && stored_id >= configured_id) {
        return RunClaimResult::kAlreadyConsumed;
    }
    if (!store->Write(configured_id)) return RunClaimResult::kWriteFailed;
    if (!store->Commit()) return RunClaimResult::kCommitFailed;
    return RunClaimResult::kClaimed;
}

TargetSelectionResult SelectUniqueBenchmarkTarget(
    const BenchmarkTargetCandidate *candidates, std::size_t candidate_count,
    const char *exact_name, std::size_t *selected_index)
{
    if (candidates == nullptr || exact_name == nullptr || exact_name[0] == '\0' ||
        selected_index == nullptr) {
        return TargetSelectionResult::kMissing;
    }
    bool found = false;
    bool ready = false;
    std::size_t match = 0;
    for (std::size_t index = 0; index < candidate_count; ++index) {
        const BenchmarkTargetCandidate &candidate = candidates[index];
        if (!candidate.selected || candidate.name == nullptr ||
            std::strcmp(candidate.name, exact_name) != 0) {
            continue;
        }
        if (found) return TargetSelectionResult::kDuplicate;
        found = true;
        match = index;
        ready = candidate.telemetry_valid && candidate.online &&
                candidate.telemetry_fresh && !candidate.updating;
    }
    if (!found) return TargetSelectionResult::kMissing;
    if (!ready) return TargetSelectionResult::kNotReady;
    *selected_index = match;
    return TargetSelectionResult::kReady;
}

bool BuildBenchmarkMatrixCommand(std::size_t index, uint8_t initial_fan,
                                 int16_t initial_setpoint,
                                 BenchmarkCommand *command)
{
    if (command == nullptr || initial_fan < 1 || initial_fan > 4 ||
        initial_setpoint < 1600 || initial_setpoint > 3000 ||
        initial_setpoint % 100 != 0) {
        return false;
    }
    const uint8_t alternate_fan = initial_fan == 1 ? 2 : 1;
    const int16_t alternate_setpoint = initial_setpoint <= 2900
        ? static_cast<int16_t>(initial_setpoint + 100)
        : static_cast<int16_t>(initial_setpoint - 100);
    const bool fan_command = index % 4 < 2;
    const bool alternate = index % 2 == 0;
    command->kind = fan_command ? BenchmarkCommandKind::kSetFan
                                : BenchmarkCommandKind::kSetpoint;
    command->value = fan_command
        ? (alternate ? alternate_fan : initial_fan)
        : (alternate ? alternate_setpoint : initial_setpoint);
    return true;
}

bool BenchmarkSafetyLedger::CanSendMatrixCommand() const
{
    return !stopped_ && !final_power_off_taken_;
}

void BenchmarkSafetyLedger::RecordMatrixOutcome(CommandOutcome outcome)
{
    if (!CanSendMatrixCommand()) return;
    ++matrix_command_count_;
    if (outcome != CommandOutcome::kConfirmed) stopped_ = true;
}

bool BenchmarkSafetyLedger::TakeFinalPowerOff()
{
    if (!initially_powered_ || final_power_off_taken_) return false;
    final_power_off_taken_ = true;
    stopped_ = true;
    return true;
}

bool BenchmarkWritesMayBegin(TargetSelectionResult target_result,
                             bool allocation_succeeded,
                             RunClaimResult claim_result)
{
    return target_result == TargetSelectionResult::kReady &&
           allocation_succeeded && claim_result == RunClaimResult::kClaimed;
}

}  // namespace electra_cloud
