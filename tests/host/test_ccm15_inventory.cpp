#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>

#include "ccm15/inventory_reconciler.h"

using namespace ccm15;

namespace {

struct Policy {
    uint8_t invalid_slot = 0xFF;
    uint8_t unknown_slot = 0xFF;
};

SlotClassification Classify(uint8_t slot, const StatusRecord &record,
                            bool protocol_occupied, void *context)
{
    const auto *policy = static_cast<const Policy *>(context);
    if (policy != nullptr && policy->invalid_slot == slot) {
        return SlotClassification::kInvalid;
    }
    if (policy != nullptr && policy->unknown_slot == slot) {
        return static_cast<SlotClassification>(0xFF);
    }
    (void)record;
    return protocol_occupied ? SlotClassification::kOccupied
                             : SlotClassification::kEmpty;
}

StatusDocument DocumentWithOccupied(std::size_t occupied_count)
{
    assert(occupied_count <= kStatusSlotCount);
    StatusDocument document{};
    document.slot_count = kStatusSlotCount;
    document.reported_mask = UINT64_MAX;
    document.occupied_mask = occupied_count == kStatusSlotCount
                                 ? UINT64_MAX
                                 : (uint64_t{1} << occupied_count) - 1U;
    for (std::size_t index = 0; index < occupied_count; ++index) {
        document.slots[index].bytes[0] = 1;
        document.slots[index].bytes[7] = static_cast<uint8_t>(index);
    }
    return document;
}

void VerifyCount(std::size_t occupied_count)
{
    Policy policy{};
    InventoryReconciler inventory(Classify, &policy);
    StatusDocument document = DocumentWithOccupied(occupied_count);
    InventoryDelta delta{};
    assert(inventory.Apply(document, &delta) == InventoryStatus::kOk);
    assert(delta.discovered_count == 0);
    assert(delta.change_count == 0);
    assert(inventory.Apply(document, &delta) == InventoryStatus::kOk);
    assert(delta.discovered_count == occupied_count);
    assert(delta.present_count == occupied_count);
    assert(delta.change_count == occupied_count);
}

void VerifySlotsEqual(
    const std::array<InventorySlot, kStatusSlotCount> &left,
    const std::array<InventorySlot, kStatusSlotCount> &right)
{
    for (std::size_t index = 0; index < kStatusSlotCount; ++index) {
        assert(left[index].discovered == right[index].discovered);
        assert(left[index].present == right[index].present);
        assert(left[index].missing == right[index].missing);
        assert(left[index].consistent_reads == right[index].consistent_reads);
        assert(left[index].record.bytes == right[index].record.bytes);
    }
}

}  // namespace

int main()
{
    for (const std::size_t count : {0U, 1U, 6U, 8U, 9U, 64U}) {
        VerifyCount(count);
    }

    Policy policy{};
    InventoryReconciler inventory(Classify, &policy);
    StatusDocument document = DocumentWithOccupied(1);
    InventoryDelta delta{};
    assert(inventory.Apply(document, &delta) == InventoryStatus::kOk);
    document.slots[0].bytes[7] = 9;
    assert(inventory.Apply(document, &delta) == InventoryStatus::kOk);
    assert(delta.discovered_count == 0);
    assert(inventory.Apply(document, &delta) == InventoryStatus::kOk);
    assert(delta.discovered_count == 1);
    assert(delta.changes[0] == InventoryChange::kAdded);

    StatusDocument missing = DocumentWithOccupied(0);
    assert(inventory.Apply(missing, &delta) == InventoryStatus::kOk);
    assert(delta.discovered_count == 1);
    assert(delta.present_count == 0);
    assert(delta.changes[0] == InventoryChange::kMissing);
    assert(inventory.Apply(document, &delta) == InventoryStatus::kOk);
    assert(delta.present_count == 1);
    assert(delta.changes[0] == InventoryChange::kReturned);

    std::array<InventorySlot, kStatusSlotCount> before{};
    std::size_t count = 0;
    assert(inventory.Snapshot(before.data(), before.size(), &count) ==
           InventoryStatus::kOk);
    assert(count == kStatusSlotCount);
    delta.change_count = 17;
    delta.discovered_count = 18;
    delta.present_count = 19;
    policy.invalid_slot = 3;
    StatusDocument invalid = DocumentWithOccupied(6);
    assert(inventory.Apply(invalid, &delta) ==
           InventoryStatus::kInvalidClassification);
    std::array<InventorySlot, kStatusSlotCount> after{};
    assert(inventory.Snapshot(after.data(), after.size(), &count) ==
           InventoryStatus::kOk);
    VerifySlotsEqual(before, after);
    assert(delta.change_count == 17);
    assert(delta.discovered_count == 18);
    assert(delta.present_count == 19);

    policy.invalid_slot = 0xFF;
    policy.unknown_slot = 4;
    assert(inventory.Apply(invalid, &delta) ==
           InventoryStatus::kInvalidClassification);
    assert(inventory.Snapshot(after.data(), after.size(), &count) ==
           InventoryStatus::kOk);
    VerifySlotsEqual(before, after);

    InventoryReconciler no_policy(nullptr, nullptr);
    assert(no_policy.Apply(document, &delta) ==
           InventoryStatus::kInvalidArgument);
    assert(inventory.Apply(document, nullptr) ==
           InventoryStatus::kInvalidArgument);
    document.slot_count = kStatusSlotCount - 2;
    document.reported_mask = UINT64_MAX >> 1U;
    assert(inventory.Apply(document, &delta) ==
           InventoryStatus::kInvalidArgument);
    document = StatusDocument{};
    document.slot_count = 1;
    document.reported_mask = uint64_t{1} << 2;
    document.occupied_mask = uint64_t{1} << 3;
    assert(inventory.Apply(document, &delta) ==
           InventoryStatus::kInvalidArgument);
    assert(inventory.Snapshot(nullptr, 0, &count) ==
           InventoryStatus::kInvalidArgument);

    Policy sparse_policy{};
    InventoryReconciler sparse_inventory(Classify, &sparse_policy);
    StatusDocument sparse{};
    sparse.slot_count = 2;
    sparse.reported_mask = (uint64_t{1} << 2) | (uint64_t{1} << 4);
    sparse.occupied_mask = sparse.reported_mask;
    sparse.slots[2].bytes[0] = 1;
    sparse.slots[4].bytes[0] = 1;
    assert(sparse_inventory.Apply(sparse, &delta) == InventoryStatus::kOk);
    assert(sparse_inventory.Apply(sparse, &delta) == InventoryStatus::kOk);
    assert(delta.discovered_count == 2);
    sparse = StatusDocument{};
    sparse.slot_count = 1;
    sparse.reported_mask = uint64_t{1} << 2;
    assert(sparse_inventory.Apply(sparse, &delta) == InventoryStatus::kOk);
    assert(delta.discovered_count == 2);
    assert(delta.present_count == 1);
    assert(delta.changes[2] == InventoryChange::kMissing);
    assert(delta.changes[4] == InventoryChange::kNone);

    InventoryReconciler alternating_inventory(Classify, &sparse_policy);
    sparse = StatusDocument{};
    sparse.slot_count = 1;
    sparse.reported_mask = uint64_t{1} << 6;
    sparse.occupied_mask = sparse.reported_mask;
    assert(alternating_inventory.Apply(sparse, &delta) == InventoryStatus::kOk);
    sparse.reported_mask = uint64_t{1} << 7;
    sparse.occupied_mask = sparse.reported_mask;
    assert(alternating_inventory.Apply(sparse, &delta) == InventoryStatus::kOk);
    sparse.reported_mask = uint64_t{1} << 6;
    sparse.occupied_mask = sparse.reported_mask;
    assert(alternating_inventory.Apply(sparse, &delta) == InventoryStatus::kOk);
    assert(delta.discovered_count == 0);
    assert(alternating_inventory.Apply(sparse, &delta) == InventoryStatus::kOk);
    assert(delta.discovered_count == 1);
    assert(delta.changes[6] == InventoryChange::kAdded);
    return 0;
}
