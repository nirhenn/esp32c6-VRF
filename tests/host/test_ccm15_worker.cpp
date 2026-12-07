#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>

#include "ccm15/worker.h"

using namespace ccm15;
using namespace zone_core;

namespace {

std::string StatusXml(bool slot_zero_power)
{
    std::string xml = "<status>";
    char field[48] = {};
    for (std::size_t index = 0; index < kStatusSlotCount; ++index) {
        std::snprintf(field, sizeof(field),
                      "<p%02u>%02X00000000000000</p%02u>",
                      static_cast<unsigned>(index),
                      index == 0 && slot_zero_power ? 1 : 0,
                      static_cast<unsigned>(index));
        xml += field;
    }
    xml += "</status>";
    return xml;
}

std::string MideaStatusXml(uint8_t slot, bool occupied)
{
    char xml[128] = {};
    if (occupied) {
        std::snprintf(xml, sizeof(xml),
                      "<response><a%u>01000000000000,</a%u></response>",
                      static_cast<unsigned>(slot),
                      static_cast<unsigned>(slot));
    } else {
        std::snprintf(xml, sizeof(xml), "<response><a%u>-</a%u></response>",
                      static_cast<unsigned>(slot),
                      static_cast<unsigned>(slot));
    }
    return xml;
}

struct FakeTransport {
    std::string response = StatusXml(false);
    TransportResult read_result = TransportResult::kOk;
    TransportResult write_result = TransportResult::kOk;
    ControlRequest last_write{};
    std::size_t reads = 0;
    std::size_t writes = 0;
    std::size_t active = 0;
    std::size_t maximum_active = 0;
    CcmWorker *reenter_worker = nullptr;
    WorkerResult reenter_result = WorkerResult::kIdle;
    int64_t now_us = 0;
};

TransportResult Read(char *buffer, std::size_t capacity, std::size_t *size,
                     int64_t, void *context)
{
    auto *fake = static_cast<FakeTransport *>(context);
    ++fake->active;
    fake->maximum_active = std::max(fake->maximum_active, fake->active);
    ++fake->reads;
    const TransportResult result = fake->read_result;
    if (result == TransportResult::kOk) {
        assert(fake->response.size() <= capacity);
        std::memcpy(buffer, fake->response.data(), fake->response.size());
        *size = fake->response.size();
    }
    --fake->active;
    return result;
}

TransportResult Write(const ControlRequest &request, int64_t, void *context)
{
    auto *fake = static_cast<FakeTransport *>(context);
    ++fake->active;
    fake->maximum_active = std::max(fake->maximum_active, fake->active);
    ++fake->writes;
    fake->last_write = request;
    if (fake->reenter_worker != nullptr) {
        fake->reenter_result = fake->reenter_worker->Step(50);
    }
    --fake->active;
    return fake->write_result;
}

int64_t Now(void *context)
{
    return static_cast<FakeTransport *>(context)->now_us;
}

bool Decode(uint8_t, const StatusRecord &record,
            const ConfirmedZoneState &previous, ConfirmedZoneState *decoded,
            void *)
{
    *decoded = previous;
    decoded->values.power = record.bytes[0] == 1;
    decoded->values.mode = decoded->values.power ? HvacMode::kCool
                                                 : HvacMode::kOff;
    return record.bytes[0] <= 1;
}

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

HvacCommand Power(ZoneId zone_id, bool power, int64_t deadline)
{
    HvacCommand command{};
    command.zone_id = zone_id;
    command.origin = CommandOrigin::kMatter;
    command.fields = kFieldPower;
    command.values.power = power;
    command.deadline_us = deadline;
    return command;
}

}  // namespace

int main()
{
    ZoneId next_id = 1;
    ZoneRegistry registry(NextId, &next_id);
    ZoneId zone_id = kInvalidZoneId;
    assert(registry.DiscoverZone(0, Capabilities(), "Zone 1", "Test",
                                 &zone_id) == Status::kOk);
    assert(registry.SetZoneEnabled(zone_id, true) == Status::kOk);
    ConfirmedZoneState initial{};
    initial.values.mode = HvacMode::kOff;
    assert(registry.ApplyConfirmedState(zone_id, initial, 1) == Status::kOk);

    HvacCommandQueue queue(registry);
    FakeTransport fake{};
    Transport transport{Read, Write, Now, &fake};
    CcmWorker worker(registry, queue, transport, Decode, nullptr);

    fake.now_us = 10;
    assert(worker.Step(10) == WorkerResult::kPolled);
    assert(fake.reads == 1);

    HvacCommand command = Power(zone_id, true, 100);
    assert(queue.Submit(&command, 20) == Status::kOk);
    fake.reenter_worker = &worker;
    fake.now_us = 21;
    assert(worker.Step(21) == WorkerResult::kWriteAccepted);
    assert(fake.writes == 1);
    assert(fake.last_write.slot == 0);
    assert(fake.last_write.zone_id == zone_id);
    assert(fake.last_write.dispatch_sequence == command.sequence);
    assert(fake.reenter_result == WorkerResult::kBusy);
    assert(fake.maximum_active == 1);
    assert(worker.AwaitingReadback());

    ZoneSnapshot snapshot{};
    assert(registry.Snapshot(zone_id, 21, &snapshot) == Status::kOk);
    assert(!snapshot.confirmed.values.power);

    fake.now_us = 22;
    assert(worker.Step(22) == WorkerResult::kAwaitingReadback);
    assert(worker.AwaitingReadback());
    fake.response = StatusXml(true);
    fake.now_us = 23;
    assert(worker.Step(23) == WorkerResult::kConfirmed);
    assert(!worker.AwaitingReadback());
    assert(registry.Snapshot(zone_id, 23, &snapshot) == Status::kOk);
    assert(snapshot.confirmed.values.power);

    HvacCommand timeout = Power(zone_id, false, 30);
    assert(queue.Submit(&timeout, 24) == Status::kOk);
    fake.write_result = TransportResult::kAmbiguous;
    fake.now_us = 25;
    assert(worker.Step(25) == WorkerResult::kWriteAccepted);
    assert(worker.Step(30) == WorkerResult::kTimedOut);
    assert(registry.Snapshot(zone_id, 30, &snapshot) == Status::kOk);
    assert(snapshot.confirmed.values.power);

    HvacCommand late_read = Power(zone_id, false, 60);
    assert(queue.Submit(&late_read, 40) == Status::kOk);
    fake.write_result = TransportResult::kOk;
    fake.now_us = 41;
    assert(worker.Step(41) == WorkerResult::kWriteAccepted);
    fake.response = StatusXml(false);
    fake.now_us = 61;
    assert(worker.Step(50) == WorkerResult::kTimedOut);
    assert(registry.Snapshot(zone_id, 61, &snapshot) == Status::kOk);
    assert(!snapshot.confirmed.values.power);

    fake.write_result = TransportResult::kDisconnected;
    HvacCommand disconnected = Power(zone_id, false, 100);
    assert(queue.Submit(&disconnected, 31) == Status::kOk);
    fake.now_us = 32;
    assert(worker.Step(32) == WorkerResult::kTransportError);
    assert(!worker.AwaitingReadback());

    fake.response = "<status>broken</status>";
    fake.now_us = 33;
    assert(worker.Step(33) == WorkerResult::kParseError);
    assert(registry.Snapshot(zone_id, 33, &snapshot) == Status::kOk);
    assert(!snapshot.confirmed.values.power);

    fake.response = StatusXml(false);
    const std::size_t invalid_record = fake.response.find("<p00>00");
    assert(invalid_record != std::string::npos);
    fake.response.replace(invalid_record, 7, "<p00>02");
    fake.now_us = 34;
    assert(worker.Step(34) == WorkerResult::kDecodeError);
    assert(registry.Snapshot(zone_id, 34, &snapshot) == Status::kOk);
    assert(!snapshot.confirmed.values.power);

    std::array<CommandResult, kCommandResultCapacity> results{};
    const std::size_t count =
        queue.SnapshotResults(results.data(), results.size());
    assert(count >= 3);
    assert(results[count - 2].status == CommandStatus::kTimedOut);
    assert(results[count - 1].status == CommandStatus::kFailed);

    fake.response = StatusXml(true);
    fake.read_result = TransportResult::kOk;
    fake.now_us = std::numeric_limits<int64_t>::max();
    assert(worker.Step(std::numeric_limits<int64_t>::max()) ==
           WorkerResult::kPolled);

    ZoneId midea_next_id = 100;
    ZoneRegistry midea_registry(NextId, &midea_next_id);
    ZoneId midea_zone_id = kInvalidZoneId;
    assert(midea_registry.DiscoverZone(63, Capabilities(), "Zone 64", "Test",
                                       &midea_zone_id) == Status::kOk);
    assert(midea_registry.SetZoneEnabled(midea_zone_id, true) == Status::kOk);
    assert(midea_registry.ApplyConfirmedState(midea_zone_id, initial, 1) ==
           Status::kOk);
    HvacCommandQueue midea_queue(midea_registry);
    FakeTransport midea_fake{};
    midea_fake.response = MideaStatusXml(63, true);
    midea_fake.now_us = 10;
    Transport midea_transport{Read, Write, Now, &midea_fake};
    CcmWorker midea_worker(midea_registry, midea_queue, midea_transport, Decode,
                           nullptr, CcmDialect::kMideaCcm15);
    assert(midea_worker.Step(10) == WorkerResult::kPolled);
    assert(midea_registry.Snapshot(midea_zone_id, 10, &snapshot) == Status::kOk);
    assert(snapshot.confirmed.values.power);

    midea_fake.response = MideaStatusXml(63, false);
    midea_fake.now_us = 11;
    assert(midea_worker.Step(11) == WorkerResult::kStateError);
    assert(midea_registry.Snapshot(midea_zone_id, 11, &snapshot) == Status::kOk);
    assert(snapshot.confirmed.values.power);

    midea_fake.response = MideaStatusXml(2, true);
    midea_fake.now_us = 12;
    assert(midea_worker.Step(12) == WorkerResult::kStateError);
    assert(midea_registry.Snapshot(midea_zone_id, 12, &snapshot) == Status::kOk);
    assert(snapshot.confirmed.values.power);
    return 0;
}
