#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 곡선을 뒤집는 방향이다(CurveView::FlipCurves — UE ECurveFlipDirection).
enum class CurveFlipDirection : uint8 {
    // 시간을 뒤집는다(왼쪽과 오른쪽이 바뀐다).
    Horizontal,
    // 값을 뒤집는다(위와 아래가 바뀐다).
    Vertical,
};

} // namespace rocks::ui
