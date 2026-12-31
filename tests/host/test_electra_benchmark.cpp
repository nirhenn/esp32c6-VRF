#include <cassert>
#include <cstdint>
#include <iostream>
#include <string>

#include "electra_cloud/benchmark.h"

using namespace electra_cloud;

namespace {

CommandTiming Sample(uint32_t total_ms, CommandOutcome outcome,
                     uint32_t queue_ms, uint32_t ack_ms, uint32_t heap,
                     uint32_t stack)
{
    CommandTiming sample{};
    sample.outcome = outcome;
    sample.total_ms = total_ms;
    sample.queue_ms = queue_ms;
    sample.cloud_ack_ms = ack_ms;
    sample.transport.request_count = 2;
    sample.minimum_heap = heap;
    sample.largest_block = heap / 2;
    sample.writes = 1;
    sample.runner_stack_high_water = stack + 1;
    sample.worker_stack_high_water = stack;
    sample.watchdog_enabled = true;
    sample.watchdog_healthy = true;
    return sample;
}

class FakeStore final : public RunIdStore {
public:
    RunIdReadResult read_result = RunIdReadResult::kMissing;
    int32_t stored = 0;
    bool write_ok = true;
    bool commit_ok = true;
    int writes = 0;
    int commits = 0;

    RunIdReadResult Read(int32_t *value) override
    {
        *value = stored;
        return read_result;
    }
    bool Write(int32_t value) override
    {
        ++writes;
        stored = value;
        return write_ok;
    }
    bool Commit() override
    {
        ++commits;
        return commit_ok;
    }
};

void TestSummary()
{
    assert(SummarizeBenchmark(nullptr, 4).sample_count == 0);
    CommandTiming unused{};
    assert(SummarizeBenchmark(&unused, 0).minimum_heap == 0);
    CommandTiming samples[10]{};
    for (uint32_t index = 0; index < 9; ++index) {
        samples[index] = Sample((index + 1) * 1000,
                                CommandOutcome::kConfirmed,
                                (index + 1) * 10, 1000 + index,
                                60000 - index, 300 - index);
    }
    samples[9] = Sample(99999, CommandOutcome::kIndeterminate, 999, 9999,
                        50000, 100);
    samples[0].transport.reuse_count = 3;
    samples[1].transport.reconnect_count = 1;
    samples[2].watchdog_healthy = false;
    const BenchmarkSummary summary = SummarizeBenchmark(samples, 10);
    assert(summary.confirmed_count == 9);
    assert(summary.indeterminate_count == 1);
    assert(summary.error_count == 0);
    assert(summary.median_total_ms == 5000);
    assert(summary.p90_total_ms == 9000);
    assert(summary.maximum_total_ms == 9000);
    assert(summary.median_queue_ms == 50);
    assert(summary.median_cloud_ack_ms == 1004);
    assert(summary.minimum_heap == 50000);
    assert(summary.minimum_largest_block == 25000);
    assert(summary.minimum_runner_stack_high_water == 101);
    assert(summary.writes == summary.sample_count);
    assert(summary.minimum_worker_stack_high_water == 100);
    assert(summary.transport.request_count == 20);
    assert(summary.transport.reuse_count == 3);
    assert(summary.transport.reconnect_count == 1);
    assert(summary.watchdog_unhealthy_count == 1);

    CommandTiming bounded[40]{};
    for (CommandTiming &sample : bounded) {
        sample = Sample(1, CommandOutcome::kError, 0, 0, 1, 1);
    }
    const BenchmarkSummary bounded_summary = SummarizeBenchmark(bounded, 40);
    assert(bounded_summary.sample_count == 32);
    assert(bounded_summary.error_count == 32);
}

void TestRunGuard()
{
    FakeStore store;
    store.read_result = RunIdReadResult::kValue;
    store.stored = 8;
    assert(ClaimBenchmarkRun(&store, 8) == RunClaimResult::kAlreadyConsumed);
    assert(ClaimBenchmarkRun(&store, 7) == RunClaimResult::kAlreadyConsumed);
    assert(store.writes == 0);

    store.stored = 6;
    assert(ClaimBenchmarkRun(&store, 9) == RunClaimResult::kClaimed);
    assert(store.stored == 9 && store.writes == 1 && store.commits == 1);

    store.read_result = RunIdReadResult::kCorrupt;
    assert(ClaimBenchmarkRun(&store, 10) == RunClaimResult::kReadFailed);
    store.read_result = RunIdReadResult::kMissing;
    store.commit_ok = false;
    assert(ClaimBenchmarkRun(&store, 10) == RunClaimResult::kCommitFailed);
    assert(ClaimBenchmarkRun(nullptr, 10) ==
           RunClaimResult::kInvalidConfiguredId);
    assert(ClaimBenchmarkRun(&store, 0) ==
           RunClaimResult::kInvalidConfiguredId);
}

void TestTargetPreflight()
{
    const BenchmarkTargetCandidate candidates[]{
        {"bedroom", true, true, true, true, false},
        {"office", true, true, true, true, false},
    };
    std::size_t index = 99;
    assert(SelectUniqueBenchmarkTarget(candidates, 2, "office", &index) ==
           TargetSelectionResult::kReady);
    assert(index == 1);
    assert(SelectUniqueBenchmarkTarget(candidates, 2, "missing", &index) ==
           TargetSelectionResult::kMissing);
    const BenchmarkTargetCandidate duplicate[]{
        {"office", true, true, true, true, false},
        {"office", true, true, true, true, false},
    };
    assert(SelectUniqueBenchmarkTarget(duplicate, 2, "office", &index) ==
           TargetSelectionResult::kDuplicate);
    const BenchmarkTargetCandidate stale[]{
        {"office", true, true, true, false, false},
    };
    assert(SelectUniqueBenchmarkTarget(stale, 1, "office", &index) ==
           TargetSelectionResult::kNotReady);
    const BenchmarkTargetCandidate offline[]{
        {"office", true, true, false, true, false},
    };
    assert(SelectUniqueBenchmarkTarget(offline, 1, "office", &index) ==
           TargetSelectionResult::kNotReady);
    const BenchmarkTargetCandidate invalid[]{
        {"office", true, false, true, true, false},
    };
    assert(SelectUniqueBenchmarkTarget(invalid, 1, "office", &index) ==
           TargetSelectionResult::kNotReady);
}

void TestMatrixAndSafety()
{
    BenchmarkCommand command{};
    assert(BuildBenchmarkMatrixCommand(0, 1, 2200, &command));
    assert(command.kind == BenchmarkCommandKind::kSetFan && command.value == 2);
    assert(BuildBenchmarkMatrixCommand(1, 1, 2200, &command));
    assert(command.kind == BenchmarkCommandKind::kSetFan && command.value == 1);
    assert(BuildBenchmarkMatrixCommand(2, 1, 2200, &command));
    assert(command.kind == BenchmarkCommandKind::kSetpoint &&
           command.value == 2300);
    assert(BuildBenchmarkMatrixCommand(3, 1, 2200, &command));
    assert(command.value == 2200);
    assert(!BuildBenchmarkMatrixCommand(0, 0, 2200, &command));

    BenchmarkSafetyLedger initially_off(false);
    assert(initially_off.CanSendMatrixCommand());
    initially_off.RecordMatrixOutcome(CommandOutcome::kIndeterminate);
    assert(!initially_off.CanSendMatrixCommand());
    assert(!initially_off.TakeFinalPowerOff());
    assert(initially_off.matrix_command_count() == 1);

    BenchmarkSafetyLedger initially_on(true);
    initially_on.RecordMatrixOutcome(CommandOutcome::kError);
    assert(!initially_on.CanSendMatrixCommand());
    assert(initially_on.TakeFinalPowerOff());
    assert(!initially_on.TakeFinalPowerOff());

    assert(!BenchmarkWritesMayBegin(TargetSelectionResult::kMissing, true,
                                    RunClaimResult::kClaimed));
    assert(!BenchmarkWritesMayBegin(TargetSelectionResult::kReady, false,
                                    RunClaimResult::kClaimed));
    assert(!BenchmarkWritesMayBegin(TargetSelectionResult::kReady, true,
                                    RunClaimResult::kCommitFailed));
    assert(BenchmarkWritesMayBegin(TargetSelectionResult::kReady, true,
                                   RunClaimResult::kClaimed));
}

}  // namespace

int main()
{
    TestSummary();
    TestRunGuard();
    TestTargetPreflight();
    TestMatrixAndSafety();
    assert(std::string(CommandOutcomeName(CommandOutcome::kConfirmed)) ==
           "confirmed");
    std::cout << "electra benchmark tests passed\n";
    return 0;
}
