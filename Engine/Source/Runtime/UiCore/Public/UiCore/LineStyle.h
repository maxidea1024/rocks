#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>

namespace rocks::ui {

// 점선이 되는 최소 대시 길이(로컬 단위)다(UE: 1보다 작으면 실선).
inline constexpr float LineMinDashLength = 1.0f;

// 선 하나의 모양이다(Docs/Design/UiToolkit 30.2절 — UE FSlateDrawElement::MakeLines 인자).
//
// 사용 예:
//   const Vec2 points[] = {{0, 0}, {40, 20}, {80, 0}};
//   (void)list.TryAddLines(geometry, points, {.color = accent, .thickness = 2, .antialias = true},
//                          layer);
struct LineStyle {
    LinearColor color{1, 1, 1, 1};
    // 점별 색이다(비우면 모두 color — 있으면 점 수와 같아야 하고 color와 곱한다).
    Span<const LinearColor> pointColors{};
    // 로컬 단위 두께다(창 px 두께 = 두께 × geometry 변환의 균등 배율).
    float thickness = 1.0f;
    // 가장자리를 필터 반경 1 px로 부드럽게 그린다(UE bAntialias).
    bool antialias = true;
    // 점선 대시 길이(로컬 단위 — 대시와 틈이 같은 길이)다. 1보다 작으면 실선이다(UE와 같다).
    float dashLength = 0.0f;
    // 점선 시작 오프셋(로컬 단위)이다.
    float dashOffset = 0.0f;
};

} // namespace rocks::ui
