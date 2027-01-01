#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 지켜본 시계의 시각이다(NetWatchedClock, Docs/Design/GameNetworking 7.54절). 상대의 답이나 자기
// 쪽의 진행을 기다리는 시한은 이것으로 시작을 적고 견준다. 보통 시각(uint64 ns)과 섞이면 멈춘
// 시간이 시한에 들어가므로 타입을 나눴다. 같은 시계에서 얻은 것끼리만 견준다.
class NetWatchedTime {
public:
    constexpr NetWatchedTime() noexcept = default;

    explicit constexpr NetWatchedTime(uint64 watchedNs) noexcept : watchedNs_(watchedNs) {
    }

    // start 뒤로 지켜본 ns다. start가 더 늦으면 0이다.
    constexpr uint64 NsSince(NetWatchedTime start) const noexcept {
        return watchedNs_ > start.watchedNs_ ? watchedNs_ - start.watchedNs_ : 0;
    }

    // 둘 가운데 늦은 것이다.
    constexpr NetWatchedTime Later(NetWatchedTime other) const noexcept {
        return watchedNs_ > other.watchedNs_ ? *this : other;
    }

    friend constexpr bool operator==(NetWatchedTime, NetWatchedTime) noexcept = default;

private:
    uint64 watchedNs_ = 0;
};

} // namespace rocks::net
