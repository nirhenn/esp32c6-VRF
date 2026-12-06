#include "ccm15/worker.h"

#include <algorithm>
#include <limits>

namespace ccm15 {
namespace {

constexpr int32_t kWorkerTransportError = -4101;
constexpr int32_t kWorkerStateError = -4102;
constexpr int64_t kReadDeadlineUs = 2LL * 1000 * 1000;

int64_t SaturatingDeadline(int64_t now_us)
{
    const int64_t maximum = std::numeric_limits<int64_t>::max();
    return now_us > maximum - kReadDeadlineUs ? maximum
                                               : now_us + kReadDeadlineUs;
}

class StepGuard {
public:
    explicit StepGuard(std::atomic_flag &flag) : flag_(flag) {}
    ~StepGuard() { flag_.clear(std::memory_order_release); }

private:
    std::atomic_flag &flag_;
};

}  // namespace

CcmWorker::CcmWorker(zone_core::ZoneRegistry &registry,
                     zone_core::HvacCommandQueue &commands,
                     Transport transport, DecodeRecordFn decoder,
                     void *decoder_context, CcmDialect dialect)
    : registry_(registry),
      commands_(commands),
      transport_(transport),
      decoder_(decoder),
      decoder_context_(decoder_context),
      dialect_(dialect)
{
}

bool CcmWorker::AwaitingReadback() const
{
    return awaiting_readback_.load(std::memory_order_acquire);
}

void CcmWorker::ClearInFlight()
{
    awaiting_readback_.store(false, std::memory_order_release);
    in_flight_ = zone_core::HvacCommand{};
}

WorkerResult CcmWorker::ReadAndApply(zone_core::ZoneId zone_id,
                                     int64_t now_us, bool is_readback)
{
    zone_core::ZoneSnapshot snapshot{};
    if (registry_.Snapshot(zone_id, now_us, &snapshot) !=
        zone_core::Status::kOk) {
        return WorkerResult::kStateError;
    }
    std::size_t response_size = 0;
    const int64_t bounded_deadline = SaturatingDeadline(now_us);
    const int64_t deadline =
        is_readback ? std::min(in_flight_.deadline_us, bounded_deadline)
                    : bounded_deadline;
    const TransportResult read = transport_.read_status(
        response_.data(), response_.size(), &response_size, deadline,
        transport_.context);
    if (read != TransportResult::kOk) {
        (void)registry_.RecordError(zone_id, kWorkerTransportError);
        return WorkerResult::kTransportError;
    }

    StatusDocument document{};
    if (ParseStatusForDialect(dialect_, response_.data(), response_size,
                              &document) !=
        StatusParseError::kOk) {
        (void)registry_.RecordError(zone_id, kWorkerStateError);
        return WorkerResult::kParseError;
    }
    const uint8_t slot = snapshot.configuration.ccm_index;
    const uint64_t slot_mask = uint64_t{1} << slot;
    if ((document.reported_mask & slot_mask) == 0 ||
        (document.occupied_mask & slot_mask) == 0) {
        (void)registry_.RecordError(zone_id, kWorkerStateError);
        return WorkerResult::kStateError;
    }
    zone_core::ConfirmedZoneState decoded{};
    if (!decoder_(slot, document.slots[slot], snapshot.confirmed, &decoded,
                  decoder_context_)) {
        (void)registry_.RecordError(zone_id, kWorkerStateError);
        return WorkerResult::kDecodeError;
    }
    const int64_t completion_now = transport_.now_us(transport_.context);
    if (completion_now < 0 ||
        registry_.ApplyConfirmedState(zone_id, decoded, completion_now) !=
        zone_core::Status::kOk) {
        return WorkerResult::kStateError;
    }

    if (!is_readback) {
        return WorkerResult::kPolled;
    }
    const zone_core::Status completion = commands_.CompleteDispatched(
        in_flight_.zone_id, in_flight_.sequence,
        completion_now >= in_flight_.deadline_us
            ? zone_core::CommandStatus::kTimedOut
            : zone_core::CommandStatus::kConfirmed,
        0, completion_now);
    if (completion_now >= in_flight_.deadline_us) {
        ClearInFlight();
        return completion == zone_core::Status::kOk
                   ? WorkerResult::kTimedOut
                   : WorkerResult::kStateError;
    }
    if (completion == zone_core::Status::kConflict) {
        return WorkerResult::kAwaitingReadback;
    }
    if (completion != zone_core::Status::kOk) {
        ClearInFlight();
        return WorkerResult::kStateError;
    }
    ClearInFlight();
    return WorkerResult::kConfirmed;
}

WorkerResult CcmWorker::PollOne(int64_t now_us)
{
    std::array<zone_core::ZoneSnapshot, zone_core::kMaxDiscoveredZones>
        snapshots{};
    const std::size_t count = registry_.SnapshotDiscovered(
        snapshots.data(), snapshots.size(), now_us);
    if (count == 0) {
        return WorkerResult::kIdle;
    }
    next_poll_index_ %= count;
    const zone_core::ZoneId zone_id =
        snapshots[next_poll_index_].configuration.id;
    next_poll_index_ = (next_poll_index_ + 1) % count;
    return ReadAndApply(zone_id, now_us, false);
}

WorkerResult CcmWorker::Step(int64_t now_us)
{
    if (now_us < 0 || transport_.read_status == nullptr ||
        transport_.write_control == nullptr || transport_.now_us == nullptr ||
        decoder_ == nullptr || dialect_ == CcmDialect::kUnknown) {
        return WorkerResult::kStateError;
    }
    if (stepping_.test_and_set(std::memory_order_acquire)) {
        return WorkerResult::kBusy;
    }
    StepGuard guard(stepping_);

    if (awaiting_readback_.load(std::memory_order_acquire)) {
        if (now_us >= in_flight_.deadline_us) {
            const zone_core::Status status = commands_.CompleteDispatched(
                in_flight_.zone_id, in_flight_.sequence,
                zone_core::CommandStatus::kTimedOut, 0, now_us);
            ClearInFlight();
            return status == zone_core::Status::kOk
                       ? WorkerResult::kTimedOut
                       : WorkerResult::kStateError;
        }
        return ReadAndApply(in_flight_.zone_id, now_us, true);
    }

    zone_core::HvacCommand command{};
    if (!commands_.DequeueNext(now_us, &command)) {
        return PollOne(now_us);
    }
    zone_core::ZoneSnapshot snapshot{};
    if (registry_.Snapshot(command.zone_id, now_us, &snapshot) !=
        zone_core::Status::kOk) {
        (void)commands_.CompleteDispatched(
            command.zone_id, command.sequence,
            zone_core::CommandStatus::kFailed, kWorkerStateError, now_us);
        return WorkerResult::kStateError;
    }
    ControlRequest request{};
    request.slot = snapshot.configuration.ccm_index;
    request.zone_id = command.zone_id;
    request.dispatch_sequence = command.sequence;
    request.fields = command.fields;
    request.values = command.values;
    const TransportResult write = transport_.write_control(
        request, command.deadline_us, transport_.context);
    const int64_t completion_now = transport_.now_us(transport_.context);
    if (completion_now < 0) {
        (void)commands_.CompleteDispatched(
            command.zone_id, command.sequence,
            zone_core::CommandStatus::kFailed, kWorkerStateError, now_us);
        return WorkerResult::kStateError;
    }
    if (completion_now >= command.deadline_us) {
        (void)commands_.CompleteDispatched(
            command.zone_id, command.sequence,
            zone_core::CommandStatus::kTimedOut, 0, completion_now);
        return WorkerResult::kTimedOut;
    }
    if (write != TransportResult::kOk &&
        write != TransportResult::kAmbiguous) {
        (void)commands_.CompleteDispatched(
            command.zone_id, command.sequence,
            zone_core::CommandStatus::kFailed, kWorkerTransportError, now_us);
        return WorkerResult::kTransportError;
    }
    in_flight_ = command;
    awaiting_readback_.store(true, std::memory_order_release);
    return WorkerResult::kWriteAccepted;
}

}  // namespace ccm15
