#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Text/String.h>
#include <Curves/TangentCurve.h>
#include <ToolElements/Curves/CurveKeyRef.h>

namespace rocks::ui {

// 보관한 곡선 하나다(Docs/Design/UiToolkit 53.12.11절 규칙 7 — UE IBufferedCurveModel).
struct BufferedCurve {
    explicit BufferedCurve(Allocator& allocator) noexcept
        : name(allocator), curve(allocator), points(allocator) {
    }

    // 곡선을 다시 찾는 이름이다.
    String name;
    TangentCurve curve;
    // 같은 이름으로 화면에 있는 곡선이다. 그 곡선과 함께 보인다.
    CurveId shownWith = CurveId::None;
    // 보이는 범위의 꺾은선(화면 로컬 픽셀)이다. 비어 있으면 그리지 않는다.
    Array<Vec2> points;
};

} // namespace rocks::ui
