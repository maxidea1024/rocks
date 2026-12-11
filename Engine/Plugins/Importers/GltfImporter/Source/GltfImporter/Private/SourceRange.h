#pragma once

#include <Base/Types.h>

namespace rocks::mesh_import {

// 외부 원본의 첫 요소 위치·개수·간격·요소 크기가 byte 범위 안에 드는지 검사한다.
// 곱셈이나 덧셈을 먼저 하지 않아 손상된 크기가 정수 범위를 넘어도 잘못 통과하지 않는다.
inline bool SourceRangeFits(usize offset, usize count, usize stride, usize elementBytes,
                            usize availableBytes) noexcept {
    if (offset > availableBytes) {
        return false;
    }

    if (count == 0) {
        return true;
    }

    const usize remaining = availableBytes - offset;
    if (elementBytes > remaining) {
        return false;
    }

    if (count == 1 || stride == 0) {
        return true;
    }

    return count - 1 <= (remaining - elementBytes) / stride;
}

} // namespace rocks::mesh_import
