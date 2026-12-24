#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 곡선 여럿을 한 화면에 놓는 방식이다(Docs/Design/UiToolkit 53.12.5절 규칙 4 — UE
// ECurveEditorViewID).
enum class CurveViewMode : uint8 {
    // 모두 같은 값 축에 겹쳐 그린다.
    Absolute,
    // 곡선마다 자기 값 범위를 0–1로 맞춰 겹쳐 그린다. 크기가 다른 곡선의 모양을 비교한다.
    Normalized,
    // 곡선마다 가로 칸 하나를 준다. 칸 아래가 최솟값, 위가 최댓값이고 시간 축만 함께 쓴다.
    Stacked,
};

} // namespace rocks::ui
