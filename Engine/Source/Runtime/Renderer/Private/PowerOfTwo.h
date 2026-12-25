#pragma once

#include <Base/Types.h>
#include <Platform/PlatformMath.h>

namespace rocks::render {

// 2의 거듭제곱 지수(내림)다. 0이면 0이다.
inline uint32 FloorLog2(uint32 value) noexcept {
    return value <= 1 ? 0u : 31u - platform::PlatformMath::CountLeadingZeros32(value);
}

// 2의 거듭제곱으로 올린 값이다(1 이상). value는 2^31 이하다.
inline uint32 RoundUpToPowerOfTwo(uint32 value) noexcept {
    return value <= 1 ? 1u : 1u << (FloorLog2(value - 1) + 1);
}

} // namespace rocks::render
