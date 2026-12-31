#include "electra_cloud/http_transport.h"

namespace electra_cloud {

void SecureWipeString(std::string *value)
{
    if (value == nullptr || value->empty()) return;
    volatile char *bytes = value->data();
    for (std::size_t index = 0; index < value->size(); ++index) {
        bytes[index] = 0;
    }
}

void NetworkLossSignal::Notify()
{
    pending_.store(true, std::memory_order_release);
}

bool NetworkLossSignal::Consume()
{
    return pending_.exchange(false, std::memory_order_acq_rel);
}

PersistentHttpTransport::PersistentHttpTransport(HttpTransportBackend *backend)
    : backend_(backend)
{
}

PersistentHttpTransport::~PersistentHttpTransport()
{
    Reset(false);
}

int32_t PersistentHttpTransport::Post(const char *payload,
                                      std::string *response,
                                      HttpRequestTiming *timing,
                                      TransportCounters *counters)
{
    if (payload == nullptr || response == nullptr || timing == nullptr ||
        counters == nullptr || backend_ == nullptr) {
        return -1;
    }

    const uint32_t clock_ms = timing->clock_ms;
    *timing = {};
    timing->attempted = true;
    timing->clock_ms = clock_ms;
    SecureWipeString(response);
    response->clear();
    ++counters->request_count;

    if (!backend_->IsInitialized()) {
        const int32_t initialize_result = backend_->Initialize(timing);
        if (initialize_result != 0) {
            timing->local_failed = true;
            ++counters->local_failure_count;
            return initialize_result;
        }
    }

    const TransportExchangeResult exchange =
        backend_->Exchange(payload, response, timing);
    timing->connection_opened = exchange.connection_opened;
    timing->connection_reused = exchange.connection_reused;
    if (exchange.connection_opened) {
        ++counters->connection_count;
        if (reconnect_pending_) {
            ++counters->reconnect_count;
            reconnect_pending_ = false;
        }
    }
    if (exchange.connection_reused) ++counters->reuse_count;

    switch (exchange.failure) {
        case TransportFailure::kNone: break;
        case TransportFailure::kLocal:
            timing->local_failed = true;
            ++counters->local_failure_count;
            break;
        case TransportFailure::kTransport:
            timing->transport_failed = true;
            ++counters->transport_failure_count;
            break;
        case TransportFailure::kResponseRejected:
            timing->response_rejected = true;
            ++counters->response_rejection_count;
            break;
    }

    // An incomplete response, server close, or any failure makes the handle
    // ineligible for reuse. Destroy it now, but never replay this request.
    if (exchange.status != 0 || !exchange.reusable) {
        const bool connection_was_attempted =
            exchange.connection_opened || exchange.connection_reused ||
            exchange.failure == TransportFailure::kTransport;
        backend_->Reset();
        reconnect_pending_ = reconnect_pending_ || connection_was_attempted;
        if (exchange.status != 0) {
            SecureWipeString(response);
            response->clear();
        }
    }
    return exchange.status;
}

void PersistentHttpTransport::Reset(bool recovery)
{
    if (backend_ != nullptr && backend_->IsInitialized()) backend_->Reset();
    reconnect_pending_ = recovery;
}

}  // namespace electra_cloud
