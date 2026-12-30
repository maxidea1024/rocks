#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// value보다 작지 않은 가장 작은 2의 거듭제곱이다. value는 1 이상 2^31 이하다.
constexpr uint32 RoundUpToPowerOfTwo(uint32 value) noexcept {
    uint32 out = 1;
    while (out < value) {
        out *= 2;
    }

    return out;
}

} // namespace rocks::ignis
