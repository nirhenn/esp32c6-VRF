#include "simulated_zones.h"

#include <cstdio>

namespace {

constexpr int16_t kMinimumTemperature = -4000;
constexpr int16_t kMaximumTemperature = 8500;
constexpr int16_t kMinimumSetpoint = 1600;
constexpr int16_t kMaximumSetpoint = 3000;
constexpr int16_t kMinimumDeadband = 200;

}  // namespace

SimulatedZoneStore &SimulatedZoneStore::Instance()
{
    static SimulatedZoneStore store;
    return store;
}

SimulatedZoneStore::SimulatedZoneStore()
{
    for (std::size_t index = 0; index < zones_.size(); ++index) {
        SimulatedZone &zone = zones_[index];
        zone.index = static_cast<uint8_t>(index);
        zone.zigbee_endpoint = static_cast<uint8_t>(kPhase2FirstZigbeeEndpoint + index);
        std::snprintf(zone.name.data(), zone.name.size(), "Zone %u",
                      static_cast<unsigned>(index + 1));
        zone.local_temperature_centi_c = static_cast<int16_t>(2200 + index * 25);
        zone.cooling_setpoint_centi_c = 2400;
        zone.heating_setpoint_centi_c = 2000;
        zone.mode = HvacMode::kOff;
        zone.fan_mode = FanMode::kAuto;
    }
}

std::size_t SimulatedZoneStore::Count() const
{
    return zones_.size();
}

int SimulatedZoneStore::IndexForEndpoint(uint8_t endpoint) const
{
    if (endpoint < kPhase2FirstZigbeeEndpoint ||
        endpoint >= kPhase2FirstZigbeeEndpoint + zones_.size()) {
        return -1;
    }
    return endpoint - kPhase2FirstZigbeeEndpoint;
}

bool SimulatedZoneStore::Snapshot(std::size_t index, SimulatedZone *zone) const
{
    if (zone == nullptr || index >= zones_.size()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    *zone = zones_[index];
    return true;
}

bool SimulatedZoneStore::SnapshotForEndpoint(uint8_t endpoint,
                                              SimulatedZone *zone) const
{
    const int index = IndexForEndpoint(endpoint);
    return index >= 0 && Snapshot(static_cast<std::size_t>(index), zone);
}

bool SimulatedZoneStore::SetLocalTemperature(uint8_t endpoint, int16_t centi_c)
{
    const int index = IndexForEndpoint(endpoint);
    if (index < 0 || !IsTemperatureValid(centi_c)) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    zones_[index].local_temperature_centi_c = centi_c;
    return true;
}

bool SimulatedZoneStore::SetCoolingSetpoint(uint8_t endpoint, int16_t centi_c)
{
    const int index = IndexForEndpoint(endpoint);
    if (index < 0 || !IsSetpointValid(centi_c)) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (centi_c < zones_[index].heating_setpoint_centi_c + kMinimumDeadband) {
        return false;
    }
    zones_[index].cooling_setpoint_centi_c = centi_c;
    return true;
}

bool SimulatedZoneStore::SetHeatingSetpoint(uint8_t endpoint, int16_t centi_c)
{
    const int index = IndexForEndpoint(endpoint);
    if (index < 0 || !IsSetpointValid(centi_c)) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (centi_c > zones_[index].cooling_setpoint_centi_c - kMinimumDeadband) {
        return false;
    }
    zones_[index].heating_setpoint_centi_c = centi_c;
    return true;
}

bool SimulatedZoneStore::SetMode(uint8_t endpoint, HvacMode mode)
{
    const int index = IndexForEndpoint(endpoint);
    if (index < 0 || !IsModeValid(static_cast<uint8_t>(mode))) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    zones_[index].mode = mode;
    return true;
}

bool SimulatedZoneStore::SetFanMode(uint8_t endpoint, FanMode mode)
{
    const int index = IndexForEndpoint(endpoint);
    if (index < 0 || !IsFanModeValid(static_cast<uint8_t>(mode))) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    zones_[index].fan_mode = mode;
    return true;
}

bool SimulatedZoneStore::IsTemperatureValid(int16_t centi_c)
{
    return centi_c >= kMinimumTemperature && centi_c <= kMaximumTemperature;
}

bool SimulatedZoneStore::IsSetpointValid(int16_t centi_c)
{
    return centi_c >= kMinimumSetpoint && centi_c <= kMaximumSetpoint;
}

bool SimulatedZoneStore::IsModeValid(uint8_t mode)
{
    return mode == static_cast<uint8_t>(HvacMode::kOff) ||
           mode == static_cast<uint8_t>(HvacMode::kAuto) ||
           mode == static_cast<uint8_t>(HvacMode::kCool) ||
           mode == static_cast<uint8_t>(HvacMode::kHeat) ||
           mode == static_cast<uint8_t>(HvacMode::kFanOnly) ||
           mode == static_cast<uint8_t>(HvacMode::kDry);
}

bool SimulatedZoneStore::IsFanModeValid(uint8_t mode)
{
    return mode == static_cast<uint8_t>(FanMode::kOff) ||
           mode == static_cast<uint8_t>(FanMode::kLow) ||
           mode == static_cast<uint8_t>(FanMode::kMedium) ||
           mode == static_cast<uint8_t>(FanMode::kHigh) ||
           mode == static_cast<uint8_t>(FanMode::kAuto);
}
