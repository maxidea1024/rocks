#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

// CubicBezierTessellate의 기본 최대 분할 단계다(UE UE::CubicBezier::Tessellate MaxLevel 6).
inline constexpr int32 CubicBezierMaxTessellateLevel = 6;
// 받는 최대 분할 단계 상한이다. 재귀 깊이와 구간당 점 수(2^limit)를 묶는다(UE는 상한이 없다).
inline constexpr int32 CubicBezierTessellateLevelLimit = 20;

// 3차 Bezier 곡선(p0, p1, p2, p3)을 직선 조각으로 펴서 조각 끝점들을 out 뒤에 붙인다(UE
// UE::CubicBezier::Tessellate — Docs/Design/EngineRuntime 42.4.3절). 첫 점 p0은 넣지 않는다(이어진
// 곡선을 펼 때 앞 곡선의 끝점과 겹치지 않게). 마지막에 붙는 점은 언제나 p3이다.
//
// 각 단계에서 순서대로: 단계 ≥ maxLevel이면 p3, |p3 − p0| 성분이 모두 1e-4 이하면(퇴화) p3, p1·p2의
// p0–p3 직선까지 거리 제곱이 둘 다 tolerance² 미만이면 p3, 아니면 반으로 나눠(de Casteljau) 앞
// 절반·뒤 절반 차례로 편다. 그래서 한 번에 붙는 점은 1개 이상 2^maxLevel개 이하다.
//
// 사용 예(Hermite spline 구간 a → b, 접선은 Bezier의 3배):
//   (void)points.TryPushBack(a.position);
//   auto added = CubicBezierTessellate(points, a.position, a.position + a.leave / 3.0,
//                                      b.position - b.arrive / 3.0, b.position, 250.0);
//
// 인자: tolerance는 조절점이 직선에서 벗어날 수 있는 거리(같은 단위 — 유한 ≥ 0)이고, maxLevel은
// 최대 분할 단계(0..CubicBezierTessellateLevelLimit — 0이면 p3 하나)다.
// 오류: InvalidArgument(비유한 점·tolerance, 음수 tolerance, 범위 밖 maxLevel), OutOfMemory(out은
// 부르기 전 크기로 돌아간다).
ROCKS_CORE_API Result<void>
CubicBezierTessellate(Array<Vec3d>& out, const Vec3d& p0, const Vec3d& p1, const Vec3d& p2,
                      const Vec3d& p3, double tolerance,
                      int32 maxLevel = CubicBezierMaxTessellateLevel) noexcept;

} // namespace rocks
