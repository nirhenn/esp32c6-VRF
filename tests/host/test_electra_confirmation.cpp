#include "electra_cloud/adaptive_confirmation.h"
#include <cassert>
#include <cstdio>
#include <vector>

using namespace electra_cloud;

struct Sender {
    unsigned writes = 0;
    bool Send(bool accepted) { ++writes; return accepted; }
};

struct Case {
    const char *script; // M match, N miss, S stale, T transport, W offline, R refusal
    Result expected;
    std::vector<int64_t> starts_ms;
    bool baseline = false;
    int first_duration_ms = 0;
    int overshoot_ms = 0;
};

int main()
{
    constexpr auto yes = Result::Confirmed, no = Result::Indeterminate;
    const Case cases[] = {
        {"M", yes, {1000}}, {"NM", yes, {1000,3500}},
        {"NNM", yes, {1000,3500,7500}}, {"NNNM", yes, {1000,3500,7500,12000}},
        {"NNNN", no, {1000,3500,7500,12000}},
        {"MMMM", no, {1000,3500,7500,12000}, true},
        {"MNM", yes, {1000,3500,7500}, true},
        {"SSSS", no, {1000,3500,7500,12000}}, {"SM", yes, {1000,3500}},
        {"SSM", yes, {1000,3500,7500}}, {"SSSM", yes, {1000,3500,7500,12000}},
        {"M", no, {1000}, false, 14001}, {"M", yes, {1000}, false, 14000},
        {"N", no, {1000}, false, 14000}, {"NNM", yes, {1000,9000,10500}, false, 8000},
        {"NM", yes, {3400,4900}, false, 0, 2400},
        {"", no, {}, false, 0, 14000}, {"N", no, {13500}, false, 0, 12500},
        {"T", no, {1000}}, {"W", no, {1000}}, {"R", no, {1000}},
        {"NT", no, {1000,3500}}, {"SW", no, {1000,3500}},
        {"NNR", no, {1000,3500,7500}}, {"NNNT", no, {1000,3500,7500,12000}},
        {"N", no, {1000}, false, 14001}, {"!", Result::Error, {}},
        {"NM", yes, {1000,3500}, true},
    };
    static_assert(sizeof cases / sizeof *cases >= 25);
    unsigned replayed = 0;
    for (const auto &c : cases) {
        Sender sender;
        ConfirmationSession session;
        constexpr int64_t ack = 123456;
        if (sender.Send(c.script[0] != '!')) assert(session.Begin(ack, c.baseline));
        int64_t now = ack;
        unsigned reads = 0;
        while (session.result() == Result::Pending) {
            const auto action = session.TakeDecision(now);
            if (action == Decision::Terminal) break;
            if (action == Decision::Wait) {
                assert(session.due() > now);
                now = session.due() + (reads ? 0 : c.overshoot_ms * 1000);
                continue;
            }
            assert(action == Decision::Read && reads < c.starts_ms.size());
            assert(now == ack + c.starts_ms[reads] * 1000);
            assert(session.TakeDecision(now) == Decision::Rejected);
            const char event = c.script[reads++];
            assert(event);
            if (reads == 1) now += c.first_duration_ms * 1000;
            session.Observe(now, event == 'T' ? ReadStatus::Transport :
                event == 'W' ? ReadStatus::Disconnected :
                event == 'R' ? ReadStatus::Refused : ReadStatus::Success,
                session.Fresh(event == 'S' ? 60 : 0), event == 'M' || event == 'S');
        }
        assert(session.result() == c.expected && reads == c.starts_ms.size());
        assert(sender.writes == 1 && session.count() == reads);
        replayed += sender.writes - 1;
    }
    ConfirmationSession invalid;
    assert(!invalid.Begin(INT64_MAX - 14999999, false));
    for (auto outcome : {Inventory::Transport, Inventory::MissingSelection}) {
        assert(StartupDelayMs(1, outcome) == 1000);
        assert(StartupDelayMs(2, outcome) == 2000);
        assert(!StartupDelayMs(3, outcome));
    }
    for (auto outcome : {Inventory::Empty, Inventory::Selected, Inventory::Fatal})
        assert(!StartupDelayMs(1, outcome));
    assert(RecoveryReadValid(0,true,true,1,0,0,1));
    assert(RecoveryReadValid(1,false,false,1,0,0,0));
    assert(!RecoveryReadValid(1,false,false,2,0,0,0));
    assert(RecoveryReadValid(2,true,true,1,1,1,0));
    assert(RecoveryReadValid(3,true,true,1,0,0,1));
    std::printf("STAGE_D_AUTOMATED_GATE scenarios=%zu writes_replayed=%u result=PASS\n",
                sizeof cases / sizeof *cases, replayed);
}
