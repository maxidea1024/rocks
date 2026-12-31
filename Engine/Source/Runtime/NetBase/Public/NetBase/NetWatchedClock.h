#pragma once

#include <NetBase/NetWatchedTime.h>

namespace rocks::net {

// 멈춰 있던 시간을 세지 않는 시계다(Docs/Design/GameNetworking 7.54절). 갱신과 갱신 사이가 길면
// 그동안 이쪽이 멈춰 있던 것이므로 한 번에 MaxStepNs까지만 간다. 기다리는 것을 볼 기회가 있을
// 때마다 갱신하고, 그 값으로 시한을 견준다.
//
// 사용 예:
//   clock.Update(nowNs);                                   // 자기 차례마다
//   call.heldAt = clock.At(nowNs);                         // 기다리기 시작했다
//   if (clock.Now().NsSince(call.heldAt) >= limitNs) {...} // 갱신한 뒤에 본다
//
// 상대의 답을 기다리는 시한은 끝점의 것을 쓴다(NetEndpoint::Watched).
class NetWatchedClock {
public:
    // 이보다 드물게 갱신하면 그만큼 느리게 간다.
    static constexpr uint64 MaxStepNs = 250'000'000;

    // 앞의 갱신에서 지난 만큼, 많아야 maxStepNs만 간다. 처음 부른 때부터 센다. 시각이 뒤로 가면
    // 아무것도 하지 않는다.
    constexpr void Update(uint64 nowNs, uint64 maxStepNs = MaxStepNs) noexcept {
        watchedNs_ += StepTo(nowNs, maxStepNs);
        updatedNs_ = !isStarted_ || nowNs > updatedNs_ ? nowNs : updatedNs_;
        isStarted_ = true;
    }

    // 마지막 갱신의 값이다. 시한을 견줄 때 쓴다.
    constexpr NetWatchedTime Now() const noexcept {
        return NetWatchedTime(watchedNs_);
    }

    // nowNs에 갱신했다면 되었을 값이다. 갱신과 갱신 사이에 기다리기 시작한 것을 적을 때만 쓴다.
    // 이것으로 시한을 견주면 와 있는 답을 읽기 앞에 끝낸다.
    constexpr NetWatchedTime At(uint64 nowNs) const noexcept {
        return NetWatchedTime(watchedNs_ + StepTo(nowNs, MaxStepNs));
    }

private:
    constexpr uint64 StepTo(uint64 nowNs, uint64 maxStepNs) const noexcept {
        const uint64 passed = isStarted_ && nowNs > updatedNs_ ? nowNs - updatedNs_ : 0;
        return passed < maxStepNs ? passed : maxStepNs;
    }

    uint64 updatedNs_ = 0;
    uint64 watchedNs_ = 0;
    bool isStarted_ = false;
};

} // namespace rocks::net
