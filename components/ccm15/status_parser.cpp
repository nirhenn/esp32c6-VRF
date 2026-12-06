#include "ccm15/status_parser.h"

#include <cctype>
#include <cstdint>
#include <cstring>
#include <limits>

namespace ccm15 {
namespace {

constexpr std::size_t kRootNameCapacity = 32;

struct Cursor {
    const char *data = nullptr;
    std::size_t size = 0;
    std::size_t position = 0;
};

bool StartsWith(const Cursor &cursor, const char *text)
{
    const std::size_t length = std::strlen(text);
    return cursor.position <= cursor.size &&
           length <= cursor.size - cursor.position &&
           std::memcmp(cursor.data + cursor.position, text, length) == 0;
}

bool IsXmlWhitespace(char value)
{
    return value == ' ' || value == '\t' || value == '\r' || value == '\n';
}

void SkipWhitespace(Cursor *cursor)
{
    while (cursor->position < cursor->size &&
           IsXmlWhitespace(cursor->data[cursor->position])) {
        ++cursor->position;
    }
}

bool IsNameStart(char value)
{
    const unsigned char character = static_cast<unsigned char>(value);
    return std::isalpha(character) != 0 || value == '_' || value == ':';
}

bool IsNameCharacter(char value)
{
    const unsigned char character = static_cast<unsigned char>(value);
    return IsNameStart(value) || std::isdigit(character) != 0 || value == '-' ||
           value == '.';
}

bool ParseName(Cursor *cursor, char *name, std::size_t capacity,
               std::size_t *length)
{
    if (cursor->position >= cursor->size || capacity == 0 ||
        !IsNameStart(cursor->data[cursor->position])) {
        return false;
    }
    std::size_t written = 0;
    while (cursor->position < cursor->size &&
           IsNameCharacter(cursor->data[cursor->position])) {
        if (written + 1 >= capacity) {
            return false;
        }
        name[written++] = cursor->data[cursor->position++];
    }
    name[written] = '\0';
    *length = written;
    return true;
}

bool ParseQuotedValue(Cursor *cursor, const char **value,
                      std::size_t *value_length)
{
    if (cursor->position >= cursor->size ||
        (cursor->data[cursor->position] != '\'' &&
         cursor->data[cursor->position] != '"')) {
        return false;
    }
    const char quote = cursor->data[cursor->position++];
    const std::size_t start = cursor->position;
    while (cursor->position < cursor->size &&
           cursor->data[cursor->position] != quote) {
        const unsigned char character = static_cast<unsigned char>(
            cursor->data[cursor->position]);
        if ((character < 0x20 &&
             !IsXmlWhitespace(static_cast<char>(character))) ||
            character > 0x7E) {
            return false;
        }
        ++cursor->position;
    }
    if (cursor->position >= cursor->size) {
        return false;
    }
    *value = cursor->data + start;
    *value_length = cursor->position - start;
    ++cursor->position;
    return true;
}

bool ValueEquals(const char *value, std::size_t value_length,
                 const char *expected)
{
    const std::size_t expected_length = std::strlen(expected);
    return value_length == expected_length &&
           std::memcmp(value, expected, expected_length) == 0;
}

bool ParseDeclarationAttribute(Cursor *cursor, const char *name,
                               const char **value, std::size_t *value_length)
{
    const std::size_t name_length = std::strlen(name);
    if (!StartsWith(*cursor, name)) {
        return false;
    }
    cursor->position += name_length;
    SkipWhitespace(cursor);
    if (cursor->position >= cursor->size ||
        cursor->data[cursor->position++] != '=') {
        return false;
    }
    SkipWhitespace(cursor);
    return ParseQuotedValue(cursor, value, value_length);
}

bool ParseXmlDeclaration(Cursor *cursor)
{
    if (!StartsWith(*cursor, "<?xml")) {
        return false;
    }
    cursor->position += 5;
    if (cursor->position >= cursor->size ||
        !IsXmlWhitespace(cursor->data[cursor->position])) {
        return false;
    }
    SkipWhitespace(cursor);
    const char *value = nullptr;
    std::size_t value_length = 0;
    if (!ParseDeclarationAttribute(cursor, "version", &value,
                                   &value_length) ||
        !ValueEquals(value, value_length, "1.0")) {
        return false;
    }

    bool saw_encoding = false;
    bool saw_standalone = false;
    while (cursor->position < cursor->size) {
        if (StartsWith(*cursor, "?>")) {
            cursor->position += 2;
            return true;
        }
        if (!IsXmlWhitespace(cursor->data[cursor->position])) {
            return false;
        }
        SkipWhitespace(cursor);
        if (StartsWith(*cursor, "?>")) {
            cursor->position += 2;
            return true;
        }
        if (!saw_encoding && !saw_standalone &&
            StartsWith(*cursor, "encoding")) {
            if (!ParseDeclarationAttribute(cursor, "encoding", &value,
                                           &value_length) ||
                (!ValueEquals(value, value_length, "UTF-8") &&
                 !ValueEquals(value, value_length, "utf-8"))) {
                return false;
            }
            saw_encoding = true;
            continue;
        }
        if (!saw_standalone && StartsWith(*cursor, "standalone")) {
            if (!ParseDeclarationAttribute(cursor, "standalone", &value,
                                           &value_length) ||
                (!ValueEquals(value, value_length, "yes") &&
                 !ValueEquals(value, value_length, "no"))) {
                return false;
            }
            saw_standalone = true;
            continue;
        }
        return false;
    }
    return false;
}

bool SkipComment(Cursor *cursor)
{
    if (!StartsWith(*cursor, "<!--")) {
        return false;
    }
    cursor->position += 4;
    while (cursor->position < cursor->size) {
        if (StartsWith(*cursor, "-->")) {
            cursor->position += 3;
            return true;
        }
        if (StartsWith(*cursor, "--")) {
            return false;
        }
        const unsigned char character = static_cast<unsigned char>(
            cursor->data[cursor->position]);
        if ((character < 0x20 &&
             !IsXmlWhitespace(static_cast<char>(character))) ||
            character > 0x7E) {
            return false;
        }
        ++cursor->position;
    }
    return false;
}

int HexValue(char value)
{
    if (value >= '0' && value <= '9') {
        return value - '0';
    }
    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }
    if (value >= 'A' && value <= 'F') {
        return value - 'A' + 10;
    }
    return -1;
}

bool ParseRootOpen(Cursor *cursor, char *root_name, std::size_t *root_length)
{
    if (cursor->position >= cursor->size ||
        cursor->data[cursor->position++] != '<' ||
        !ParseName(cursor, root_name, kRootNameCapacity, root_length)) {
        return false;
    }
    SkipWhitespace(cursor);
    if (cursor->position >= cursor->size ||
        cursor->data[cursor->position++] != '>') {
        return false;
    }
    return true;
}

bool ParseRootClose(Cursor *cursor, const char *root_name,
                    std::size_t root_length)
{
    if (!StartsWith(*cursor, "</")) {
        return false;
    }
    cursor->position += 2;
    if (root_length > cursor->size - cursor->position ||
        std::memcmp(cursor->data + cursor->position, root_name, root_length) !=
            0) {
        return false;
    }
    cursor->position += root_length;
    SkipWhitespace(cursor);
    if (cursor->position >= cursor->size ||
        cursor->data[cursor->position++] != '>') {
        return false;
    }
    return true;
}

StatusParseError ParseSlot(Cursor *cursor, StatusDocument *document,
                           uint64_t *seen_slots)
{
    if (cursor->position >= cursor->size ||
        cursor->data[cursor->position++] != '<') {
        return StatusParseError::kMalformedXml;
    }
    if (cursor->size - cursor->position < 4 ||
        cursor->data[cursor->position] != 'p' ||
        !std::isdigit(static_cast<unsigned char>(
            cursor->data[cursor->position + 1])) ||
        !std::isdigit(static_cast<unsigned char>(
            cursor->data[cursor->position + 2])) ||
        cursor->data[cursor->position + 3] != '>') {
        return StatusParseError::kUnexpectedElement;
    }
    const std::size_t slot =
        static_cast<std::size_t>(cursor->data[cursor->position + 1] - '0') *
            10U +
        static_cast<std::size_t>(cursor->data[cursor->position + 2] - '0');
    if (slot >= kStatusSlotCount) {
        return StatusParseError::kUnexpectedElement;
    }
    const char tens = cursor->data[cursor->position + 1];
    const char ones = cursor->data[cursor->position + 2];
    cursor->position += 4;

    const uint64_t slot_mask = uint64_t{1} << slot;
    if ((*seen_slots & slot_mask) != 0) {
        return StatusParseError::kDuplicateSlot;
    }
    const std::size_t value_start = cursor->position;
    while (cursor->position < cursor->size &&
           cursor->data[cursor->position] != '<') {
        ++cursor->position;
    }
    if (cursor->position - value_start != kStatusRecordHexLength) {
        return StatusParseError::kInvalidRecordLength;
    }
    StatusRecord record{};
    for (std::size_t index = 0; index < kStatusRecordByteLength; ++index) {
        const int high = HexValue(cursor->data[value_start + index * 2]);
        const int low = HexValue(cursor->data[value_start + index * 2 + 1]);
        if (high < 0 || low < 0) {
            return StatusParseError::kInvalidHex;
        }
        record.bytes[index] = static_cast<uint8_t>((high << 4) | low);
    }

    if (cursor->size - cursor->position < 6 ||
        cursor->data[cursor->position] != '<' ||
        cursor->data[cursor->position + 1] != '/' ||
        cursor->data[cursor->position + 2] != 'p' ||
        cursor->data[cursor->position + 3] != tens ||
        cursor->data[cursor->position + 4] != ones ||
        cursor->data[cursor->position + 5] != '>') {
        return StatusParseError::kMalformedXml;
    }
    cursor->position += 6;
    document->slots[slot] = record;
    ++document->slot_count;
    *seen_slots |= slot_mask;
    return StatusParseError::kOk;
}

}  // namespace

StatusParseError ParseStatusXml(const char *data, std::size_t size,
                                StatusDocument *document)
{
    if (data == nullptr || document == nullptr) {
        return StatusParseError::kInvalidArgument;
    }
    if (size == 0) {
        return StatusParseError::kEmpty;
    }
    if (size > kMaxStatusResponseSize) {
        return StatusParseError::kOversized;
    }

    Cursor cursor{data, size, 0};
    if (StartsWith(cursor, "<?xml")) {
        if (!ParseXmlDeclaration(&cursor)) {
            return StatusParseError::kMalformedXml;
        }
    }
    SkipWhitespace(&cursor);

    char root_name[kRootNameCapacity] = {};
    std::size_t root_length = 0;
    if (!ParseRootOpen(&cursor, root_name, &root_length)) {
        return StatusParseError::kMalformedXml;
    }

    StatusDocument parsed{};
    uint64_t seen_slots = 0;
    bool root_closed = false;
    while (cursor.position < cursor.size) {
        SkipWhitespace(&cursor);
        if (StartsWith(cursor, "<!--")) {
            if (!SkipComment(&cursor)) {
                return StatusParseError::kMalformedXml;
            }
            continue;
        }
        if (StartsWith(cursor, "</")) {
            if (!ParseRootClose(&cursor, root_name, root_length)) {
                return StatusParseError::kMalformedXml;
            }
            root_closed = true;
            break;
        }
        const StatusParseError result =
            ParseSlot(&cursor, &parsed, &seen_slots);
        if (result != StatusParseError::kOk) {
            return result;
        }
    }
    if (!root_closed) {
        return StatusParseError::kMalformedXml;
    }
    SkipWhitespace(&cursor);
    if (cursor.position != cursor.size) {
        return StatusParseError::kMalformedXml;
    }
    if (seen_slots != std::numeric_limits<uint64_t>::max()) {
        return StatusParseError::kMissingSlot;
    }
    parsed.reported_mask = seen_slots;
    parsed.occupied_mask = seen_slots;
    *document = parsed;
    return StatusParseError::kOk;
}

}  // namespace ccm15
