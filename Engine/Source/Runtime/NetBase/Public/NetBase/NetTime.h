#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 네트워킹 설정의 시간은 모두 ms다(Docs/Design/GameNetworking 2.9절). 재는 시각과 RTT는 1 ms보다
// 짧은 값이 있어 ns다. 둘을 잇는 곳은 이 함수뿐이다.
constexpr uint64 NetMsToNs(uint32 milliseconds) noexcept {
    return uint64{milliseconds} * 1'000'000;
}

// 초로 받는 CVar를 설정으로 옮긴다. seconds는 음수가 아니다.
constexpr uint32 NetSecondsToMs(float seconds) noexcept {
    return static_cast<uint32>(static_cast<double>(seconds) * 1'000.0 + 0.5);
}

} // namespace rocks::net
