#pragma once

#include <cstddef>
#include <cstdint>

namespace hvac_backend {

constexpr std::size_t kMaximumSelectedDevices = 6;

enum class Kind : uint8_t {
    kCcm15,
    kElectraCloud,
};

enum class Availability : uint8_t {
    kStarting,
    kReady,
    kOffline,
    kAuthenticationRequired,
    kFailed,
};

enum class Result : uint8_t {
    kAccepted,
    kBusy,
    kInvalidArgument,
    kUnavailable,
    kAuthenticationRequired,
    kRejected,
    kTimedOut,
    kIndeterminate,
    kFailed,
};

struct Descriptor {
    Kind kind;
    const char *id;
    const char *display_name;
    const char *transport_name;
    bool cloud_dependent;
    bool whole_degree_setpoints;
};

struct RedactedDiagnostics {
    Availability availability = Availability::kStarting;
    uint8_t discovered_devices = 0;
    uint8_t selected_devices = 0;
    uint32_t last_success_age_seconds = 0;
    int32_t last_error = 0;
};

// Network operations are implemented by one serialized worker selected at
// build time. UI and ecosystem callbacks may enqueue work but must never call
// a backend transport directly.
class Backend {
public:
    virtual ~Backend() = default;
    virtual const Descriptor &GetDescriptor() const = 0;
    virtual Result Start() = 0;
    virtual Result RequestInventoryRefresh() = 0;
    virtual Result RequestScopedReset() = 0;
    virtual RedactedDiagnostics Diagnostics() const = 0;
};

const Descriptor &SelectedBackendDescriptor();
bool IsValidDescriptor(const Descriptor &descriptor);

}  // namespace hvac_backend
