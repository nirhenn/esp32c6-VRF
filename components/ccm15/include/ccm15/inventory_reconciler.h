#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "ccm15/status_parser.h"

namespace ccm15 {

enum class SlotClassification : uint8_t {
    kEmpty = 0,
    kOccupied,
    kInvalid,
};

enum class InventoryStatus : uint8_t {
    kOk = 0,
    kInvalidArgument,
    kInvalidClassification,
};

enum class InventoryChange : uint8_t {
    kNone = 0,
    kAdded,
    kMissing,
    kReturned,
};

using ClassifySlotFn = SlotClassification (*)(uint8_t slot,
                                               const StatusRecord &record,
                                               bool protocol_occupied,
                                               void *context);

struct InventorySlot {
    bool discovered = false;
    bool present = false;
    bool missing = false;
    uint8_t consistent_reads = 0;
    StatusRecord record{};
};

struct InventoryDelta {
    std::array<InventoryChange, kStatusSlotCount> changes{};
    std::size_t change_count = 0;
    std::size_t discovered_count = 0;
    std::size_t present_count = 0;
};

class InventoryReconciler {
public:
    InventoryReconciler(ClassifySlotFn classifier, void *classifier_context);

    InventoryStatus Apply(const StatusDocument &document,
                          InventoryDelta *delta);
    InventoryStatus Snapshot(InventorySlot *slots, std::size_t capacity,
                             std::size_t *count) const;

private:
    ClassifySlotFn classifier_ = nullptr;
    void *classifier_context_ = nullptr;
    std::array<InventorySlot, kStatusSlotCount> slots_{};
};

}  // namespace ccm15
