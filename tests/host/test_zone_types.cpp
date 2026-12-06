#include <cassert>
#include <type_traits>

#include "zone_core/zone_types.h"

using namespace zone_core;

int main()
{
    static_assert(kMaxDiscoveredZones == 64);
    static_assert(kMaxEnabledZones == 8);
    static_assert(std::is_trivially_copyable<ZoneSnapshot>::value);

    assert(IsValidTemperature(kMinimumTemperatureCentiC));
    assert(IsValidTemperature(kMaximumTemperatureCentiC));
    assert(!IsValidTemperature(kMinimumTemperatureCentiC - 1));
    assert(!IsValidTemperature(kMaximumTemperatureCentiC + 1));
    assert(IsValidSetpoint(kMinimumSetpointCentiC));
    assert(IsValidSetpoint(kMaximumSetpointCentiC));
    assert(!IsValidSetpoint(kMinimumSetpointCentiC - 1));
    assert(!IsValidSetpoint(kMaximumSetpointCentiC + 1));

    HvacValues values{};
    values.heating_setpoint_centi_c = 2000;
    values.cooling_setpoint_centi_c = 2200;
    assert(IsValidDeadband(values));
    values.cooling_setpoint_centi_c = 2199;
    assert(!IsValidDeadband(values));

    assert(IsValidFieldMask(kFieldPower));
    assert(IsValidFieldMask(kAllCommandFields));
    assert(!IsValidFieldMask(0));
    assert(!IsValidFieldMask(1U << 15));
    assert(CapabilityForField(kFieldMode) == kCapabilityMode);
    return 0;
}
