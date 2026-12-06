#include "zone_core/zone_types.h"

namespace zone_core {

bool IsValidHvacMode(HvacMode mode)
{
    switch (mode) {
        case HvacMode::kOff:
        case HvacMode::kAuto:
        case HvacMode::kCool:
        case HvacMode::kHeat:
        case HvacMode::kFanOnly:
        case HvacMode::kDry:
            return true;
    }
    return false;
}

bool IsValidFanMode(FanMode mode)
{
    switch (mode) {
        case FanMode::kOff:
        case FanMode::kLow:
        case FanMode::kMedium:
        case FanMode::kHigh:
        case FanMode::kAuto:
            return true;
    }
    return false;
}

bool IsValidTemperature(int16_t centi_c)
{
    return centi_c >= kMinimumTemperatureCentiC &&
           centi_c <= kMaximumTemperatureCentiC;
}

bool IsValidSetpoint(int16_t centi_c)
{
    return centi_c >= kMinimumSetpointCentiC &&
           centi_c <= kMaximumSetpointCentiC;
}

bool IsValidDeadband(const HvacValues &values)
{
    return values.cooling_setpoint_centi_c >=
           values.heating_setpoint_centi_c + kMinimumDeadbandCentiC;
}

bool IsValidFieldMask(FieldMask fields)
{
    return fields != 0 && (fields & ~kAllCommandFields) == 0;
}

CapabilityMask CapabilityForField(CommandField field)
{
    switch (field) {
        case kFieldPower:
            return kCapabilityPower;
        case kFieldMode:
            return kCapabilityMode;
        case kFieldFan:
            return kCapabilityFan;
        case kFieldCoolingSetpoint:
            return kCapabilityCoolingSetpoint;
        case kFieldHeatingSetpoint:
            return kCapabilityHeatingSetpoint;
    }
    return 0;
}

}  // namespace zone_core
