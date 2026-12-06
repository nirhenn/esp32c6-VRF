#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>

constexpr std::size_t kPhase2ZoneCount = 6;
constexpr uint8_t kPhase2FirstZigbeeEndpoint = 10;

enum class HvacMode : uint8_t {
    kOff = 0x00,
    kAuto = 0x01,
    kCool = 0x03,
    kHeat = 0x04,
    kFanOnly = 0x07,
    kDry = 0x08,
};

enum class FanMode : uint8_t {
    kOff = 0x00,
    kLow = 0x01,
    kMedium = 0x02,
    kHigh = 0x03,
    kAuto = 0x05,
};

struct SimulatedZone {
    uint8_t index;
    uint8_t zigbee_endpoint;
    std::array<char, 16> name;
    int16_t local_temperature_centi_c;
    int16_t cooling_setpoint_centi_c;
    int16_t heating_setpoint_centi_c;
    HvacMode mode;
    FanMode fan_mode;
};

class SimulatedZoneStore {
public:
    static SimulatedZoneStore &Instance();

    std::size_t Count() const;
    bool Snapshot(std::size_t index, SimulatedZone *zone) const;
    bool SnapshotForEndpoint(uint8_t endpoint, SimulatedZone *zone) const;
    bool SetLocalTemperature(uint8_t endpoint, int16_t centi_c);
    bool SetCoolingSetpoint(uint8_t endpoint, int16_t centi_c);
    bool SetHeatingSetpoint(uint8_t endpoint, int16_t centi_c);
    bool SetMode(uint8_t endpoint, HvacMode mode);
    bool SetFanMode(uint8_t endpoint, FanMode mode);

    static bool IsTemperatureValid(int16_t centi_c);
    static bool IsSetpointValid(int16_t centi_c);
    static bool IsModeValid(uint8_t mode);
    static bool IsFanModeValid(uint8_t mode);

private:
    SimulatedZoneStore();
    int IndexForEndpoint(uint8_t endpoint) const;

    mutable std::mutex mutex_;
    std::array<SimulatedZone, kPhase2ZoneCount> zones_;
};
