#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>

#include "ClothCcdHit.h"
#include "ClothCollisionShape.h"
#include "ClothConvexBuilder.h"

// 천 CCD 충돌의 가장 가까운 교차 식이다(Docs/Design/ClothSimulation 11.6.3–11.6.8절 — UE
// FImplicitObject::FindClosestIntersection과 형상별 본체).
namespace rocks::cloth_solver {

// 형상 공간 선분 start → end가 두께 thickness만큼 부푼 형상과 처음 만나는 점을 point에 두고 참을
// 돌려준다. 만나지 않으면 거짓이고 point는 그대로다.
//
// - convex: convex 형상이면 그 자료(천 convex 목록의 shape.convex번), 다른 형상은 null이다.
// - hits: convex 평면 교차 후보를 담는 작업 배열이다. 용량이 convex 평면 수 이상이어야 한다(계약 —
//   안에서 늘리지 않는다). 다른 형상은 쓰지 않는다.
//
// 사용 예:
//   Vec3d contact;
//   if (ClothCollisionIntersect(shape, start, end, thickness, convex, hits, contact)) { ... }
bool ClothCollisionIntersect(const ClothCollisionShape& shape, const Vec3d& start, const Vec3d& end,
                             double thickness, const cloth_convex::ClothConvexFaces* convex,
                             Array<ClothCcdHit>& hits, Vec3d& point) noexcept;

} // namespace rocks::cloth_solver
