#pragma once

#include <Core/Math/Vector4.h>
#include <UiCore/Styles/GlassStyle.h>

namespace rocks::ui {

// 유리 기록 하나의 값이다(PaintList 유리 풀 — Docs/Design/UiToolkit 43.5절 1). 모양 크기는 기록
// geometry의 크기이고, cornerRadius는 모서리 반경(왼쪽 위부터 시계 방향, 지역 단위)이다. opacity는
// 상속 불투명도를 곱한 효과 세기다(0 = 원본 그대로).
struct GlassPaint {
    Vec4 cornerRadius{};
    GlassStyle style{};
    float opacity = 1.0f;
    bool operator==(const GlassPaint&) const noexcept = default;
};

} // namespace rocks::ui
