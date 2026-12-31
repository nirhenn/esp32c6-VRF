#pragma once

#include <cstdint>

namespace ui_core {

constexpr int64_t kDisplayDimAfterUs = 30LL * 1000 * 1000;
constexpr int64_t kDisplayOffAfterUs = 60LL * 1000 * 1000;

enum class DisplayPowerState : uint8_t {
    kActive = 0,
    kDim,
    kOff,
};

constexpr DisplayPowerState DisplayPowerStateForIdle(int64_t idle_us)
{
    if (idle_us >= kDisplayOffAfterUs) {
        return DisplayPowerState::kOff;
    }
    if (idle_us >= kDisplayDimAfterUs) {
        return DisplayPowerState::kDim;
    }
    return DisplayPowerState::kActive;
}

}  // namespace ui_core
