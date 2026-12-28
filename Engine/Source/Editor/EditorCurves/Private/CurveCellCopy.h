#pragma once

#include <Curves/TangentCurve.h>

namespace rocks::editor {

// CurveCellSource가 쥐는 곡선이다. 곡선을 빌리는 기반(TangentCurveSource)보다 먼저 만들어지도록
// 기반 하나로 둔다.
struct CurveCellCopy {
    explicit CurveCellCopy(Allocator& allocator) noexcept : curve(allocator) {
    }

    TangentCurve curve;
};

} // namespace rocks::editor
