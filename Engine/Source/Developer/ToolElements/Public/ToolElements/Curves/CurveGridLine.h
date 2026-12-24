#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 곡선 화면의 격자 선 하나다(BuildCurveGridLines).
struct CurveGridLine {
    double value = 0;
    // 큰 선이면 참이다. 큰 선에만 글자를 단다.
    bool major = false;
};

} // namespace rocks::ui
