#pragma once

#include <cstddef>
#include <cstdint>

struct SystemTelemetrySnapshot {
    size_t free_heap_bytes;
    size_t minimum_free_heap_bytes;
    size_t largest_internal_block_bytes;
    uint32_t telemetry_stack_high_water_bytes;
    uint32_t uptime_seconds;
    int reset_reason;
    bool task_watchdog_enabled;
    bool task_watchdog_healthy;
};

using SystemTelemetryCallback = void (*)(const SystemTelemetrySnapshot &);

void SystemTelemetry_Start(SystemTelemetryCallback callback);
SystemTelemetrySnapshot SystemTelemetry_GetLatest();
