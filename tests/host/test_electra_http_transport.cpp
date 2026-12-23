#include <algorithm>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <string>
#include <type_traits>
#include <vector>

#include "electra_cloud/http_transport.h"

namespace {

using electra_cloud::HttpRequestTiming;
using electra_cloud::HttpTransportBackend;
using electra_cloud::NetworkLossSignal;
using electra_cloud::PersistentHttpTransport;
using electra_cloud::SecureWipeString;
using electra_cloud::TransportCounters;
using electra_cloud::TransportExchangeResult;
using electra_cloud::TransportFailure;

static_assert(std::is_standard_layout_v<HttpRequestTiming>);
static_assert(std::is_trivially_copyable_v<HttpRequestTiming>);
static_assert(std::is_standard_layout_v<TransportCounters>);
static_assert(std::is_trivially_copyable_v<TransportCounters>);
static_assert(sizeof(TransportCounters) == 7 * sizeof(uint32_t));

class FakeBackend final : public HttpTransportBackend {
public:
    bool IsInitialized() const override { return initialized; }

    int32_t Initialize(HttpRequestTiming *timing) override
    {
        ++initialize_calls;
        timing->client_init_ms = 2;
        if (initialize_status == 0) initialized = true;
        return initialize_status;
    }

    TransportExchangeResult Exchange(const char *, std::string *response,
                                     HttpRequestTiming *) override
    {
        ++exchange_calls;
        ++active_exchanges;
        maximum_active_exchanges =
            std::max(maximum_active_exchanges, active_exchanges);
        assert(!script.empty());
        const TransportExchangeResult result = script.front();
        script.erase(script.begin());
        if (result.status == 0) {
            *response = "{}";
        } else if (!failure_response.empty()) {
            *response = failure_response;
        }
        --active_exchanges;
        return result;
    }

    void Reset() override
    {
        ++reset_calls;
        initialized = false;
    }

    bool initialized = false;
    int32_t initialize_status = 0;
    int initialize_calls = 0;
    int exchange_calls = 0;
    int reset_calls = 0;
    int active_exchanges = 0;
    int maximum_active_exchanges = 0;
    std::string failure_response;
    std::vector<TransportExchangeResult> script;
};

TransportExchangeResult Opened(bool reusable = true)
{
    return {.status = 0,
            .failure = TransportFailure::kNone,
            .connection_opened = true,
            .connection_reused = false,
            .reusable = reusable};
}

TransportExchangeResult Reused(bool reusable = true)
{
    return {.status = 0,
            .failure = TransportFailure::kNone,
            .connection_opened = false,
            .connection_reused = true,
            .reusable = reusable};
}

void TestSecureWipeOverwritesEveryActiveByte()
{
    std::string response = "partial-secret-bearing-response";
    const std::size_t original_size = response.size();
    SecureWipeString(&response);
    assert(response.size() == original_size);
    assert(std::all_of(response.begin(), response.end(), [](char value) {
        return value == 0;
    }));
}

void TestNetworkLossSignalIsStickyAndCoalesced()
{
    NetworkLossSignal signal;
    assert(!signal.Consume());
    signal.Notify();
    signal.Notify();
    assert(signal.Consume());
    assert(!signal.Consume());
}

void TestConsumedNetworkLossResetsBeforeNextExchange()
{
    FakeBackend backend;
    backend.initialized = true;
    backend.script = {Opened()};
    PersistentHttpTransport transport(&backend);
    NetworkLossSignal signal;
    TransportCounters counters{};
    HttpRequestTiming timing{};
    std::string response;

    signal.Notify();
    if (signal.Consume()) transport.Reset(true);
    assert(transport.Post("after-wifi-loss", &response, &timing, &counters) ==
           0);
    assert(backend.reset_calls == 1);
    assert(backend.initialize_calls == 1);
    assert(counters.reconnect_count == 1);
}

void TestHealthyConnectionIsReused()
{
    FakeBackend backend;
    backend.script = {Opened(), Reused()};
    PersistentHttpTransport transport(&backend);
    TransportCounters counters{};
    HttpRequestTiming timing{};
    std::string response;
    assert(transport.Post("one", &response, &timing, &counters) == 0);
    assert(timing.connection_opened && !timing.connection_reused);
    assert(transport.Post("two", &response, &timing, &counters) == 0);
    assert(!timing.connection_opened && timing.connection_reused);
    assert(backend.initialize_calls == 1);
    assert(backend.exchange_calls == 2);
    assert(counters.request_count == 2);
    assert(counters.connection_count == 1);
    assert(counters.reuse_count == 1);
    assert(counters.reconnect_count == 0);
}

void TestTransportFailureResetsWithoutRetry()
{
    FakeBackend backend;
    backend.failure_response = "partial-secret-bearing-response";
    backend.script = {
        {.status = -7,
         .failure = TransportFailure::kTransport,
         .connection_opened = true,
         .connection_reused = false,
         .reusable = false},
        Opened(),
    };
    PersistentHttpTransport transport(&backend);
    TransportCounters counters{};
    HttpRequestTiming timing{};
    std::string response = "stale-secret-bearing-response";
    assert(transport.Post("write-once", &response, &timing, &counters) == -7);
    assert(response.empty());
    assert(backend.exchange_calls == 1);  // Never replay the failed request.
    assert(backend.reset_calls == 1);
    assert(counters.transport_failure_count == 1);

    assert(transport.Post("next-request", &response, &timing, &counters) == 0);
    assert(backend.initialize_calls == 2);
    assert(backend.exchange_calls == 2);
    assert(counters.connection_count == 2);
    assert(counters.reconnect_count == 1);
}

void TestServerCloseForcesNextRequestToReconnect()
{
    FakeBackend backend;
    backend.script = {Opened(false), Opened(), Reused()};
    PersistentHttpTransport transport(&backend);
    TransportCounters counters{};
    HttpRequestTiming timing{};
    std::string response;
    assert(transport.Post("one", &response, &timing, &counters) == 0);
    assert(backend.reset_calls == 1);
    assert(transport.Post("two", &response, &timing, &counters) == 0);
    assert(counters.reconnect_count == 1);
    assert(transport.Post("three", &response, &timing, &counters) == 0);
    assert(counters.reconnect_count == 1);
    assert(backend.exchange_calls == 3);
}

void TestIncompleteAndRejectedResponsesInvalidateConnection()
{
    FakeBackend backend;
    backend.initialized = true;
    backend.script = {
        {.status = -9,
         .failure = TransportFailure::kResponseRejected,
         .connection_opened = false,
         .connection_reused = true,
         .reusable = false},
        Opened(),
        {.status = -10,
         .failure = TransportFailure::kResponseRejected,
         .connection_opened = false,
         .connection_reused = true,
         .reusable = false},
    };
    PersistentHttpTransport transport(&backend);
    TransportCounters counters{};
    HttpRequestTiming timing{};
    std::string response;
    assert(transport.Post("rejected", &response, &timing, &counters) == -9);
    assert(timing.response_rejected);
    assert(backend.reset_calls == 1);
    assert(transport.Post("complete", &response, &timing, &counters) == 0);
    assert(transport.Post("incomplete", &response, &timing, &counters) ==
           -10);
    assert(timing.response_rejected);
    assert(backend.reset_calls == 2);
    assert(counters.response_rejection_count == 2);
    assert(counters.reconnect_count == 1);
}

void TestExplicitRecoveryResetsReconnectOnNextRequest()
{
    FakeBackend backend;
    backend.initialized = true;
    backend.script = {Opened(), Opened(), Opened()};
    PersistentHttpTransport transport(&backend);
    TransportCounters counters{};
    HttpRequestTiming timing{};
    std::string response;

    // Exercise the same policy entry point used for Wi-Fi loss, account reset,
    // and provisioning cancellation.
    for (const char *reason : {"wifi-loss", "account-reset", "cancel"}) {
        transport.Reset(true);
        assert(transport.Post(reason, &response, &timing, &counters) == 0);
    }
    assert(backend.reset_calls == 3);
    assert(backend.exchange_calls == 3);
    assert(counters.connection_count == 3);
    assert(counters.reconnect_count == 3);
}

void TestInitializationFailureDoesNotExchangeOrRetry()
{
    FakeBackend backend;
    backend.initialize_status = -12;
    PersistentHttpTransport transport(&backend);
    TransportCounters counters{};
    HttpRequestTiming timing{};
    std::string response;
    assert(transport.Post("never-sent", &response, &timing, &counters) ==
           -12);
    assert(backend.initialize_calls == 1);
    assert(backend.exchange_calls == 0);
    assert(counters.request_count == 1);
    assert(counters.local_failure_count == 1);
    assert(timing.local_failed);
}

void TestShutdownDestroysHandleExactlyOnce()
{
    FakeBackend backend;
    backend.initialized = true;
    {
        PersistentHttpTransport transport(&backend);
    }
    assert(backend.reset_calls == 1);
}

void TestScriptedRequestReadbackSequenceHasNoCounterDrift()
{
    FakeBackend backend;
    backend.script.push_back(Opened());
    for (int index = 1; index < 25; ++index) {
        backend.script.push_back(Reused());
    }
    TransportCounters counters{};
    HttpRequestTiming timing{};
    std::string response;
    {
        PersistentHttpTransport transport(&backend);
        for (int index = 0; index < 25; ++index) {
            assert(transport.Post("sanitized-request", &response, &timing,
                                  &counters) == 0);
        }
    }
    assert(backend.maximum_active_exchanges == 1);
    assert(backend.initialize_calls == 1);
    assert(backend.exchange_calls == 25);
    assert(backend.reset_calls == 1);
    assert(counters.request_count == 25);
    assert(counters.connection_count == 1);
    assert(counters.reuse_count == 24);
    assert(counters.reconnect_count == 0);
    assert(counters.transport_failure_count == 0);
    assert(counters.local_failure_count == 0);
    assert(counters.response_rejection_count == 0);
}

}  // namespace

int main()
{
    TestSecureWipeOverwritesEveryActiveByte();
    TestNetworkLossSignalIsStickyAndCoalesced();
    TestConsumedNetworkLossResetsBeforeNextExchange();
    TestHealthyConnectionIsReused();
    TestTransportFailureResetsWithoutRetry();
    TestServerCloseForcesNextRequestToReconnect();
    TestIncompleteAndRejectedResponsesInvalidateConnection();
    TestExplicitRecoveryResetsReconnectOnNextRequest();
    TestInitializationFailureDoesNotExchangeOrRetry();
    TestShutdownDestroysHandleExactlyOnce();
    TestScriptedRequestReadbackSequenceHasNoCounterDrift();
    std::cout << "electra HTTP transport tests passed\n";
    return 0;
}
