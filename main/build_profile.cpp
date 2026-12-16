#include "build_profile.h"

#include "sdkconfig.h"

#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
constexpr BuildProfile kBuildProfile = BuildProfile::kZigbeeMatter;
constexpr char kBuildProfileName[] = "zigbee-matter";
#elif CONFIG_APP_PROFILE_ZIGBEE_HAP
constexpr BuildProfile kBuildProfile = BuildProfile::kZigbeeHap;
constexpr char kBuildProfileName[] = "zigbee-hap";
#elif CONFIG_APP_PROFILE_ZIGBEE_PROBE
constexpr BuildProfile kBuildProfile = BuildProfile::kZigbeeProbe;
constexpr char kBuildProfileName[] = "zigbee-probe";
#else
#error "An application build profile must be selected"
#endif

#if CONFIG_APP_HVAC_BACKEND_CCM15 && CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
#error "CCM-15 and Electra Cloud cannot coexist in one firmware image"
#elif CONFIG_APP_HVAC_BACKEND_CCM15
constexpr HvacBackendProfile kHvacBackendProfile = HvacBackendProfile::kCcm15;
constexpr char kHvacBackendProfileName[] = "ccm15";
#elif CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
constexpr HvacBackendProfile kHvacBackendProfile =
    HvacBackendProfile::kElectraCloud;
constexpr char kHvacBackendProfileName[] = "electra-cloud";
#else
#error "An HVAC backend must be selected"
#endif

BuildProfile GetBuildProfile()
{
    return kBuildProfile;
}

const char *BuildProfileName()
{
    return kBuildProfileName;
}

HvacBackendProfile GetHvacBackendProfile()
{
    return kHvacBackendProfile;
}

const char *HvacBackendProfileName()
{
    return kHvacBackendProfileName;
}
