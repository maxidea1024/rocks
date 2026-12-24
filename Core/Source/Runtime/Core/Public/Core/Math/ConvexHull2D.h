#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks {

// points의 2D 볼록 껍질 꼭짓점 번호를 out에 쓴다(Jarvis march — UE
// ConvexHull2D::ComputeConvexHullLegacy2, Docs/Design/Plume 10.13.2절). 시작점은 X가 가장 작고
// 같으면 Y가 작은 첫 점이고, 차례는 UE와 같다. 일직선 위 중간 점은 넣지 않을 수도 있다(UE와
// 같은 판정 — 행렬식 < 0만 바꾼다). out의 이전 내용은 지운다.
//
// 사용 예(Plume cutout 굽기 — 불투명 texel 후보 점의 껍질):
//   Array<int32> hull(allocator);
//   if (auto computed = ComputeConvexHull2D(points.View(), hull); !computed) { ... }
//   if (hull.Size() >= 3) { /* 다각형 맞추기 */ }
//
// 점은 유한하다고 전제한다(NaN이면 UE와 시작점이 다를 수 있다).
//
// 오류: 꼭짓점 수가 점 수를 넘으면(시작점이 0번이 아닌 일직선 — 행 우선 반대각선 같은 입력에서
// 시작점으로 돌아오지 않음, UE는 멈춘다 — PUD209) InvalidArgument, 할당 실패 OutOfMemory. 실패하면
// out은 빈다. 점이 없으면 out은 빈 채로 성공이다.
ROCKS_CORE_API Result<void> ComputeConvexHull2D(Span<const Vec2d> points,
                                                Array<int32>& out) noexcept;

} // namespace rocks
