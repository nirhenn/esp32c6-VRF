#pragma once

#include <cstddef>
#include <cstdint>

#include "zone_core/zone_types.h"

namespace ccm15 {

enum class TransportResult : uint8_t {
    kOk = 0,
    kTimeout,
    kDisconnected,
    kProtocolError,
    kAmbiguous,
};

struct ControlRequest {
    uint8_t slot = 0;
    zone_core::ZoneId zone_id = zone_core::kInvalidZoneId;
    uint64_t dispatch_sequence = 0;
    zone_core::FieldMask fields = 0;
    zone_core::HvacValues values{};
};

using ReadStatusFn = TransportResult (*)(char *buffer, std::size_t capacity,
                                         std::size_t *size,
                                         int64_t deadline_us, void *context);
using WriteControlFn = TransportResult (*)(const ControlRequest &request,
                                           int64_t deadline_us,
                                           void *context);
using NowUsFn = int64_t (*)(void *context);

struct Transport {
    ReadStatusFn read_status = nullptr;
    WriteControlFn write_control = nullptr;
    NowUsFn now_us = nullptr;
    void *context = nullptr;
};

}  // namespace ccm15
