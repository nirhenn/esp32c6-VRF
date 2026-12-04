#pragma once

enum class BuildProfile {
    kZigbeeMatter,
    kZigbeeHap,
    kZigbeeProbe,
};

BuildProfile GetBuildProfile();
const char *BuildProfileName();
