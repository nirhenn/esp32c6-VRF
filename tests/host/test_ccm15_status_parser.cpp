#include <cassert>
#include <cstdio>
#include <string>

#include "ccm15/status_parser.h"

using namespace ccm15;

namespace {

std::string BuildStatusXml()
{
    std::string xml = "<?xml version=\"1.0\"?>\n<response>\n<!-- slots -->\n";
    for (std::size_t slot = 0; slot < kStatusSlotCount; ++slot) {
        char entry[64] = {};
        std::snprintf(entry, sizeof(entry),
                      "<p%02u>%016llX</p%02u>\n",
                      static_cast<unsigned>(slot),
                      static_cast<unsigned long long>(slot),
                      static_cast<unsigned>(slot));
        xml += entry;
    }
    xml += "</response>\n";
    return xml;
}

void ReplaceOnce(std::string *text, const std::string &from,
                 const std::string &to)
{
    const std::size_t position = text->find(from);
    assert(position != std::string::npos);
    text->replace(position, from.size(), to);
}

void AssertFailureIsAtomic(const std::string &xml, StatusParseError error)
{
    StatusDocument document{};
    document.slot_count = 7;
    document.slots[0].bytes[0] = 0xA5;
    assert(ParseStatusXml(xml.data(), xml.size(), &document) == error);
    assert(document.slot_count == 7);
    assert(document.slots[0].bytes[0] == 0xA5);
}

}  // namespace

int main()
{
    const std::string valid = BuildStatusXml();
    assert(valid.size() < kMaxStatusResponseSize);
    StatusDocument document{};
    assert(ParseStatusXml(valid.data(), valid.size(), &document) ==
           StatusParseError::kOk);
    assert(document.slot_count == kStatusSlotCount);
    assert(document.slots[0].bytes[7] == 0);
    assert(document.slots[63].bytes[7] == 63);

    assert(ParseStatusXml(nullptr, valid.size(), &document) ==
           StatusParseError::kInvalidArgument);
    assert(ParseStatusXml(valid.data(), valid.size(), nullptr) ==
           StatusParseError::kInvalidArgument);
    assert(ParseStatusXml(valid.data(), 0, &document) ==
           StatusParseError::kEmpty);
    const std::string oversized(kMaxStatusResponseSize + 1, 'x');
    AssertFailureIsAtomic(oversized, StatusParseError::kOversized);

    std::string missing = valid;
    const std::size_t missing_start = missing.find("<p63>");
    const std::size_t missing_end = missing.find("</p63>", missing_start);
    assert(missing_start != std::string::npos &&
           missing_end != std::string::npos);
    missing.erase(missing_start, missing_end + 6 - missing_start);
    AssertFailureIsAtomic(missing, StatusParseError::kMissingSlot);

    std::string duplicate = valid;
    const std::size_t root_close = duplicate.find("</response>");
    assert(root_close != std::string::npos);
    duplicate.insert(root_close, "<p00>0000000000000000</p00>\n");
    AssertFailureIsAtomic(duplicate, StatusParseError::kDuplicateSlot);

    std::string invalid_slot = valid;
    ReplaceOnce(&invalid_slot, "<p63>", "<p64>");
    AssertFailureIsAtomic(invalid_slot, StatusParseError::kUnexpectedElement);

    std::string invalid_hex = valid;
    ReplaceOnce(&invalid_hex, "<p01>0000000000000001",
                "<p01>000000000000000G");
    AssertFailureIsAtomic(invalid_hex, StatusParseError::kInvalidHex);

    std::string short_record = valid;
    ReplaceOnce(&short_record, "<p02>0000000000000002",
                "<p02>000000000000002");
    AssertFailureIsAtomic(short_record,
                          StatusParseError::kInvalidRecordLength);

    std::string mismatched = valid;
    ReplaceOnce(&mismatched, "</p03>", "</p04>");
    AssertFailureIsAtomic(mismatched, StatusParseError::kMalformedXml);

    std::string truncated = valid;
    truncated.resize(truncated.size() - 5);
    AssertFailureIsAtomic(truncated, StatusParseError::kMalformedXml);

    std::string trailing = valid + "garbage";
    AssertFailureIsAtomic(trailing, StatusParseError::kMalformedXml);

    const std::string unclosed_declaration = "<?xml version=\"1.0\"";
    AssertFailureIsAtomic(unclosed_declaration,
                          StatusParseError::kMalformedXml);

    std::string bad_declaration = valid;
    ReplaceOnce(&bad_declaration, "<?xml version=\"1.0\"?>",
                "<?xml version=\"garbage\"?>");
    AssertFailureIsAtomic(bad_declaration,
                          StatusParseError::kMalformedXml);

    std::string incomplete_declaration = valid;
    ReplaceOnce(&incomplete_declaration, "<?xml version=\"1.0\"?>",
                "<?xml?>");
    AssertFailureIsAtomic(incomplete_declaration,
                          StatusParseError::kMalformedXml);

    std::string bad_comment = valid;
    ReplaceOnce(&bad_comment, "<!-- slots -->",
                "<!-- bad -- comment -->");
    AssertFailureIsAtomic(bad_comment, StatusParseError::kMalformedXml);

    std::string forbidden_whitespace = valid;
    forbidden_whitespace.insert(forbidden_whitespace.begin(), '\v');
    AssertFailureIsAtomic(forbidden_whitespace,
                          StatusParseError::kMalformedXml);

    std::string leading_declaration_whitespace = valid;
    leading_declaration_whitespace.insert(0, " \n");
    AssertFailureIsAtomic(leading_declaration_whitespace,
                          StatusParseError::kMalformedXml);

    std::string invalid_utf8_comment = valid;
    const std::size_t comment_position =
        invalid_utf8_comment.find("<!-- slots -->");
    assert(comment_position != std::string::npos);
    invalid_utf8_comment.insert(comment_position + 5, 1,
                                static_cast<char>(0xFF));
    AssertFailureIsAtomic(invalid_utf8_comment,
                          StatusParseError::kMalformedXml);
    return 0;
}
