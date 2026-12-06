#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

#include "ccm15/discovery.h"

using namespace ccm15;

namespace {

Ipv4Address Address(const char *text)
{
    Ipv4Address address{};
    assert(ParseIpv4Address(text, &address));
    return address;
}

Ipv4Subnet Subnet(const char *station = "192.168.1.10",
                  const char *mask = "255.255.255.0")
{
    return Ipv4Subnet{Address(station), Address(mask)};
}

DiscoveryEndpoint Endpoint(const char *address, uint16_t port = 80)
{
    return DiscoveryEndpoint{Address(address), port};
}

std::string MideaXml(uint8_t marker = 4)
{
    char xml[128] = {};
    std::snprintf(xml, sizeof(xml),
                  "<response><a2>000000010203%02X,</a2></response>",
                  static_cast<unsigned>(marker));
    return xml;
}

DiscoveryStatus Complete(DiscoveryEngine *engine, const ProbeRequest &request,
                         const std::string &xml, int64_t now_us)
{
    return engine->CompleteProbe(request.token, TransportResult::kOk,
                                 xml.data(), xml.size(), now_us);
}

void VerifyAddressUtilities()
{
    Ipv4Address address{};
    assert(ParseIpv4Address("192.168.1.25", &address));
    char text[16] = {};
    assert(FormatIpv4Address(address, text, sizeof(text)));
    assert(std::strcmp(text, "192.168.1.25") == 0);
    assert(!FormatIpv4Address(address, text, 8));
    const std::array<const char *, 9> invalid_addresses{
        nullptr,       "",           "1.2.3",      "1.2.3.4.5",
        "256.1.1.1", "1..2.3",     " 1.2.3.4",   "1.2.3.4/24",
        "1.2.3.-1"};
    for (const char *invalid : invalid_addresses) {
        assert(!ParseIpv4Address(invalid, &address));
    }
    std::array<char, 16> unterminated_address{};
    unterminated_address.fill('1');
    assert(!ParseIpv4Address(unterminated_address.data(), &address));

    assert(IsValidDiscoveryHostname("ccm15.local"));
    assert(IsValidDiscoveryHostname("VRF-controller-1"));
    const std::array<const char *, 9> invalid_hostnames{
        nullptr,      "",           ".ccm",       "ccm.",
        "bad/name", "bad:80",     "-bad.local", "bad-.local",
        "two..dots"};
    for (const char *invalid : invalid_hostnames) {
        assert(!IsValidDiscoveryHostname(invalid));
    }
    std::string too_long(64, 'a');
    assert(!IsValidDiscoveryHostname(too_long.c_str()));
    std::array<char, 64> unterminated_hostname{};
    unterminated_hostname.fill('a');
    assert(!IsValidDiscoveryHostname(unterminated_hostname.data()));

    assert(IsValidDiscoverySubnet(Subnet()));
    assert(IsValidDiscoverySubnet(
        Subnet("10.2.3.4", "255.0.0.0")));
    assert(IsValidDiscoverySubnet(
        Subnet("169.254.10.2", "255.255.0.0")));
    assert(!IsValidDiscoverySubnet(
        Subnet("8.8.8.8", "255.255.255.0")));
    assert(!IsValidDiscoverySubnet(
        Subnet("192.168.1.10", "255.0.255.0")));
    assert(!IsValidDiscoverySubnet(
        Subnet("10.2.3.4", "128.0.0.0")));
    assert(!IsValidDiscoverySubnet(
        Subnet("172.16.2.3", "255.0.0.0")));
    assert(!IsValidDiscoverySubnet(
        Subnet("192.168.1.10", "255.254.0.0")));
    assert(IsValidDiscoverySubnet(
        Subnet("192.168.1.10", "255.255.0.0")));
    assert(!IsValidDiscoverySubnet(
        Subnet("192.168.1.10", "255.255.255.255")));
    assert(IsUsableDiscoveryPeer(Subnet(), Address("192.168.1.20")));
    assert(!IsUsableDiscoveryPeer(Subnet(), Address("192.168.1.10")));
    assert(!IsUsableDiscoveryPeer(Subnet(), Address("192.168.1.0")));
    assert(!IsUsableDiscoveryPeer(Subnet(), Address("192.168.1.255")));
    assert(!IsUsableDiscoveryPeer(Subnet(), Address("192.168.2.20")));
}

void VerifyOrderedStableCandidate()
{
    DiscoveryEngine engine;
    assert(engine.Start(Subnet(), false, 0) == DiscoveryStatus::kOk);
    assert(engine.QueueEndpoint(Endpoint("192.168.1.20"),
                                DiscoverySource::kSaved) ==
           DiscoveryStatus::kOk);
    assert(engine.QueueEndpoint(Endpoint("192.168.1.21"),
                                DiscoverySource::kResolvedHostname) ==
           DiscoveryStatus::kOk);
    assert(engine.QueueEndpoint(Endpoint("192.168.1.20"),
                                DiscoverySource::kManual) ==
           DiscoveryStatus::kOk);
    assert(engine.QueueEndpoint(Endpoint("192.168.2.20"),
                                DiscoverySource::kManual) ==
           DiscoveryStatus::kOutOfScope);
    assert(engine.QueueEndpoint(Endpoint("192.168.1.22", 0),
                                DiscoverySource::kManual) ==
           DiscoveryStatus::kInvalidArgument);

    ProbeRequest request{};
    assert(engine.NextProbe(10, &request) == DiscoveryStatus::kOk);
    assert(request.endpoint == Endpoint("192.168.1.20"));
    assert(request.source == DiscoverySource::kSaved);
    assert(std::strcmp(request.path, "/status.xml") == 0);
    assert(request.deadline_us == 2'000'010);
    const std::string first = MideaXml(4);
    assert(Complete(&engine, request, first, 100) == DiscoveryStatus::kOk);

    assert(engine.NextProbe(101, &request) == DiscoveryStatus::kOk);
    assert(request.endpoint == Endpoint("192.168.1.20"));
    const std::string changed = MideaXml(5);
    assert(Complete(&engine, request, changed, 200) == DiscoveryStatus::kOk);
    assert(engine.NextProbe(201, &request) == DiscoveryStatus::kOk);
    assert(Complete(&engine, request, changed, 1201) ==
           DiscoveryStatus::kCandidateReady);

    DiscoverySnapshot snapshot = engine.Snapshot();
    assert(snapshot.candidate_count == 1);
    assert(snapshot.verification_count == 0);
    std::array<DiscoveryCandidate, kMaxDiscoveryCandidates> candidates{};
    std::size_t count = 0;
    assert(engine.CopyCandidates(candidates.data(), candidates.size(), &count) ==
           DiscoveryStatus::kOk);
    assert(count == 1);
    assert(candidates[0].endpoint == Endpoint("192.168.1.20"));
    assert(candidates[0].source == DiscoverySource::kSaved);
    assert(candidates[0].dialect == CcmDialect::kMideaCcm15);
    assert(candidates[0].latency_ms == 1);
    DiscoveryCandidate confirmed{};
    assert(engine.ConfirmCandidate(0, &confirmed) == DiscoveryStatus::kOk);
    assert(confirmed.endpoint == candidates[0].endpoint);
    assert(engine.ConfirmCandidate(1, &confirmed) ==
           DiscoveryStatus::kInvalidArgument);
}

void VerifyConcurrencyCancellationAndDeadlines()
{
    DiscoveryEngine engine;
    assert(engine.Start(Subnet(), true, 100) == DiscoveryStatus::kOk);
    std::array<ProbeRequest, kMaxDiscoveryProbes> requests{};
    for (auto &request : requests)
        assert(engine.NextProbe(200, &request) == DiscoveryStatus::kOk);
    assert(engine.Snapshot().active_count == kMaxDiscoveryProbes);
    ProbeRequest extra{};
    assert(engine.NextProbe(200, &extra) == DiscoveryStatus::kCapacity);
    for (const auto &request : requests) {
        assert(request.source == DiscoverySource::kSubnetScan);
        assert(request.endpoint.address != Subnet().station);
    }

    const uint32_t stale_token = requests[0].token;
    engine.Cancel();
    assert(engine.Snapshot().state == DiscoveryState::kCancelled);
    const std::string stale_xml = MideaXml();
    assert(engine.CompleteProbe(stale_token, TransportResult::kOk,
                                stale_xml.data(), stale_xml.size(), 300) ==
           DiscoveryStatus::kStaleToken);
    assert(engine.NextProbe(300, &extra) == DiscoveryStatus::kNotActive);

    DiscoveryEngine timed;
    assert(timed.Start(Subnet(), false, 0) == DiscoveryStatus::kOk);
    assert(timed.QueueEndpoint(Endpoint("192.168.1.20"),
                               DiscoverySource::kManual) ==
           DiscoveryStatus::kOk);
    assert(timed.NextProbe(0, &extra) == DiscoveryStatus::kOk);
    const std::string xml = MideaXml();
    assert(timed.CompleteProbe(extra.token, TransportResult::kOk, xml.data(),
                               xml.size(), kDiscoveryProbeTimeoutUs + 1) ==
           DiscoveryStatus::kTimedOut);
    assert(timed.NextProbe(kDiscoverySessionTimeoutUs, &extra) ==
           DiscoveryStatus::kTimedOut);
    assert(timed.Snapshot().state == DiscoveryState::kExpired);

    DiscoveryEngine reaper;
    assert(reaper.Start(Subnet(), false, 0) == DiscoveryStatus::kOk);
    assert(reaper.QueueEndpoint(Endpoint("192.168.1.20"),
                                DiscoverySource::kManual) ==
           DiscoveryStatus::kOk);
    assert(reaper.QueueEndpoint(Endpoint("192.168.1.21"),
                                DiscoverySource::kManual) ==
           DiscoveryStatus::kOk);
    ProbeRequest expired{};
    assert(reaper.NextProbe(0, &expired) == DiscoveryStatus::kOk);
    ProbeRequest replacement{};
    assert(reaper.NextProbe(kDiscoveryProbeTimeoutUs, &replacement) ==
           DiscoveryStatus::kOk);
    assert(replacement.endpoint == Endpoint("192.168.1.21"));
    assert(reaper.CompleteProbe(expired.token, TransportResult::kOk,
                                xml.data(), xml.size(),
                                kDiscoveryProbeTimeoutUs) ==
           DiscoveryStatus::kStaleToken);
}

void VerifyRateQueueCandidateAndScanBounds()
{
    DiscoveryEngine engine;
    assert(engine.Start(Subnet(), true, 0) == DiscoveryStatus::kOk);
    assert(engine.Start(Subnet(), true, 1) == DiscoveryStatus::kBusy);
    engine.Cancel();
    assert(engine.Start(Subnet(), true, kDiscoveryScanIntervalUs - 1) ==
           DiscoveryStatus::kRateLimited);
    assert(engine.Start(Subnet(), true, kDiscoveryScanIntervalUs) ==
           DiscoveryStatus::kOk);

    DiscoveryEngine queue;
    assert(queue.Start(Subnet(), false, 0) == DiscoveryStatus::kOk);
    for (std::size_t index = 0; index < kMaxDiscoveryQueue; ++index) {
        const DiscoveryEndpoint endpoint{
            Ipv4Address{Address("192.168.1.20").value +
                        static_cast<uint32_t>(index)},
            80};
        assert(queue.QueueEndpoint(endpoint, DiscoverySource::kManual) ==
               DiscoveryStatus::kOk);
    }
    assert(queue.QueueEndpoint(Endpoint("192.168.1.100"),
                               DiscoverySource::kManual) ==
           DiscoveryStatus::kCapacity);

    DiscoveryEngine candidates;
    assert(candidates.Start(Subnet(), false, 0) == DiscoveryStatus::kOk);
    for (std::size_t index = 0; index < kMaxDiscoveryCandidates; ++index) {
        const DiscoveryEndpoint endpoint{
            Ipv4Address{Address("192.168.1.30").value +
                        static_cast<uint32_t>(index)},
            80};
        assert(candidates.QueueEndpoint(endpoint, DiscoverySource::kManual) ==
               DiscoveryStatus::kOk);
        ProbeRequest request{};
        assert(candidates.NextProbe(100, &request) == DiscoveryStatus::kOk);
        const std::string xml = MideaXml(static_cast<uint8_t>(index));
        assert(Complete(&candidates, request, xml, 101) ==
               DiscoveryStatus::kOk);
        assert(candidates.NextProbe(102, &request) == DiscoveryStatus::kOk);
        assert(Complete(&candidates, request, xml, 103) ==
               DiscoveryStatus::kCandidateReady);
    }
    assert(candidates.Snapshot().candidate_count == kMaxDiscoveryCandidates);

    DiscoveryEngine scan;
    assert(scan.Start(Subnet("10.1.2.3", "255.0.0.0"), true, 0) ==
           DiscoveryStatus::kOk);
    const std::string bad = "<response><bad/></response>";
    for (std::size_t index = 0; index < kMaxGeneratedScanAddresses; ++index) {
        ProbeRequest request{};
        assert(scan.NextProbe(static_cast<int64_t>(index), &request) ==
               DiscoveryStatus::kOk);
        assert(scan.CompleteProbe(request.token, TransportResult::kOk,
                                  bad.data(), bad.size(),
                                  static_cast<int64_t>(index)) ==
               DiscoveryStatus::kRejected);
    }
    ProbeRequest request{};
    assert(scan.NextProbe(2000, &request) == DiscoveryStatus::kNoWork);
    const DiscoverySnapshot snapshot = scan.Snapshot();
    assert(snapshot.generated_scan_count == kMaxGeneratedScanAddresses);
    assert(snapshot.state == DiscoveryState::kComplete);
}

}  // namespace

int main()
{
    VerifyAddressUtilities();
    VerifyOrderedStableCandidate();
    VerifyConcurrencyCancellationAndDeadlines();
    VerifyRateQueueCandidateAndScanBounds();
    return 0;
}
