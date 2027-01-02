#pragma once

#include <Curves/TangentCurve.h>

namespace rocks {

// 빈 curve를 (0, first)에서 (1, last)로 가는 직선으로 만든다. 할당에 실패하면 비워 둔다.
inline void SetFoliageLine(TangentCurve& curve, float first, float last) noexcept {
    if (!curve.TryAddKey(0.0f, first) || !curve.TryAddKey(1.0f, last)) {
        curve.Reset();
    }
}

} // namespace rocks
