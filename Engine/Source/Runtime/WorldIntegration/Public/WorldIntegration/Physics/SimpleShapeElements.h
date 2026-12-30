#pragma once

#include <PhysicsAssets/SimpleCollision.h>
#include <World/Physics/BodyShapeElement.h>

namespace rocks {

// 단순 충돌 형상 하나를 body 형상 원소로 바꾼다(UE CreateGeometry — Docs/Design/PhysicsModule
// 7.1.26절). 원소의 자리와 크기는 형상의 좌표계 그대로다. 볼록 형상은 점을 어디서 얻는지가 쓰는
// 곳마다 달라 여기에 없다.
//
// shape는 IsValidCollisionShape를 지킨 값이어야 한다. 아니면 물리가 body를 거부한다.
//
// 사용 예:
//   for (const CollisionBox& box : collision.boxes) {
//       if (auto added = elements.TryPushBack(MakeBodyShapeElement(box)); !added) {
//           return added;
//       }
//   }
ROCKS_WORLDINTEGRATION_API BodyShapeElement
MakeBodyShapeElement(const CollisionSphere& shape) noexcept;
ROCKS_WORLDINTEGRATION_API BodyShapeElement
MakeBodyShapeElement(const CollisionBox& shape) noexcept;
ROCKS_WORLDINTEGRATION_API BodyShapeElement
MakeBodyShapeElement(const CollisionCapsule& shape) noexcept;
ROCKS_WORLDINTEGRATION_API BodyShapeElement
MakeBodyShapeElement(const CollisionTaperedCapsule& shape) noexcept;
ROCKS_WORLDINTEGRATION_API BodyShapeElement
MakeBodyShapeElement(const CollisionCylinder& shape) noexcept;

} // namespace rocks
