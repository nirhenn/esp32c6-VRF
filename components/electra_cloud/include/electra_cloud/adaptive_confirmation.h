#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

namespace electra_cloud {

enum class Decision { Wait, Read, Terminal, Rejected };
enum class Result { Pending, Confirmed, Indeterminate, Error };
enum class ReadStatus { Success, Transport, Refused, Disconnected };

class ConfirmationSession {
public:
    bool Begin(int64_t ack, bool matches)
    {
        *this = {};
        if (ack < 0 || ack > std::numeric_limits<int64_t>::max() - 15000000)
            return false;
        ack_ = ack;
        deadline_ = ack + 15000000;
        needs_transition_ = matches;
        result_ = Result::Pending;
        return true;
    }

    Decision TakeDecision(int64_t now)
    {
        if (result_ != Result::Pending) return Decision::Terminal;
        if (inflight_) return Decision::Rejected;
        if (now < last_finish_) return Stop(Result::Error);
        if (now >= deadline_ || (count_ && deadline_ - start_ <= 1500000))
            return Stop(Result::Indeterminate);
        constexpr int64_t offsets[] = {1000000, 3500000, 7500000, 12000000};
        due_ = ack_ + offsets[count_];
        if (count_) due_ = std::max(due_, start_ + 1500000);
        if (now < due_) return Decision::Wait;
        start_ = now;
        inflight_ = true;
        ++count_;
        return Decision::Read;
    }

    void Observe(int64_t finish, ReadStatus status, bool fresh, bool matches)
    {
        if (!inflight_ || finish < start_) {
            Stop(Result::Error);
            return;
        }
        inflight_ = false;
        last_finish_ = finish;
        if (status != ReadStatus::Success || finish > deadline_) {
            Stop(Result::Indeterminate);
        } else if (fresh && matches && !needs_transition_) {
            Stop(Result::Confirmed);
        } else {
            // A matching baseline needs a fresh departure before a return.
            if (fresh && !matches) needs_transition_ = false;
            if (count_ == 4 || finish == deadline_) Stop(Result::Indeterminate);
        }
    }

    bool Fresh(int age_seconds) const
    {
        // Use request start to exclude response transit and whole-second rounding.
        return age_seconds >= 0 && age_seconds <= 60 &&
               start_ - ack_ >= (age_seconds + 1) * 1000000LL;
    }
    Result result() const { return result_; }
    int64_t due() const { return due_; }
    unsigned count() const { return count_; }

private:
    Decision Stop(Result result)
    {
        inflight_ = false;
        result_ = result;
        return Decision::Terminal;
    }
    int64_t ack_ = 0, deadline_ = 0, start_ = 0, last_finish_ = 0, due_ = 0;
    unsigned count_ = 0;
    bool inflight_ = false, needs_transition_ = false;
    Result result_ = Result::Error;
};

enum class Inventory { Transport, MissingSelection, Empty, Selected, Fatal };

inline unsigned StartupDelayMs(unsigned attempt, Inventory inventory)
{
    if (inventory != Inventory::Transport && inventory != Inventory::MissingSelection)
        return 0;
    return attempt == 1 ? 1000 : attempt == 2 ? 2000 : 0;
}

inline bool RecoveryReadValid(unsigned step, bool online, bool success,
                              unsigned requests, unsigned connections,
                              unsigned reconnects, unsigned reuses)
{
    if (requests != 1 || online != (step != 1) || success != online) return false;
    switch (step) {
        case 0: return connections + reuses == 1 && reconnects == 0;
        case 1: return connections == 0 && reconnects == 0 && reuses == 0;
        case 2: return connections == 1 && reconnects == 1 && reuses == 0;
        case 3: return connections == 0 && reconnects == 0 && reuses == 1;
        default: return false;
    }
}

}  // namespace electra_cloud
