#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace ccm15 {

constexpr std::size_t kStatusSlotCount = 64;
constexpr std::size_t kStatusRecordHexLength = 16;
constexpr std::size_t kStatusRecordByteLength = 8;
constexpr std::size_t kMaxStatusResponseSize = 8192;

enum class StatusParseError : uint8_t {
    kOk = 0,
    kInvalidArgument,
    kEmpty,
    kOversized,
    kMalformedXml,
    kUnexpectedElement,
    kDuplicateSlot,
    kMissingSlot,
    kInvalidRecordLength,
    kInvalidHex,
};

struct StatusRecord {
    std::array<uint8_t, kStatusRecordByteLength> bytes{};
};

struct StatusDocument {
    std::array<StatusRecord, kStatusSlotCount> slots{};
    std::size_t slot_count = 0;
    uint64_t reported_mask = 0;
    uint64_t occupied_mask = 0;
};

StatusParseError ParseStatusXml(const char *data, std::size_t size,
                                StatusDocument *document);

enum class CcmDialect : uint8_t {
    kUnknown = 0,
    kLegacyElvcci,
    kMideaCcm15,
};

enum class DialectDetectError : uint8_t {
    kOk = 0,
    kInvalidArgument,
    kNoMatch,
    kAmbiguous,
};

StatusParseError ParseMideaStatusXml(const char *data, std::size_t size,
                                     StatusDocument *document);
StatusParseError ParseStatusForDialect(CcmDialect dialect, const char *data,
                                       std::size_t size,
                                       StatusDocument *document);
DialectDetectError DetectStatusDialect(const char *data, std::size_t size,
                                       CcmDialect *dialect,
                                       StatusDocument *document);

enum class ProbeObservation : uint8_t {
    kPending = 0,
    kStable,
    kNoMatch,
    kAmbiguous,
    kInvalidArgument,
};

class DialectProbeStabilizer {
public:
    ProbeObservation Observe(const char *data, std::size_t size,
                             CcmDialect *dialect,
                             StatusDocument *document);
    void Reset();

private:
    CcmDialect candidate_ = CcmDialect::kUnknown;
    StatusDocument document_{};
    uint8_t matching_reads_ = 0;
};

}  // namespace ccm15
