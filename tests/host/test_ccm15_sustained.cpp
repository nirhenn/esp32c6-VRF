#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>

#include "ccm15/worker.h"

using namespace ccm15;
using namespace zone_core;

namespace {

constexpr std::size_t kZoneCount = 6;
constexpr std::size_t kSustainedRounds = 40;

struct StatefulTransport {
    std::array<bool, kStatusSlotCount> power{};
    std::array<ZoneId, kStatusSlotCount> zone_for_slot{};
    std::array<std::size_t, kStatusSlotCount> writes_by_slot{};
    std::array<uint8_t, 1024> write_order{};
    std::size_t write_order_count = 0;
    std::size_t reads = 0;
    std::size_t writes = 0;
    std::size_t active = 0;
    std::size_t maximum_active = 0;
    int64_t now_us = 0;
    bool disconnect_next_read = false;
};

ZoneId NextId(void *context)
{
    auto *next = static_cast<ZoneId *>(context);
    return (*next)++;
}

CapabilityMask Capabilities()
{
    return kCapabilityPower | kCapabilityMode | kCapabilityFan |
           kCapabilityCoolingSetpoint | kCapabilityHeatingSetpoint;
}

bool Append(char *buffer, std::size_t capacity, std::size_t *used,
            const char *format, unsigned first, unsigned second,
            unsigned third)
{
    if (*used >= capacity) return false;
    const int written = std::snprintf(buffer + *used, capacity - *used,
                                      format, first, second, third);
    if (written < 0 || static_cast<std::size_t>(written) >= capacity - *used)
        return false;
    *used += static_cast<std::size_t>(written);
    return true;
}

TransportResult Read(char *buffer, std::size_t capacity, std::size_t *size,
                     int64_t deadline_us, void *context)
{
    auto *transport = static_cast<StatefulTransport *>(context);
    ++transport->active;
    if (transport->active > transport->maximum_active)
        transport->maximum_active = transport->active;
    ++transport->reads;
    if (transport->disconnect_next_read) {
        transport->disconnect_next_read = false;
        --transport->active;
        return TransportResult::kDisconnected;
    }
    if (deadline_us <= transport->now_us) {
        --transport->active;
        return TransportResult::kTimeout;
    }

    std::size_t used = 0;
    constexpr char kOpen[] = "<status>";
    constexpr char kClose[] = "</status>";
    if (capacity < sizeof(kOpen) + sizeof(kClose)) {
        --transport->active;
        return TransportResult::kProtocolError;
    }
    std::memcpy(buffer, kOpen, sizeof(kOpen) - 1);
    used = sizeof(kOpen) - 1;
    for (std::size_t slot = 0; slot < kStatusSlotCount; ++slot) {
        if (!Append(buffer, capacity, &used,
                    "<p%02u>%02X00000000000000</p%02u>",
                    static_cast<unsigned>(slot),
                    transport->power[slot] ? 1U : 0U,
                    static_cast<unsigned>(slot))) {
            --transport->active;
            return TransportResult::kProtocolError;
        }
    }
    if (used + sizeof(kClose) - 1 > capacity) {
        --transport->active;
        return TransportResult::kProtocolError;
    }
    std::memcpy(buffer + used, kClose, sizeof(kClose) - 1);
    used += sizeof(kClose) - 1;
    *size = used;
    --transport->active;
    return TransportResult::kOk;
}

TransportResult Write(const ControlRequest &request, int64_t deadline_us,
                      void *context)
{
    auto *transport = static_cast<StatefulTransport *>(context);
    ++transport->active;
    if (transport->active > transport->maximum_active)
        transport->maximum_active = transport->active;
    if (deadline_us <= transport->now_us || request.slot >= kStatusSlotCount ||
        transport->zone_for_slot[request.slot] != request.zone_id ||
        request.fields != kFieldPower ||
        transport->write_order_count >= transport->write_order.size()) {
        --transport->active;
        return TransportResult::kProtocolError;
    }
    transport->power[request.slot] = request.values.power;
    ++transport->writes;
    ++transport->writes_by_slot[request.slot];
    transport->write_order[transport->write_order_count++] = request.slot;
    --transport->active;
    return TransportResult::kOk;
}

int64_t Now(void *context)
{
    return static_cast<StatefulTransport *>(context)->now_us;
}

bool Decode(uint8_t, const StatusRecord &record,
            const ConfirmedZoneState &previous, ConfirmedZoneState *decoded,
            void *)
{
    if (record.bytes[0] > 1) return false;
    *decoded = previous;
    decoded->online = true;
    decoded->values.power = record.bytes[0] == 1;
    decoded->values.mode = decoded->values.power ? HvacMode::kCool
                                                 : HvacMode::kOff;
    return true;
}

HvacCommand Power(ZoneId zone_id, bool power, int64_t deadline_us)
{
    HvacCommand command{};
    command.zone_id = zone_id;
    command.origin = CommandOrigin::kInternal;
    command.fields = kFieldPower;
    command.values.power = power;
    command.deadline_us = deadline_us;
    return command;
}

void StepWrite(CcmWorker *worker, StatefulTransport *transport)
{
    ++transport->now_us;
    assert(worker->Step(transport->now_us) == WorkerResult::kWriteAccepted);
}

void StepConfirm(CcmWorker *worker, StatefulTransport *transport)
{
    ++transport->now_us;
    assert(worker->Step(transport->now_us) == WorkerResult::kConfirmed);
}

}  // namespace

int main()
{
    ZoneId next_id = 1;
    ZoneRegistry registry(NextId, &next_id);
    std::array<ZoneId, kZoneCount> zones{};
    StatefulTransport fake{};
    ConfirmedZoneState initial{};
    initial.online = true;
    initial.values.mode = HvacMode::kOff;
    for (std::size_t slot = 0; slot < zones.size(); ++slot) {
        char name[16] = {};
        std::snprintf(name, sizeof(name), "Zone %u",
                      static_cast<unsigned>(slot + 1));
        assert(registry.DiscoverZone(static_cast<uint8_t>(slot),
                                     Capabilities(), name, "Test",
                                     &zones[slot]) == Status::kOk);
        assert(registry.SetZoneEnabled(zones[slot], true) == Status::kOk);
        assert(registry.ApplyConfirmedState(zones[slot], initial, 1) ==
               Status::kOk);
        fake.zone_for_slot[slot] = zones[slot];
    }

    HvacCommandQueue queue(registry);
    Transport transport{Read, Write, Now, &fake};
    CcmWorker worker(registry, queue, transport, Decode, nullptr);

    for (std::size_t slot = 0; slot < zones.size(); ++slot) {
        HvacCommand command = Power(zones[slot], true, 1'000'000);
        assert(queue.Submit(&command, fake.now_us) == Status::kOk);
    }

    // Coalesce two not-yet-dispatched replacements into the first write.
    HvacCommand first_replacement = Power(zones[0], false, 1'000'000);
    HvacCommand second_replacement = Power(zones[0], true, 1'000'000);
    assert(queue.Submit(&first_replacement, fake.now_us) == Status::kOk);
    assert(queue.Submit(&second_replacement, fake.now_us) == Status::kOk);
    StepWrite(&worker, &fake);
    assert(fake.write_order[0] == 0);
    assert(fake.writes_by_slot[0] == 1);

    // A newer hot-zone request arrives while the first command is in flight.
    // Its old readback must not complete the replacement, and round-robin must
    // still service every other zone before returning to zone zero.
    HvacCommand in_flight_replacement = Power(zones[0], false, 1'000'000);
    assert(queue.Submit(&in_flight_replacement, fake.now_us) == Status::kOk);
    StepConfirm(&worker, &fake);
    for (std::size_t slot = 1; slot < zones.size(); ++slot) {
        StepWrite(&worker, &fake);
        assert(fake.write_order[fake.write_order_count - 1] == slot);
        if (slot == 3) {
            fake.disconnect_next_read = true;
            ++fake.now_us;
            assert(worker.Step(fake.now_us) == WorkerResult::kTransportError);
            assert(worker.AwaitingReadback());
        }
        StepConfirm(&worker, &fake);
    }
    StepWrite(&worker, &fake);
    assert(fake.write_order[fake.write_order_count - 1] == 0);
    StepConfirm(&worker, &fake);

    for (std::size_t round = 0; round < kSustainedRounds; ++round) {
        const bool requested_power = (round & 1U) == 0;
        for (std::size_t slot = 0; slot < zones.size(); ++slot) {
            HvacCommand command =
                Power(zones[slot], requested_power, 1'000'000);
            assert(queue.Submit(&command, fake.now_us) == Status::kOk);
        }
        for (std::size_t offset = 0; offset < zones.size(); ++offset) {
            const std::size_t slot = (offset + 1) % zones.size();
            StepWrite(&worker, &fake);
            assert(fake.write_order[fake.write_order_count - 1] == slot);
            StepConfirm(&worker, &fake);
        }
        for (std::size_t slot = 0; slot < zones.size(); ++slot) {
            ZoneSnapshot snapshot{};
            assert(registry.Snapshot(zones[slot], fake.now_us, &snapshot) ==
                   Status::kOk);
            assert(snapshot.confirmed.values.power == requested_power);
        }
    }

    assert(queue.PendingZoneCount() == 0);
    assert(!worker.AwaitingReadback());
    assert(fake.maximum_active == 1);
    assert(fake.writes == kZoneCount + 1 + kSustainedRounds * kZoneCount);
    assert(fake.reads == fake.writes + 1);  // One forced disconnect/retry.
    for (std::size_t slot = 0; slot < zones.size(); ++slot) {
        const std::size_t expected = kSustainedRounds + 1 + (slot == 0 ? 1 : 0);
        assert(fake.writes_by_slot[slot] == expected);
    }
    return 0;
}
