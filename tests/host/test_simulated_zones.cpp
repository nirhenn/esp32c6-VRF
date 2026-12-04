#include <cassert>
#include <cstring>

#include "simulated_zones.h"

int main()
{
    SimulatedZoneStore &store = SimulatedZoneStore::Instance();
    assert(store.Count() == kPhase2ZoneCount);

    for (std::size_t index = 0; index < store.Count(); ++index) {
        SimulatedZone zone = {};
        assert(store.Snapshot(index, &zone));
        assert(zone.index == index);
        assert(zone.zigbee_endpoint == kPhase2FirstZigbeeEndpoint + index);
        assert(std::strncmp(zone.name.data(), "Zone ", 5) == 0);

        SimulatedZone by_endpoint = {};
        assert(store.SnapshotForEndpoint(zone.zigbee_endpoint, &by_endpoint));
        assert(by_endpoint.index == zone.index);
    }

    SimulatedZone ignored = {};
    assert(!store.Snapshot(kPhase2ZoneCount, &ignored));
    assert(!store.Snapshot(0, nullptr));
    assert(!store.SnapshotForEndpoint(kPhase2FirstZigbeeEndpoint - 1, &ignored));
    assert(!store.SnapshotForEndpoint(
        kPhase2FirstZigbeeEndpoint + kPhase2ZoneCount, &ignored));

    constexpr uint8_t endpoint = kPhase2FirstZigbeeEndpoint;
    assert(store.SetLocalTemperature(endpoint, -4000));
    assert(store.SetLocalTemperature(endpoint, 8500));
    assert(!store.SetLocalTemperature(endpoint, -4001));
    assert(!store.SetLocalTemperature(endpoint, 8501));

    assert(!store.SetCoolingSetpoint(endpoint, 1600));
    assert(store.SetHeatingSetpoint(endpoint, 1600));
    assert(store.SetCoolingSetpoint(endpoint, 1800));
    assert(store.SetCoolingSetpoint(endpoint, 3000));
    assert(!store.SetCoolingSetpoint(endpoint, 1599));
    assert(!store.SetCoolingSetpoint(endpoint, 3001));
    assert(store.SetHeatingSetpoint(endpoint, 2800));
    assert(!store.SetHeatingSetpoint(endpoint, 2801));
    assert(!store.SetHeatingSetpoint(endpoint, 1599));
    assert(!store.SetHeatingSetpoint(endpoint, 3001));

    assert(store.SetMode(endpoint, HvacMode::kOff));
    assert(store.SetMode(endpoint, HvacMode::kAuto));
    assert(store.SetMode(endpoint, HvacMode::kCool));
    assert(store.SetMode(endpoint, HvacMode::kHeat));
    assert(store.SetMode(endpoint, HvacMode::kFanOnly));
    assert(store.SetMode(endpoint, HvacMode::kDry));
    assert(!store.SetMode(endpoint, static_cast<HvacMode>(0xFF)));

    assert(store.SetFanMode(endpoint, FanMode::kOff));
    assert(store.SetFanMode(endpoint, FanMode::kLow));
    assert(store.SetFanMode(endpoint, FanMode::kMedium));
    assert(store.SetFanMode(endpoint, FanMode::kHigh));
    assert(store.SetFanMode(endpoint, FanMode::kAuto));
    assert(!store.SetFanMode(endpoint, static_cast<FanMode>(0xFF)));

    assert(!store.SetMode(0xFF, HvacMode::kOff));
    assert(!store.SetFanMode(0xFF, FanMode::kAuto));
    return 0;
}
