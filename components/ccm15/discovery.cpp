#include "ccm15/discovery.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>

namespace ccm15 {
namespace {

bool IsPrivateOrLinkLocal(Ipv4Address address)
{
    const uint32_t value = address.value;
    return (value & 0xFF000000U) == 0x0A000000U ||
           (value & 0xFFF00000U) == 0xAC100000U ||
           (value & 0xFFFF0000U) == 0xC0A80000U ||
           (value & 0xFFFF0000U) == 0xA9FE0000U;
}

uint32_t DiscoveryScopeMask(Ipv4Address address)
{
    const uint32_t value = address.value;
    if ((value & 0xFF000000U) == 0x0A000000U) return 0xFF000000U;
    if ((value & 0xFFF00000U) == 0xAC100000U) return 0xFFF00000U;
    if ((value & 0xFFFF0000U) == 0xC0A80000U) return 0xFFFF0000U;
    if ((value & 0xFFFF0000U) == 0xA9FE0000U) return 0xFFFF0000U;
    return 0;
}

bool IsContiguousNetmask(uint32_t mask)
{
    if (mask == 0 || mask == std::numeric_limits<uint32_t>::max()) return false;
    const uint32_t inverse = ~mask;
    return (inverse & (inverse + 1U)) == 0;
}

int64_t SaturatingAdd(int64_t value, int64_t increment)
{
    if (value > std::numeric_limits<int64_t>::max() - increment)
        return std::numeric_limits<int64_t>::max();
    return value + increment;
}

uint32_t LatencyMs(int64_t started_us, int64_t completed_us)
{
    if (completed_us <= started_us) return 0;
    const uint64_t milliseconds =
        static_cast<uint64_t>(completed_us - started_us) / 1000U;
    return milliseconds > std::numeric_limits<uint32_t>::max()
               ? std::numeric_limits<uint32_t>::max()
               : static_cast<uint32_t>(milliseconds);
}

bool BoundedStringLength(const char *text, std::size_t maximum,
                         std::size_t *length)
{
    if (text == nullptr || length == nullptr) return false;
    for (std::size_t index = 0; index <= maximum; ++index) {
        if (text[index] == '\0') {
            *length = index;
            return true;
        }
    }
    return false;
}

}  // namespace

bool ParseIpv4Address(const char *text, Ipv4Address *address)
{
    if (text == nullptr || address == nullptr) return false;
    std::size_t length = 0;
    if (!BoundedStringLength(text, 15, &length) || length < 7) return false;
    uint32_t result = 0;
    const char *cursor = text;
    for (std::size_t octet = 0; octet < 4; ++octet) {
        if (*cursor < '0' || *cursor > '9') return false;
        unsigned value = 0;
        std::size_t digits = 0;
        while (*cursor >= '0' && *cursor <= '9') {
            value = value * 10U + static_cast<unsigned>(*cursor - '0');
            if (value > 255U || ++digits > 3) return false;
            ++cursor;
        }
        result = (result << 8U) | value;
        if (octet < 3) {
            if (*cursor++ != '.') return false;
        } else if (*cursor != '\0') {
            return false;
        }
    }
    address->value = result;
    return true;
}

bool FormatIpv4Address(Ipv4Address address, char *buffer,
                       std::size_t capacity)
{
    if (buffer == nullptr || capacity == 0) return false;
    const int written = std::snprintf(
        buffer, capacity, "%u.%u.%u.%u",
        static_cast<unsigned>((address.value >> 24U) & 0xFFU),
        static_cast<unsigned>((address.value >> 16U) & 0xFFU),
        static_cast<unsigned>((address.value >> 8U) & 0xFFU),
        static_cast<unsigned>(address.value & 0xFFU));
    return written > 0 && static_cast<std::size_t>(written) < capacity;
}

bool IsValidDiscoveryHostname(const char *hostname)
{
    if (hostname == nullptr) return false;
    std::size_t length = 0;
    if (!BoundedStringLength(hostname, 63, &length) || length == 0 ||
        hostname[0] == '.' ||
        hostname[length - 1] == '.') {
        return false;
    }
    std::size_t label_length = 0;
    bool label_starts_hyphen = false;
    for (std::size_t index = 0; index <= length; ++index) {
        const char value = index == length ? '.' : hostname[index];
        if (value == '.') {
            if (label_length == 0 || label_length > 63 ||
                label_starts_hyphen || hostname[index - 1] == '-') {
                return false;
            }
            label_length = 0;
            label_starts_hyphen = false;
            continue;
        }
        const bool alpha = (value >= 'a' && value <= 'z') ||
                           (value >= 'A' && value <= 'Z');
        const bool digit = value >= '0' && value <= '9';
        if (!alpha && !digit && value != '-') return false;
        if (label_length == 0) label_starts_hyphen = value == '-';
        ++label_length;
    }
    return true;
}

bool IsValidDiscoverySubnet(const Ipv4Subnet &subnet)
{
    const uint32_t scope_mask = DiscoveryScopeMask(subnet.station);
    if (!IsContiguousNetmask(subnet.netmask.value) ||
        scope_mask == 0 ||
        (subnet.netmask.value & scope_mask) != scope_mask) {
        return false;
    }
    const uint32_t network = subnet.station.value & subnet.netmask.value;
    const uint32_t broadcast = network | ~subnet.netmask.value;
    return subnet.station.value != network && subnet.station.value != broadcast;
}

bool IsUsableDiscoveryPeer(const Ipv4Subnet &subnet, Ipv4Address address)
{
    if (!IsValidDiscoverySubnet(subnet) || !IsPrivateOrLinkLocal(address))
        return false;
    const uint32_t network = subnet.station.value & subnet.netmask.value;
    const uint32_t broadcast = network | ~subnet.netmask.value;
    return (address.value & subnet.netmask.value) == network &&
           address.value != network && address.value != broadcast &&
           address != subnet.station;
}

DiscoveryStatus DiscoveryEngine::Start(const Ipv4Subnet &subnet,
                                       bool explicit_scan, int64_t now_us)
{
    if (now_us < 0) return DiscoveryStatus::kInvalidArgument;
    if (!IsValidDiscoverySubnet(subnet)) return DiscoveryStatus::kInvalidSubnet;
    if (state_ == DiscoveryState::kRunning) return DiscoveryStatus::kBusy;
    if (explicit_scan && has_last_explicit_scan_ &&
        now_us - last_explicit_scan_us_ < kDiscoveryScanIntervalUs) {
        return DiscoveryStatus::kRateLimited;
    }
    state_ = DiscoveryState::kRunning;
    subnet_ = subnet;
    explicit_scan_ = explicit_scan;
    session_deadline_us_ = SaturatingAdd(now_us, kDiscoverySessionTimeoutUs);
    const uint32_t network = subnet.station.value & subnet.netmask.value;
    const uint32_t broadcast = network | ~subnet.netmask.value;
    scan_cursor_ = static_cast<uint64_t>(network) + 1U;
    scan_end_ = broadcast;
    generated_scan_count_ = 0;
    queue_count_ = 0;
    candidate_count_ = 0;
    active_ = {};
    verifications_ = {};
    if (explicit_scan) {
        has_last_explicit_scan_ = true;
        last_explicit_scan_us_ = now_us;
    }
    return DiscoveryStatus::kOk;
}

DiscoveryStatus DiscoveryEngine::QueueEndpoint(
    const DiscoveryEndpoint &endpoint, DiscoverySource source)
{
    if (state_ != DiscoveryState::kRunning)
        return DiscoveryStatus::kNotActive;
    if (endpoint.port == 0) return DiscoveryStatus::kInvalidArgument;
    if (!IsUsableDiscoveryPeer(subnet_, endpoint.address))
        return DiscoveryStatus::kOutOfScope;
    if (EndpointKnown(endpoint)) return DiscoveryStatus::kOk;
    return PushBack(QueuedEndpoint{endpoint, source})
               ? DiscoveryStatus::kOk
               : DiscoveryStatus::kCapacity;
}

DiscoveryStatus DiscoveryEngine::NextProbe(int64_t now_us,
                                           ProbeRequest *request)
{
    if (request == nullptr || now_us < 0)
        return DiscoveryStatus::kInvalidArgument;
    if (state_ != DiscoveryState::kRunning)
        return DiscoveryStatus::kNotActive;
    if (now_us >= session_deadline_us_) {
        ExpireSession();
        return DiscoveryStatus::kTimedOut;
    }
    for (auto &active : active_) {
        if (active.used && now_us >= active.deadline_us) {
            RemoveVerification(FindVerification(active.queued.endpoint));
            active = ActiveProbe{};
        }
    }
    ActiveProbe *available = nullptr;
    for (auto &active : active_) {
        if (!active.used) {
            available = &active;
            break;
        }
    }
    if (available == nullptr) return DiscoveryStatus::kCapacity;

    QueuedEndpoint queued{};
    if (!PopFront(&queued) && !GenerateScanEndpoint(&queued)) {
        bool any_active = false;
        for (const auto &active : active_) any_active |= active.used;
        if (!any_active) state_ = DiscoveryState::kComplete;
        return DiscoveryStatus::kNoWork;
    }
    uint32_t token = next_token_++;
    if (token == 0) token = next_token_++;
    const int64_t deadline = ProbeDeadline(now_us);
    *available = ActiveProbe{true, token, queued, now_us, deadline};
    *request = ProbeRequest{token, queued.endpoint, queued.source,
                            kDiscoveryStatusPath, deadline};
    return DiscoveryStatus::kOk;
}

DiscoveryStatus DiscoveryEngine::CompleteProbe(
    uint32_t token, TransportResult transport, const char *response,
    std::size_t response_size, int64_t now_us)
{
    if (token == 0 || now_us < 0) return DiscoveryStatus::kInvalidArgument;
    ActiveProbe *active = FindActive(token);
    if (active == nullptr) return DiscoveryStatus::kStaleToken;
    const ActiveProbe completed = *active;
    *active = ActiveProbe{};
    if (state_ != DiscoveryState::kRunning)
        return DiscoveryStatus::kStaleToken;
    if (now_us >= session_deadline_us_) {
        ExpireSession();
        return DiscoveryStatus::kTimedOut;
    }
    Verification *verification = FindVerification(completed.queued.endpoint);
    if (now_us >= completed.deadline_us || transport != TransportResult::kOk ||
        response == nullptr) {
        RemoveVerification(verification);
        return now_us >= completed.deadline_us ? DiscoveryStatus::kTimedOut
                                               : DiscoveryStatus::kRejected;
    }
    if (verification == nullptr) {
        verification = AllocateVerification(completed.queued);
        if (verification == nullptr) return DiscoveryStatus::kCapacity;
    }
    CcmDialect dialect = CcmDialect::kUnknown;
    StatusDocument document{};
    const ProbeObservation observation = verification->stabilizer.Observe(
        response, response_size, &dialect, &document);
    if (observation == ProbeObservation::kPending) {
        if (!PushFront(completed.queued)) {
            RemoveVerification(verification);
            return DiscoveryStatus::kCapacity;
        }
        return DiscoveryStatus::kOk;
    }
    if (observation != ProbeObservation::kStable) {
        RemoveVerification(verification);
        return DiscoveryStatus::kRejected;
    }
    if (candidate_count_ >= candidates_.size()) {
        RemoveVerification(verification);
        return DiscoveryStatus::kCapacity;
    }
    candidates_[candidate_count_++] = DiscoveryCandidate{
        completed.queued.endpoint, completed.queued.source, dialect,
        LatencyMs(completed.started_us, now_us)};
    RemoveVerification(verification);
    return DiscoveryStatus::kCandidateReady;
}

void DiscoveryEngine::Cancel()
{
    if (state_ != DiscoveryState::kRunning) return;
    state_ = DiscoveryState::kCancelled;
    queue_count_ = 0;
    active_ = {};
    verifications_ = {};
}

DiscoverySnapshot DiscoveryEngine::Snapshot() const
{
    std::size_t active_count = 0;
    std::size_t verification_count = 0;
    for (const auto &active : active_) active_count += active.used ? 1U : 0U;
    for (const auto &verification : verifications_)
        verification_count += verification.used ? 1U : 0U;
    return DiscoverySnapshot{state_, queue_count_, active_count,
                             verification_count, candidate_count_,
                             generated_scan_count_, explicit_scan_,
                             session_deadline_us_};
}

DiscoveryStatus DiscoveryEngine::CopyCandidates(
    DiscoveryCandidate *candidates, std::size_t capacity,
    std::size_t *count) const
{
    if (count == nullptr || (candidate_count_ > 0 && candidates == nullptr) ||
        capacity < candidate_count_) {
        return DiscoveryStatus::kInvalidArgument;
    }
    if (candidate_count_ > 0)
        std::copy_n(candidates_.begin(), candidate_count_, candidates);
    *count = candidate_count_;
    return DiscoveryStatus::kOk;
}

DiscoveryStatus DiscoveryEngine::ConfirmCandidate(
    std::size_t index, DiscoveryCandidate *candidate) const
{
    if (candidate == nullptr || index >= candidate_count_)
        return DiscoveryStatus::kInvalidArgument;
    *candidate = candidates_[index];
    return DiscoveryStatus::kOk;
}

bool DiscoveryEngine::EndpointKnown(const DiscoveryEndpoint &endpoint) const
{
    for (std::size_t index = 0; index < queue_count_; ++index)
        if (queue_[index].endpoint == endpoint) return true;
    for (const auto &active : active_)
        if (active.used && active.queued.endpoint == endpoint) return true;
    for (const auto &verification : verifications_)
        if (verification.used && verification.queued.endpoint == endpoint)
            return true;
    for (std::size_t index = 0; index < candidate_count_; ++index)
        if (candidates_[index].endpoint == endpoint) return true;
    return false;
}

bool DiscoveryEngine::PushBack(const QueuedEndpoint &queued)
{
    if (queue_count_ >= queue_.size()) return false;
    queue_[queue_count_++] = queued;
    return true;
}

bool DiscoveryEngine::PushFront(const QueuedEndpoint &queued)
{
    if (queue_count_ >= queue_.size()) return false;
    for (std::size_t index = queue_count_; index > 0; --index)
        queue_[index] = queue_[index - 1];
    queue_[0] = queued;
    ++queue_count_;
    return true;
}

bool DiscoveryEngine::PopFront(QueuedEndpoint *queued)
{
    if (queued == nullptr || queue_count_ == 0) return false;
    *queued = queue_[0];
    for (std::size_t index = 1; index < queue_count_; ++index)
        queue_[index - 1] = queue_[index];
    --queue_count_;
    queue_[queue_count_] = QueuedEndpoint{};
    return true;
}

bool DiscoveryEngine::GenerateScanEndpoint(QueuedEndpoint *queued)
{
    if (queued == nullptr || !explicit_scan_ ||
        generated_scan_count_ >= kMaxGeneratedScanAddresses) {
        return false;
    }
    while (scan_cursor_ < scan_end_ &&
           generated_scan_count_ < kMaxGeneratedScanAddresses) {
        const Ipv4Address address{static_cast<uint32_t>(scan_cursor_++)};
        ++generated_scan_count_;
        if (!IsUsableDiscoveryPeer(subnet_, address)) continue;
        const DiscoveryEndpoint endpoint{address, 80};
        if (EndpointKnown(endpoint)) continue;
        *queued = QueuedEndpoint{endpoint, DiscoverySource::kSubnetScan};
        return true;
    }
    return false;
}

DiscoveryEngine::Verification *DiscoveryEngine::FindVerification(
    const DiscoveryEndpoint &endpoint)
{
    for (auto &verification : verifications_)
        if (verification.used && verification.queued.endpoint == endpoint)
            return &verification;
    return nullptr;
}

DiscoveryEngine::Verification *DiscoveryEngine::AllocateVerification(
    const QueuedEndpoint &queued)
{
    for (auto &verification : verifications_) {
        if (!verification.used) {
            verification.used = true;
            verification.queued = queued;
            verification.stabilizer.Reset();
            return &verification;
        }
    }
    return nullptr;
}

DiscoveryEngine::ActiveProbe *DiscoveryEngine::FindActive(uint32_t token)
{
    for (auto &active : active_)
        if (active.used && active.token == token) return &active;
    return nullptr;
}

void DiscoveryEngine::RemoveVerification(Verification *verification)
{
    if (verification != nullptr) *verification = Verification{};
}

void DiscoveryEngine::ExpireSession()
{
    state_ = DiscoveryState::kExpired;
    queue_count_ = 0;
    active_ = {};
    verifications_ = {};
}

int64_t DiscoveryEngine::ProbeDeadline(int64_t now_us) const
{
    return std::min(SaturatingAdd(now_us, kDiscoveryProbeTimeoutUs),
                    session_deadline_us_);
}

}  // namespace ccm15
