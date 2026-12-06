#include <cassert>
#include <cstdio>
#include <string>

#include "ccm15/status_parser.h"

using namespace ccm15;

namespace {

std::string LegacyXml()
{
    std::string xml = "<response>";
    char entry[48] = {};
    for (std::size_t slot = 0; slot < kStatusSlotCount; ++slot) {
        std::snprintf(entry, sizeof(entry), "<p%02u>%016llX</p%02u>",
                      static_cast<unsigned>(slot),
                      static_cast<unsigned long long>(slot),
                      static_cast<unsigned>(slot));
        xml += entry;
    }
    return xml + "</response>";
}

std::string MideaXml(uint8_t last_byte = 4)
{
    char value[160] = {};
    std::snprintf(value, sizeof(value),
                  "<?xml version=\"1.0\"?>\n<response><a0>-</a0>"
                  "<a2>000000010203%02X,</a2>"
                  "<a63>A874168E8A78C8,</a63></response>\n",
                  static_cast<unsigned>(last_byte));
    return value;
}

void AssertMideaFailureAtomic(const std::string &xml,
                              StatusParseError expected)
{
    StatusDocument document{};
    document.slot_count = 9;
    document.slots[1].bytes[0] = 0xA5;
    assert(ParseMideaStatusXml(xml.data(), xml.size(), &document) == expected);
    assert(document.slot_count == 9);
    assert(document.slots[1].bytes[0] == 0xA5);
}

}  // namespace

int main()
{
    const std::string midea = MideaXml();
    StatusDocument document{};
    assert(ParseMideaStatusXml(midea.data(), midea.size(), &document) ==
           StatusParseError::kOk);
    assert(document.slot_count == 3);
    assert((document.reported_mask & (uint64_t{1} << 0)) != 0);
    assert((document.occupied_mask & (uint64_t{1} << 0)) == 0);
    assert((document.occupied_mask & (uint64_t{1} << 2)) != 0);
    assert((document.occupied_mask & (uint64_t{1} << 63)) != 0);
    assert(document.slots[2].bytes[6] == 4);
    assert(document.slots[2].bytes[7] == 0);

    CcmDialect dialect = CcmDialect::kUnknown;
    assert(DetectStatusDialect(midea.data(), midea.size(), &dialect,
                               &document) == DialectDetectError::kOk);
    assert(dialect == CcmDialect::kMideaCcm15);
    const std::string legacy = LegacyXml();
    assert(DetectStatusDialect(legacy.data(), legacy.size(), &dialect,
                               &document) == DialectDetectError::kOk);
    assert(dialect == CcmDialect::kLegacyElvcci);

    AssertMideaFailureAtomic("<response></response>",
                             StatusParseError::kMissingSlot);
    AssertMideaFailureAtomic("<response><a64>-</a64></response>",
                             StatusParseError::kUnexpectedElement);
    AssertMideaFailureAtomic(
        "<response><a2>0000000102030G,</a2></response>",
        StatusParseError::kInvalidHex);
    AssertMideaFailureAtomic(
        "<response><a2>00000001020304</a2></response>",
        StatusParseError::kInvalidRecordLength);
    AssertMideaFailureAtomic(
        "<response><a2>-</a2><a2>-</a2></response>",
        StatusParseError::kDuplicateSlot);
    AssertMideaFailureAtomic(
        "<response><a02>-</a02></response>",
        StatusParseError::kUnexpectedElement);
    AssertMideaFailureAtomic(midea + "garbage",
                             StatusParseError::kMalformedXml);

    const std::string unknown = "<response><x0>-</x0></response>";
    document.slot_count = 11;
    dialect = CcmDialect::kUnknown;
    assert(DetectStatusDialect(unknown.data(), unknown.size(), &dialect,
                               &document) == DialectDetectError::kNoMatch);
    assert(document.slot_count == 11);
    assert(dialect == CcmDialect::kUnknown);

    DialectProbeStabilizer stabilizer;
    assert(stabilizer.Observe(midea.data(), midea.size(), &dialect,
                              &document) == ProbeObservation::kPending);
    const std::string changed = MideaXml(5);
    assert(stabilizer.Observe(changed.data(), changed.size(), &dialect,
                              &document) == ProbeObservation::kPending);
    assert(stabilizer.Observe(changed.data(), changed.size(), &dialect,
                              &document) == ProbeObservation::kStable);
    assert(dialect == CcmDialect::kMideaCcm15);
    assert(document.slots[2].bytes[6] == 5);
    assert(stabilizer.Observe(legacy.data(), legacy.size(), &dialect,
                              &document) == ProbeObservation::kPending);
    assert(stabilizer.Observe(legacy.data(), legacy.size(), &dialect,
                              &document) == ProbeObservation::kStable);
    assert(dialect == CcmDialect::kLegacyElvcci);
    return 0;
}
