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

BuildProfile GetBuildProfile()
{
    return kBuildProfile;
}

const char *BuildProfileName()
{
    return kBuildProfileName;
}
