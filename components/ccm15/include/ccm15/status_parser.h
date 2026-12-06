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
};

StatusParseError ParseStatusXml(const char *data, std::size_t size,
                                StatusDocument *document);

}  // namespace ccm15
