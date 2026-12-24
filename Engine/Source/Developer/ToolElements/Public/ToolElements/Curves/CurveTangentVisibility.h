#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 접선 손잡이를 보일 키를 고르는 규칙이다(Docs/Design/UiToolkit 53.12.5절 — UE
// ECurveEditorTangentVisibility).
enum class CurveTangentVisibility : uint8 {
    // 모든 키다.
    All,
    // 접선을 직접 정한 키(사용자·꺾기)만이다.
    User,
    // 고른 키만이다(기본).
    Selected,
    // 보이지 않는다.
    None,
};

} // namespace rocks::ui
