#pragma once

#include <array>
#include <cstdint>

#include "esp_err.h"

enum class MatterProbeState {
    kStarting,
    kCommissionable,
    kPairing,
    kOperational,
    kFailed,
};

struct MatterProbeSnapshot {
    MatterProbeState state;
    uint8_t fabric_count;
    uint16_t aggregator_endpoint;
    std::array<uint16_t, 6> zone_endpoints;
};

esp_err_t MatterProbe_Start();
MatterProbeSnapshot MatterProbe_GetSnapshot();
esp_err_t MatterProbe_FactoryReset();
