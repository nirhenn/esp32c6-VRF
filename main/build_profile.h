#pragma once

enum class BuildProfile {
    kZigbeeMatter,
    kZigbeeHap,
    kZigbeeProbe,
};

enum class HvacBackendProfile {
    kCcm15,
    kElectraCloud,
};

BuildProfile GetBuildProfile();
const char *BuildProfileName();
HvacBackendProfile GetHvacBackendProfile();
const char *HvacBackendProfileName();
