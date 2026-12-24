#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks::ui {

// 그릴 때 곡선과 선분의 허용 거리(창 px)다.
inline constexpr float SplineFlatnessPixels = 0.25f;
// 반으로 나누는 깊이 상한이다(선분 256개).
inline constexpr int32 MaxSplineSubdivisionDepth = 8;

// 3차 Bezier 곡선이다(Docs/Design/UiToolkit 53.12.3절 — UE FSlateDrawElement::
// MakeCubicBezierSpline). points[0]이 시작, points[3]이 끝, 가운데 둘이 제어점이다.
//
// 사용 예:
//   const CubicSpline wire{{{0, 0}, {40, 0}, {60, 80}, {100, 80}}};
//   (void)list.TryAddSpline(geometry, wire, {.color = accent, .thickness = 2}, layer);
struct ROCKS_UICORE_API CubicSpline {
    Vec2 points[4]{};

    // 두 끝점과 접선(Hermite — UE MakeSpline의 StartDir·EndDir)으로 만든다.
    static CubicSpline FromTangents(Vec2 start, Vec2 startTangent, Vec2 end,
                                    Vec2 endTangent) noexcept;
    bool IsFinite() const noexcept;
    // 곡선 위 t(0–1) 점이다.
    Vec2 Evaluate(float t) const noexcept;
};

// 곡선을 선분 점 목록으로 바꾼다(첫 점은 시작, 끝 점은 끝). 제어점이 현에서 tolerance 안이 될
// 때까지 반으로 나누고 깊이는 MaxSplineSubdivisionDepth까지다. out은 비우고 채운다.
// 오류: 비유한 점이나 0 이하·비유한 tolerance는 InvalidArgument, 할당 실패(out은 비워진 채일 수
// 있다).
ROCKS_UICORE_API Result<void> FlattenCubicSpline(const CubicSpline& spline, float tolerance,
                                                 Array<Vec2>& out) noexcept;

} // namespace rocks::ui
