#pragma once

#include <Core/Math/Shapes.h>

namespace rocks::navigation {

// 레벨 데이터가 경계 상자를 적는 순서다. 최솟값을 먼저, 이어 최댓값을 x, y, z 차례로 견준다. 둘 다
// 거짓이면 같은 상자다.
//
// 예: algo::Sort(boxes.View(), &BoxComesBefore);
inline bool BoxComesBefore(const Box<double>& a, const Box<double>& b) noexcept {
    const double left[6] = {a.min.x, a.min.y, a.min.z, a.max.x, a.max.y, a.max.z};
    const double right[6] = {b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z};
    for (int i = 0; i < 6; ++i) {
        if (left[i] != right[i]) {
            return left[i] < right[i];
        }
    }

    return false;
}

} // namespace rocks::navigation
