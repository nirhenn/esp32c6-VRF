#include "ui_core/setup_flow.h"

#include <cstddef>
#include <cstdint>

namespace ui_core {
namespace {

bool IsKnownProfile(UiProfile profile)
{
    return profile >= UiProfile::kZigbeeMatter && profile <= UiProfile::kZigbeeProbe;
}

bool IsKnownStep(SetupStep step)
{
    return step >= SetupStep::kWelcome && step <= SetupStep::kComplete;
}

uint32_t Checksum(const SetupProgress &progress)
{
    uint32_t hash = 2166136261U;
    const uint32_t values[] = {
        progress.magic,
        progress.version,
        static_cast<uint8_t>(progress.profile),
        static_cast<uint8_t>(progress.step),
        progress.complete ? 1U : 0U,
        progress.deferred ? 1U : 0U,
    };
    for (uint32_t value : values) {
        for (std::size_t byte = 0; byte < sizeof(value); ++byte) {
            hash ^= (value >> (byte * 8U)) & 0xffU;
            hash *= 16777619U;
        }
    }
    return hash;
}

}  // namespace

SetupProgress NewSetupProgress(UiProfile profile)
{
    SetupProgress progress{};
    progress.profile = profile;
    SealSetupProgress(&progress);
    return progress;
}

void SealSetupProgress(SetupProgress *progress)
{
    if (progress == nullptr) return;
    progress->magic = kSetupProgressMagic;
    progress->version = kSetupProgressVersion;
    progress->reserved[0] = 0;
    progress->reserved[1] = 0;
    progress->reserved[2] = 0;
    progress->checksum = Checksum(*progress);
}

bool ValidateSetupProgress(const SetupProgress &progress, UiProfile active_profile)
{
    return progress.magic == kSetupProgressMagic &&
           progress.version == kSetupProgressVersion &&
           IsKnownProfile(progress.profile) && progress.profile == active_profile &&
           IsKnownStep(progress.step) &&
           progress.complete <= 1 && progress.deferred <= 1 &&
           progress.reserved[0] == 0 && progress.reserved[1] == 0 &&
           progress.reserved[2] == 0 &&
           static_cast<bool>(progress.complete) ==
               (progress.step == SetupStep::kComplete) &&
           progress.checksum == Checksum(progress);
}

bool NormalizeSetupProgress(SetupProgress *progress, UiProfile active_profile)
{
    if (progress == nullptr) return false;
    if (ValidateSetupProgress(*progress, active_profile)) return true;
    *progress = NewSetupProgress(active_profile);
    return false;
}

SetupStep NextSetupStep(UiProfile profile, SetupStep current)
{
    if (!IsKnownProfile(profile) || !IsKnownStep(current) ||
        current == SetupStep::kComplete) return SetupStep::kComplete;
    if (profile == UiProfile::kZigbeeHap) {
        switch (current) {
            case SetupStep::kWelcome: return SetupStep::kWifi;
            case SetupStep::kWifi: return SetupStep::kController;
            case SetupStep::kController: return SetupStep::kZones;
            case SetupStep::kZones: return SetupStep::kEcosystem;
            case SetupStep::kEcosystem: return SetupStep::kEndpoints;
            case SetupStep::kEndpoints: return SetupStep::kZigbee;
            case SetupStep::kZigbee: return SetupStep::kSummary;
            case SetupStep::kSummary: return SetupStep::kComplete;
            case SetupStep::kComplete: return SetupStep::kComplete;
        }
    }
    switch (current) {
        case SetupStep::kWelcome: return SetupStep::kEcosystem;
        case SetupStep::kEcosystem: return SetupStep::kWifi;
        case SetupStep::kWifi: return SetupStep::kController;
        case SetupStep::kController: return SetupStep::kZones;
        case SetupStep::kZones: return SetupStep::kEndpoints;
        case SetupStep::kEndpoints: return SetupStep::kZigbee;
        case SetupStep::kZigbee: return SetupStep::kSummary;
        case SetupStep::kSummary: return SetupStep::kComplete;
        case SetupStep::kComplete: return SetupStep::kComplete;
    }
    return SetupStep::kComplete;
}

const char *SetupStepLabel(UiProfile profile, SetupStep step)
{
    switch (step) {
        case SetupStep::kWelcome: return "Welcome and fixed build";
        case SetupStep::kEcosystem:
            if (profile == UiProfile::kZigbeeHap) return "Pair Apple HomeKit";
            if (profile == UiProfile::kZigbeeMatter) return "Pair native Matter";
            return "Validate protocol probe";
        case SetupStep::kWifi: return "Connect Wi-Fi";
        case SetupStep::kController: return "Find CCM controller";
        case SetupStep::kZones: return "Review discovered zones";
        case SetupStep::kEndpoints: return "Create zone accessories";
        case SetupStep::kZigbee: return "Pair Zigbee hub";
        case SetupStep::kSummary: return "Review setup";
        case SetupStep::kComplete: return "Setup complete";
    }
    return "Setup";
}

}  // namespace ui_core
