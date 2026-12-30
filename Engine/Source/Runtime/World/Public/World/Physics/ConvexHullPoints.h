#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// hull을 만드는 최소 점 수다(부피가 있는 hull — 메시 CollisionConvexMinVertices와 같다).
inline constexpr usize ConvexHullMinPoints = 4;

// convex 원소의 점이다(Docs/Design/PhysicsModule 7.1.27절 — UE FKConvexElem VertexData). 원소 공간
// cm이고 물리가 점에서 hull을 만든다(4개 이상, 평면이 아닌 점). 만든 뒤 바꾸지 않는다: 물리
// 장면이 body 다시 만들기(weld·scale 변경)에 원소 사본을 들고 있으므로 BodyShapeElement가
// SharedPtr로 나눠 쥔다.
//
// 사용 예:
//   auto points = SharedPtr<ConvexHullPoints>::TryMake(allocator, allocator);
//   for (const Vec3d& p : corners) { points.Value()->points.TryPushBack(p); }
//   geometry.Add(BodyShapeElement::Convex(Move(points.Value())));
struct ConvexHullPoints {
    explicit ConvexHullPoints(Allocator& allocator) noexcept : points(allocator) {
    }

    Array<Vec3d> points;
};

} // namespace rocks
