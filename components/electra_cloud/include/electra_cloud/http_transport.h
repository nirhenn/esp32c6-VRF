#pragma once

#include <atomic>
#include <cstdint>
#include <string>

#include "electra_cloud/transport_diagnostics.h"

namespace electra_cloud {

// Wipe the active bytes without changing the string length. Callers can then
// clear the string without leaving secret-bearing response bytes behind in its
// retained allocation.
void SecureWipeString(std::string *value);

// Wi-Fi callbacks only publish this sticky signal. The serialized Electra
// worker consumes it immediately before an HTTP exchange and owns the reset.
class NetworkLossSignal {
public:
    void Notify();
    bool Consume();

private:
    std::atomic<bool> pending_{false};
};

enum class TransportFailure : uint8_t {
    kNone,
    kLocal,
    kTransport,
    kResponseRejected,
};

struct TransportExchangeResult {
    int32_t status = 0;
    TransportFailure failure = TransportFailure::kNone;
    bool connection_opened = false;
    bool connection_reused = false;
    bool reusable = false;
};

// The platform adapter owns the concrete HTTP client handle. Tests inject a
// fake backend through this seam and exercise the same reuse/reset policy as
// firmware without networking or credentials.
class HttpTransportBackend {
public:
    virtual ~HttpTransportBackend() = default;
    virtual bool IsInitialized() const = 0;
    virtual int32_t Initialize(HttpRequestTiming *timing) = 0;
    virtual TransportExchangeResult Exchange(
        const char *payload, std::string *response,
        HttpRequestTiming *timing) = 0;
    virtual void Reset() = 0;
};

// PersistentHttpTransport owns only lifecycle policy. Electra account and HVAC
// semantics remain in the single serialized worker that calls this class.
class PersistentHttpTransport {
public:
    explicit PersistentHttpTransport(HttpTransportBackend *backend);
    ~PersistentHttpTransport();

    PersistentHttpTransport(const PersistentHttpTransport &) = delete;
    PersistentHttpTransport &operator=(const PersistentHttpTransport &) = delete;

    int32_t Post(const char *payload, std::string *response,
                 HttpRequestTiming *timing, TransportCounters *counters);

    // Account reset, cancellation, observed Wi-Fi loss, and worker shutdown
    // invalidate a possibly healthy handle. A recovery reset counts the next
    // successfully opened connection as a reconnect.
    void Reset(bool recovery);

private:
    HttpTransportBackend *backend_ = nullptr;
    bool reconnect_pending_ = false;
};

}  // namespace electra_cloud
