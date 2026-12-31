#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <MeshTools/Collision/CollisionEditing.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <SkeletonView/MeshWire.h>

// 정적 메시 viewport가 그리는 단순 충돌의 선이다(Docs/Design/MeshEditor 16.6절 3 — UE PhysDrawing).
namespace rocks::editor {

// 단순 충돌의 형상 하나다. hull은 convex 형상의 점과 삼각형이고 다른 종류는 보지 않는다. 없는
// 형상이면 아무것도 더하지 않는다.
//
// 사용 예:
//   Array<MeshWireLine> lines(allocator);
//   (void)AppendCollisionShapeWire(collision, {SimpleCollisionShapeKind::Box, 0}, nullptr, lines);
Result<void> AppendCollisionShapeWire(const SimpleCollision& collision,
                                      const CollisionShapeRef& shape, const ConvexGeometry* hull,
                                      Array<MeshWireLine>& out) noexcept;

} // namespace rocks::editor
