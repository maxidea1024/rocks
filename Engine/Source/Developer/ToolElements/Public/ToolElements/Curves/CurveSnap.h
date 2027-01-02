#pragma once

#include <Core/Math/MathUtility.h>

namespace rocks::ui {

// 키를 옮길 때 맞추는 간격이다(Docs/Design/UiToolkit 53.12.4절 규칙 3). 0이면 맞추지 않는다.
struct CurveSnap {
    double time = 0;
    double value = 0;
    // 값 눈금이 지나는 값이다. 곡선마다 맞춘 화면의 격자는 0을 지나지 않을 수 있다.
    double valueOrigin = 0;

    double ApplyValue(double at) const noexcept {
        return valueOrigin + Apply(at - valueOrigin, value);
    }

    static double Apply(double at, double interval) noexcept {
        return interval > 0 ? math::Round(at / interval) * interval : at;
    }
};

} // namespace rocks::ui
