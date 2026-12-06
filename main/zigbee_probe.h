#pragma once

#include "esp_err.h"

enum class ZigbeeProbeState {
    kStarting,
    kRejoining,
    kFactoryNew,
    kSteering,
    kJoined,
    kFailed,
};

struct ZigbeeProbeSnapshot {
    ZigbeeProbeState state;
    uint8_t channel;
    uint16_t pan_id;
    uint16_t short_address;
};

esp_err_t ZigbeeProbe_Start();
esp_err_t ZigbeeProbe_RequestSteering();
ZigbeeProbeSnapshot ZigbeeProbe_GetSnapshot();

// This erases only Zigbee network state and reboots. A UI must put this behind
// an explicit confirmation gesture before calling it.
void ZigbeeProbe_FactoryReset();
