#pragma once

#include <cstdint>
#include <type_traits>

#include "ui_core/ui_model.h"

namespace ui_core {

constexpr uint32_t kSetupProgressMagic = 0x53545550U;
constexpr uint8_t kSetupProgressVersion = 1;

enum class SetupStep : uint8_t {
    kWelcome = 0,
    kEcosystem,
    kWifi,
    kController,
    kZones,
    kEndpoints,
    kZigbee,
    kSummary,
    kComplete,
};

struct SetupProgress {
    uint32_t magic = kSetupProgressMagic;
    uint32_t checksum = 0;
    uint8_t version = kSetupProgressVersion;
    UiProfile profile = UiProfile::kZigbeeProbe;
    SetupStep step = SetupStep::kWelcome;
    uint8_t complete = 0;
    uint8_t deferred = 0;
    uint8_t reserved[3]{};
};

SetupProgress NewSetupProgress(UiProfile profile);
bool NormalizeSetupProgress(SetupProgress *progress, UiProfile active_profile);
void SealSetupProgress(SetupProgress *progress);
bool ValidateSetupProgress(const SetupProgress &progress,
                           UiProfile active_profile);
SetupStep NextSetupStep(UiProfile profile, SetupStep current);
const char *SetupStepLabel(UiProfile profile, SetupStep step);

static_assert(std::is_trivially_copyable<SetupProgress>::value,
              "Setup persistence must remain a fixed, non-secret value");
static_assert(sizeof(SetupProgress) == 16,
              "Setup persistence must not acquire implicit padding");

}  // namespace ui_core
