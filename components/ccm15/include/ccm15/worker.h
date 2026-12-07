#pragma once

#include <array>
#include <atomic>
#include <cstdint>

#include "ccm15/status_parser.h"
#include "ccm15/transport.h"
#include "zone_core/hvac_command_queue.h"
#include "zone_core/zone_registry.h"

namespace ccm15 {

using DecodeRecordFn = bool (*)(uint8_t slot, const StatusRecord &record,
                                const zone_core::ConfirmedZoneState &previous,
                                zone_core::ConfirmedZoneState *decoded,
                                void *context);

enum class WorkerResult : uint8_t {
    kIdle = 0,
    kPolled,
    kWriteAccepted,
    kAwaitingReadback,
    kConfirmed,
    kTimedOut,
    kTransportError,
    kParseError,
    kDecodeError,
    kStateError,
    kBusy,
};

class CcmWorker {
public:
    CcmWorker(zone_core::ZoneRegistry &registry,
              zone_core::HvacCommandQueue &commands, Transport transport,
              DecodeRecordFn decoder, void *decoder_context,
              CcmDialect dialect = CcmDialect::kLegacyElvcci);

    WorkerResult Step(int64_t now_us);
    bool AwaitingReadback() const;

private:
    WorkerResult ReadAndApply(zone_core::ZoneId zone_id, int64_t now_us,
                              bool is_readback);
    WorkerResult PollOne(int64_t now_us);
    void ClearInFlight();

    zone_core::ZoneRegistry &registry_;
    zone_core::HvacCommandQueue &commands_;
    Transport transport_{};
    DecodeRecordFn decoder_ = nullptr;
    void *decoder_context_ = nullptr;
    CcmDialect dialect_ = CcmDialect::kLegacyElvcci;
    std::atomic_flag stepping_ = ATOMIC_FLAG_INIT;
    std::atomic<bool> awaiting_readback_{false};
    zone_core::HvacCommand in_flight_{};
    std::size_t next_poll_index_ = 0;
    std::array<char, kMaxStatusResponseSize> response_{};
};

}  // namespace ccm15
