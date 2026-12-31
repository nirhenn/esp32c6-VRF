#pragma once

#include <cstdint>

namespace electra_cloud {

// Sanitized timing for one HTTPS request. All values are monotonic durations;
// this structure deliberately contains no URL, payload, account, device,
// credential, or network identity fields.
struct HttpRequestTiming {
    bool attempted = false;
    bool connection_opened = false;
    bool connection_reused = false;
    bool local_failed = false;
    bool transport_failed = false;
    bool response_rejected = false;
    uint32_t clock_ms = 0;
    uint32_t client_init_ms = 0;
    uint32_t open_ms = 0;
    uint32_t write_ms = 0;
    uint32_t headers_ms = 0;
    uint32_t read_ms = 0;
    uint32_t total_ms = 0;
};

// Aggregate transport diagnostics contain counts only. They are intentionally
// safe to copy into later benchmark summaries without exposing request data.
struct TransportCounters {
    uint32_t request_count = 0;
    uint32_t connection_count = 0;
    uint32_t reuse_count = 0;
    uint32_t reconnect_count = 0;
    uint32_t transport_failure_count = 0;
    uint32_t local_failure_count = 0;
    uint32_t response_rejection_count = 0;
};

}  // namespace electra_cloud
