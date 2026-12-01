#pragma once

#include <UiCore/DrawBatch.h>

// 선·삼각형 기록을 정점·index로 만든다(Docs/Design/UiToolkit 30.2절 — UE FLineBuilder,
// ElementBatcher.cpp 2157–2490). DrawBatch만 쓴다.
namespace rocks::ui::detail {

// 안티에일리어싱 필터 반경(창 px)이다(UE FilterRadius 1).
inline constexpr float LineFilterRadius = 1.0f;
// 마이터로 잇는 꺾임 한도다(UE MiterAngleLimit 90 − KINDA_SMALL_NUMBER, AngleCosineLimit =
// DegreesToRadians((180 − 한도)/2) ≈ 0.785 — UE는 이 라디안 값을 코사인과 비교한다).
inline constexpr float LineMiterAngleLimitDegrees = 89.99f;

// 기록 변환의 균등 배율(√|det|)이다. 0이면 그리지 않는다.
float LineTransformScale(const AffineTransform2D& transform) noexcept;

// 안티에일리어싱 선의 안쪽 필터 경계(UE InsideFilterU)다: (반두께 − 필터) / (반두께 + 필터), 창 px.
float LineInsideFilterU(float thickness, float scale) noexcept;

// 선 기록을 정점·index로 붙인다. 안티에일리어싱이면 UE 규칙(마이터·나눔 세 조건·캡, uv = (u, v)),
// 아니면 선분마다 사각형이다. 점선은 대시마다 나눠 각각 만든다. 정점 위치는 창 좌표다.
Result<void> AppendLineGeometry(const PaintBox& box, Span<const PaintPoint> points,
                                Array<DrawVertex>& vertices, Array<uint32>& indices) noexcept;

// 삼각형 기록을 정점·index로 붙인다(uv 0, 단색).
Result<void> AppendMeshGeometry(const PaintBox& box, Span<const PaintPoint> points,
                                Array<DrawVertex>& vertices, Array<uint32>& indices) noexcept;

} // namespace rocks::ui::detail
