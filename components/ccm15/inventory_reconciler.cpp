#include "ccm15/inventory_reconciler.h"

#include <algorithm>

namespace ccm15 {
namespace {

bool RecordsEqual(const StatusRecord &left, const StatusRecord &right)
{
    return left.bytes == right.bytes;
}

std::size_t CountBits(uint64_t value)
{
    std::size_t count = 0;
    while (value != 0) {
        count += static_cast<std::size_t>(value & 1U);
        value >>= 1U;
    }
    return count;
}

}  // namespace

InventoryReconciler::InventoryReconciler(ClassifySlotFn classifier,
                                         void *classifier_context)
    : classifier_(classifier), classifier_context_(classifier_context)
{
}

InventoryStatus InventoryReconciler::Apply(const StatusDocument &document,
                                           InventoryDelta *delta)
{
    if (classifier_ == nullptr || delta == nullptr ||
        document.slot_count > kStatusSlotCount ||
        CountBits(document.reported_mask) != document.slot_count ||
        (document.occupied_mask & ~document.reported_mask) != 0) {
        return InventoryStatus::kInvalidArgument;
    }

    std::array<SlotClassification, kStatusSlotCount> classifications{};
    for (std::size_t index = 0; index < kStatusSlotCount; ++index) {
        if ((document.reported_mask & (uint64_t{1} << index)) == 0) continue;
        classifications[index] = classifier_(
            static_cast<uint8_t>(index), document.slots[index],
            (document.occupied_mask & (uint64_t{1} << index)) != 0,
            classifier_context_);
        if (classifications[index] != SlotClassification::kEmpty &&
            classifications[index] != SlotClassification::kOccupied) {
            return InventoryStatus::kInvalidClassification;
        }
    }

    InventoryDelta next_delta{};
    for (std::size_t index = 0; index < kStatusSlotCount; ++index) {
        InventorySlot &slot = slots_[index];
        if ((document.reported_mask & (uint64_t{1} << index)) == 0) {
            if (!slot.discovered) {
                slot.consistent_reads = 0;
                slot.record = StatusRecord{};
            }
            continue;
        }
        const bool occupied =
            classifications[index] == SlotClassification::kOccupied;
        if (!slot.discovered) {
            if (!occupied) {
                slot.consistent_reads = 0;
                slot.record = StatusRecord{};
                continue;
            }
            if (slot.consistent_reads == 1 &&
                RecordsEqual(slot.record, document.slots[index])) {
                slot.discovered = true;
                slot.present = true;
                slot.missing = false;
                slot.consistent_reads = 2;
                slot.record = document.slots[index];
                next_delta.changes[index] = InventoryChange::kAdded;
                ++next_delta.change_count;
            } else {
                slot.consistent_reads = 1;
                slot.record = document.slots[index];
            }
            continue;
        }

        if (!occupied) {
            if (slot.present) {
                slot.present = false;
                slot.missing = true;
                next_delta.changes[index] = InventoryChange::kMissing;
                ++next_delta.change_count;
            }
            continue;
        }
        slot.record = document.slots[index];
        slot.consistent_reads = 2;
        if (!slot.present) {
            slot.present = true;
            slot.missing = false;
            next_delta.changes[index] = InventoryChange::kReturned;
            ++next_delta.change_count;
        }
    }

    for (const InventorySlot &slot : slots_) {
        next_delta.discovered_count += slot.discovered ? 1U : 0U;
        next_delta.present_count += slot.present ? 1U : 0U;
    }
    *delta = next_delta;
    return InventoryStatus::kOk;
}

InventoryStatus InventoryReconciler::Snapshot(InventorySlot *slots,
                                              std::size_t capacity,
                                              std::size_t *count) const
{
    if (slots == nullptr || count == nullptr || capacity < slots_.size()) {
        return InventoryStatus::kInvalidArgument;
    }
    std::copy(slots_.begin(), slots_.end(), slots);
    *count = slots_.size();
    return InventoryStatus::kOk;
}

}  // namespace ccm15
