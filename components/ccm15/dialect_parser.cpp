#include "ccm15/status_parser.h"

#include <cstring>

namespace ccm15 {
namespace {

struct Cursor {
    const char *data;
    std::size_t size;
    std::size_t position;
};

bool StartsWith(const Cursor &cursor, const char *value)
{
    const std::size_t length = std::strlen(value);
    return cursor.position <= cursor.size &&
           length <= cursor.size - cursor.position &&
           std::memcmp(cursor.data + cursor.position, value, length) == 0;
}

bool IsWhitespace(char value)
{
    return value == ' ' || value == '\t' || value == '\r' || value == '\n';
}

void SkipWhitespace(Cursor *cursor)
{
    while (cursor->position < cursor->size &&
           IsWhitespace(cursor->data[cursor->position])) {
        ++cursor->position;
    }
}

int HexValue(char value)
{
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

bool DocumentsEqual(const StatusDocument &left, const StatusDocument &right)
{
    if (left.slot_count != right.slot_count ||
        left.reported_mask != right.reported_mask ||
        left.occupied_mask != right.occupied_mask) {
        return false;
    }
    for (std::size_t index = 0; index < kStatusSlotCount; ++index) {
        if (left.slots[index].bytes != right.slots[index].bytes) return false;
    }
    return true;
}

StatusParseError ParseMideaSlot(Cursor *cursor, StatusDocument *parsed,
                                uint64_t *seen)
{
    if (!StartsWith(*cursor, "<a")) {
        return StatusParseError::kUnexpectedElement;
    }
    cursor->position += 2;
    if (cursor->position >= cursor->size ||
        cursor->data[cursor->position] < '0' ||
        cursor->data[cursor->position] > '9') {
        return StatusParseError::kUnexpectedElement;
    }
    const std::size_t name_start = cursor->position;
    std::size_t slot = static_cast<std::size_t>(
        cursor->data[cursor->position++] - '0');
    if (cursor->position < cursor->size &&
        cursor->data[cursor->position] >= '0' &&
        cursor->data[cursor->position] <= '9') {
        if (slot == 0) return StatusParseError::kUnexpectedElement;
        slot = slot * 10U + static_cast<std::size_t>(
                              cursor->data[cursor->position++] - '0');
    }
    const std::size_t name_length = cursor->position - name_start;
    if (slot >= kStatusSlotCount || cursor->position >= cursor->size ||
        cursor->data[cursor->position++] != '>') {
        return StatusParseError::kUnexpectedElement;
    }
    const uint64_t mask = uint64_t{1} << slot;
    if ((*seen & mask) != 0) return StatusParseError::kDuplicateSlot;

    bool occupied = true;
    StatusRecord record{};
    if (cursor->position < cursor->size &&
        cursor->data[cursor->position] == '-') {
        occupied = false;
        ++cursor->position;
    } else {
        constexpr std::size_t kMideaHexLength = 14;
        if (kMideaHexLength + 1 > cursor->size - cursor->position) {
            return StatusParseError::kInvalidRecordLength;
        }
        for (std::size_t index = 0; index < 7; ++index) {
            const int high = HexValue(cursor->data[cursor->position++]);
            const int low = HexValue(cursor->data[cursor->position++]);
            if (high < 0 || low < 0) return StatusParseError::kInvalidHex;
            record.bytes[index] = static_cast<uint8_t>((high << 4) | low);
        }
        if (cursor->data[cursor->position++] != ',') {
            return StatusParseError::kInvalidRecordLength;
        }
    }
    if (!StartsWith(*cursor, "</a")) return StatusParseError::kMalformedXml;
    cursor->position += 3;
    if (name_length > cursor->size - cursor->position ||
        std::memcmp(cursor->data + cursor->position,
                    cursor->data + name_start, name_length) != 0) {
        return StatusParseError::kMalformedXml;
    }
    cursor->position += name_length;
    if (cursor->position >= cursor->size ||
        cursor->data[cursor->position++] != '>') {
        return StatusParseError::kMalformedXml;
    }
    parsed->slots[slot] = record;
    parsed->reported_mask |= mask;
    if (occupied) parsed->occupied_mask |= mask;
    ++parsed->slot_count;
    *seen |= mask;
    return StatusParseError::kOk;
}

}  // namespace

StatusParseError ParseMideaStatusXml(const char *data, std::size_t size,
                                     StatusDocument *document)
{
    if (data == nullptr || document == nullptr)
        return StatusParseError::kInvalidArgument;
    if (size == 0) return StatusParseError::kEmpty;
    if (size > kMaxStatusResponseSize) return StatusParseError::kOversized;
    Cursor cursor{data, size, 0};
    constexpr const char *kDeclaration = "<?xml version=\"1.0\"?>";
    if (StartsWith(cursor, kDeclaration))
        cursor.position += std::strlen(kDeclaration);
    SkipWhitespace(&cursor);
    if (!StartsWith(cursor, "<response>"))
        return StatusParseError::kMalformedXml;
    cursor.position += 10;
    StatusDocument parsed{};
    uint64_t seen = 0;
    while (cursor.position < cursor.size) {
        SkipWhitespace(&cursor);
        if (StartsWith(cursor, "</response>")) {
            cursor.position += 11;
            SkipWhitespace(&cursor);
            if (cursor.position != cursor.size)
                return StatusParseError::kMalformedXml;
            if (seen == 0) return StatusParseError::kMissingSlot;
            *document = parsed;
            return StatusParseError::kOk;
        }
        const StatusParseError result = ParseMideaSlot(&cursor, &parsed, &seen);
        if (result != StatusParseError::kOk) return result;
    }
    return StatusParseError::kMalformedXml;
}

StatusParseError ParseStatusForDialect(CcmDialect dialect, const char *data,
                                       std::size_t size,
                                       StatusDocument *document)
{
    if (dialect == CcmDialect::kLegacyElvcci)
        return ParseStatusXml(data, size, document);
    if (dialect == CcmDialect::kMideaCcm15)
        return ParseMideaStatusXml(data, size, document);
    return StatusParseError::kInvalidArgument;
}

DialectDetectError DetectStatusDialect(const char *data, std::size_t size,
                                       CcmDialect *dialect,
                                       StatusDocument *document)
{
    if (data == nullptr || dialect == nullptr || document == nullptr)
        return DialectDetectError::kInvalidArgument;
    StatusDocument legacy{};
    StatusDocument midea{};
    const bool legacy_ok =
        ParseStatusXml(data, size, &legacy) == StatusParseError::kOk;
    const bool midea_ok =
        ParseMideaStatusXml(data, size, &midea) == StatusParseError::kOk;
    if (legacy_ok && midea_ok) return DialectDetectError::kAmbiguous;
    if (!legacy_ok && !midea_ok) return DialectDetectError::kNoMatch;
    *dialect = legacy_ok ? CcmDialect::kLegacyElvcci
                         : CcmDialect::kMideaCcm15;
    *document = legacy_ok ? legacy : midea;
    return DialectDetectError::kOk;
}

ProbeObservation DialectProbeStabilizer::Observe(
    const char *data, std::size_t size, CcmDialect *dialect,
    StatusDocument *document)
{
    if (dialect == nullptr || document == nullptr)
        return ProbeObservation::kInvalidArgument;
    CcmDialect observed = CcmDialect::kUnknown;
    StatusDocument parsed{};
    const DialectDetectError result =
        DetectStatusDialect(data, size, &observed, &parsed);
    if (result != DialectDetectError::kOk) {
        Reset();
        return result == DialectDetectError::kAmbiguous
                   ? ProbeObservation::kAmbiguous
                   : result == DialectDetectError::kInvalidArgument
                         ? ProbeObservation::kInvalidArgument
                         : ProbeObservation::kNoMatch;
    }
    if (candidate_ != observed || !DocumentsEqual(document_, parsed)) {
        candidate_ = observed;
        document_ = parsed;
        matching_reads_ = 1;
        return ProbeObservation::kPending;
    }
    matching_reads_ = 2;
    *dialect = candidate_;
    *document = document_;
    return ProbeObservation::kStable;
}

void DialectProbeStabilizer::Reset()
{
    candidate_ = CcmDialect::kUnknown;
    document_ = StatusDocument{};
    matching_reads_ = 0;
}

}  // namespace ccm15
