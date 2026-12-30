#include "../StateTreeLog.h"

#include <Core/Math/MathUtility.h>
#include <StateTree/Execution/StateTreeScheduledTickRequests.h>

// 일정 tick 값과 노드의 요청 목록이다(Docs/Design/StateTree 9.13절).
namespace rocks {

StateTreeScheduledTick StateTreeScheduledTick::After(float seconds,
                                                     StateTreeTickReason reason) noexcept {
    if (!math::IsFinite(seconds) || seconds < 0.0f) {
        Log::Error(LogStateTree,
                   "Scheduled tick time {Value} has to be finite and not negative. The tree runs "
                   "in the next frame",
                   seconds);
        return NextFrame(reason);
    }

    if (seconds == 0.0f) {
        return NextFrame(reason);
    }

    return StateTreeScheduledTick(Kind::After, seconds, reason);
}

Result<StateTreeScheduledTickHandle>
StateTreeScheduledTickRequests::Add(StateTreeScheduledTick tick) noexcept {
    using Added = Result<StateTreeScheduledTickHandle>;
    // 0은 빈 handle이고, 한 바퀴 돈 번호는 살아 있는 요청과 겹치지 않게 건너뛴다.
    StateTreeScheduledTickHandle handle{lastHandle_};
    do {
        ++handle.value;
    } while (!handle.IsValid() || Find(handle) != requests_.Size());

    auto pushed = requests_.TryPushBack(Request{handle, WithRequestReason(tick)});
    if (!pushed) {
        return Added::Failure(pushed.Error());
    }

    lastHandle_ = handle.value;
    UpdateBest();
    return Added::Success(handle);
}

bool StateTreeScheduledTickRequests::Update(StateTreeScheduledTickHandle handle,
                                            StateTreeScheduledTick tick) noexcept {
    const usize index = Find(handle);
    if (index == requests_.Size()) {
        return false;
    }

    requests_[index].tick = WithRequestReason(tick);
    UpdateBest();
    return true;
}

bool StateTreeScheduledTickRequests::Remove(StateTreeScheduledTickHandle handle) noexcept {
    const usize index = Find(handle);
    if (index == requests_.Size()) {
        return false;
    }

    static_cast<void>(requests_.TryRemoveAt(index, 1));
    UpdateBest();
    return true;
}

void StateTreeScheduledTickRequests::Clear() noexcept {
    requests_.Empty();
    best_ = StateTreeScheduledTick::Sleeping();
}

StateTreeScheduledTick
StateTreeScheduledTickRequests::WithRequestReason(const StateTreeScheduledTick& tick) noexcept {
    return tick.IsSleep() || tick.Reason() != StateTreeTickReason::None
               ? tick
               : tick.WithReason(StateTreeTickReason::ScheduledTickRequest);
}

usize StateTreeScheduledTickRequests::Find(StateTreeScheduledTickHandle handle) const noexcept {
    for (usize index = 0; index < requests_.Size(); ++index) {
        if (requests_[index].handle == handle) {
            return index;
        }
    }

    return requests_.Size();
}

void StateTreeScheduledTickRequests::UpdateBest() noexcept {
    StateTreeScheduledTick best;
    for (const Request& request : requests_) {
        const StateTreeScheduledTick& tick = request.tick;
        if (tick.IsEveryFrame()) {
            best_ = tick;
            return;
        }

        const bool sooner =
            tick.IsNextFrame()
                ? !best.IsNextFrame()
                : tick.IsAfter() &&
                      (best.IsSleep() || (best.IsAfter() && tick.Seconds() < best.Seconds()));
        if (sooner) {
            best = tick;
        }
    }

    best_ = best;
}

} // namespace rocks
