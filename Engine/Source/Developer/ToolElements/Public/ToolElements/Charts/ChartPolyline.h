#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>

namespace rocks::ui {

// 줄인 꺾은선이다(Docs/Design/UiToolkit 30.3절). 점은 차트 화소(x 오른쪽, y 아래)이고, starts는
// 끊긴 묶음마다 첫 점 번호다(각 묶음이 선 기록 하나).
struct ChartPolyline {
    explicit ChartPolyline(Allocator& allocator) noexcept : points(allocator), starts(allocator) {
    }

    void Clear() noexcept {
        points.Clear();
        starts.Clear();
    }

    Array<Vec2> points;
    Array<uint32> starts;
};

} // namespace rocks::ui
