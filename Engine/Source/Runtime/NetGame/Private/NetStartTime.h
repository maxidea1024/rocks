#pragma once

#include <Base/Types.h>

// 접속이 시작하기까지의 시각을 재는 두 쪽(NetClientStart·NetServerStart)이 함께 쓴다.
namespace rocks::net {

// 시각 0은 "아직"이다.
constexpr uint64 KeepNonZero(uint64 nowNs) noexcept {
    return nowNs != 0 ? nowNs : 1;
}

// 둘 가운데 하나가 아직이면 0이다.
constexpr double MsBetween(uint64 fromNs, uint64 toNs) noexcept {
    return fromNs != 0 && toNs > fromNs ? static_cast<double>(toNs - fromNs) * 1e-6 : 0.0;
}

} // namespace rocks::net
