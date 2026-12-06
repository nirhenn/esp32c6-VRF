#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "ccm15/status_parser.h"
#include "ccm15/transport.h"

namespace ccm15 {

constexpr std::size_t kMaxDiscoveryCandidates = 8;
constexpr std::size_t kMaxDiscoveryProbes = 4;
constexpr std::size_t kMaxDiscoveryQueue = 16;
constexpr std::size_t kMaxDiscoveryVerifications = 8;
constexpr std::size_t kMaxGeneratedScanAddresses = 1024;
constexpr int64_t kDiscoveryProbeTimeoutUs = 2'000'000;
constexpr int64_t kDiscoverySessionTimeoutUs = 30'000'000;
constexpr int64_t kDiscoveryScanIntervalUs = 30'000'000;
constexpr const char kDiscoveryStatusPath[] = "/status.xml";

struct Ipv4Address {
    uint32_t value = 0;  // Host-order value in dotted-octet significance.

    bool operator==(const Ipv4Address &other) const {
        return value == other.value;
    }
    bool operator!=(const Ipv4Address &other) const {
        return !(*this == other);
    }
};

struct Ipv4Subnet {
    Ipv4Address station{};
    Ipv4Address netmask{};
};

struct DiscoveryEndpoint {
    Ipv4Address address{};
    uint16_t port = 80;

    bool operator==(const DiscoveryEndpoint &other) const {
        return address == other.address && port == other.port;
    }
};

enum class DiscoverySource : uint8_t {
    kSaved = 0,
    kResolvedHostname,
    kAdvertisement,
    kManual,
    kSubnetScan,
};

enum class DiscoveryState : uint8_t {
    kIdle = 0,
    kRunning,
    kComplete,
    kCancelled,
    kExpired,
};

enum class DiscoveryStatus : uint8_t {
    kOk = 0,
    kCandidateReady,
    kInvalidArgument,
    kInvalidSubnet,
    kOutOfScope,
    kRateLimited,
    kNotActive,
    kBusy,
    kNoWork,
    kCapacity,
    kStaleToken,
    kTimedOut,
    kRejected,
};

struct ProbeRequest {
    uint32_t token = 0;
    DiscoveryEndpoint endpoint{};
    DiscoverySource source = DiscoverySource::kSubnetScan;
    const char *path = kDiscoveryStatusPath;
    int64_t deadline_us = 0;
};

struct DiscoveryCandidate {
    DiscoveryEndpoint endpoint{};
    DiscoverySource source = DiscoverySource::kSubnetScan;
    CcmDialect dialect = CcmDialect::kUnknown;
    uint32_t latency_ms = 0;
};

struct DiscoverySnapshot {
    DiscoveryState state = DiscoveryState::kIdle;
    std::size_t queued_count = 0;
    std::size_t active_count = 0;
    std::size_t verification_count = 0;
    std::size_t candidate_count = 0;
    std::size_t generated_scan_count = 0;
    bool explicit_scan = false;
    int64_t session_deadline_us = 0;
};

bool ParseIpv4Address(const char *text, Ipv4Address *address);
bool FormatIpv4Address(Ipv4Address address, char *buffer,
                       std::size_t capacity);
bool IsValidDiscoveryHostname(const char *hostname);
bool IsValidDiscoverySubnet(const Ipv4Subnet &subnet);
bool IsUsableDiscoveryPeer(const Ipv4Subnet &subnet, Ipv4Address address);

class DiscoveryEngine {
public:
    DiscoveryStatus Start(const Ipv4Subnet &subnet, bool explicit_scan,
                          int64_t now_us);
    DiscoveryStatus QueueEndpoint(const DiscoveryEndpoint &endpoint,
                                  DiscoverySource source);
    DiscoveryStatus NextProbe(int64_t now_us, ProbeRequest *request);
    DiscoveryStatus CompleteProbe(uint32_t token, TransportResult transport,
                                  const char *response,
                                  std::size_t response_size,
                                  int64_t now_us);
    void Cancel();

    DiscoverySnapshot Snapshot() const;
    DiscoveryStatus CopyCandidates(DiscoveryCandidate *candidates,
                                   std::size_t capacity,
                                   std::size_t *count) const;
    DiscoveryStatus ConfirmCandidate(std::size_t index,
                                     DiscoveryCandidate *candidate) const;

private:
    struct QueuedEndpoint {
        DiscoveryEndpoint endpoint{};
        DiscoverySource source = DiscoverySource::kSubnetScan;
    };
    struct ActiveProbe {
        bool used = false;
        uint32_t token = 0;
        QueuedEndpoint queued{};
        int64_t started_us = 0;
        int64_t deadline_us = 0;
    };
    struct Verification {
        bool used = false;
        QueuedEndpoint queued{};
        DialectProbeStabilizer stabilizer{};
    };

    bool EndpointKnown(const DiscoveryEndpoint &endpoint) const;
    bool PushBack(const QueuedEndpoint &queued);
    bool PushFront(const QueuedEndpoint &queued);
    bool PopFront(QueuedEndpoint *queued);
    bool GenerateScanEndpoint(QueuedEndpoint *queued);
    Verification *FindVerification(const DiscoveryEndpoint &endpoint);
    Verification *AllocateVerification(const QueuedEndpoint &queued);
    ActiveProbe *FindActive(uint32_t token);
    void RemoveVerification(Verification *verification);
    void ExpireSession();
    int64_t ProbeDeadline(int64_t now_us) const;

    DiscoveryState state_ = DiscoveryState::kIdle;
    Ipv4Subnet subnet_{};
    bool explicit_scan_ = false;
    bool has_last_explicit_scan_ = false;
    int64_t last_explicit_scan_us_ = 0;
    int64_t session_deadline_us_ = 0;
    uint64_t scan_cursor_ = 0;
    uint64_t scan_end_ = 0;
    std::size_t generated_scan_count_ = 0;
    uint32_t next_token_ = 1;
    std::array<QueuedEndpoint, kMaxDiscoveryQueue> queue_{};
    std::size_t queue_count_ = 0;
    std::array<ActiveProbe, kMaxDiscoveryProbes> active_{};
    std::array<Verification, kMaxDiscoveryVerifications> verifications_{};
    std::array<DiscoveryCandidate, kMaxDiscoveryCandidates> candidates_{};
    std::size_t candidate_count_ = 0;
};

}  // namespace ccm15
