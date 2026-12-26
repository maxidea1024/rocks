#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <ProceduralMesh/ProceduralCollisionConvex.h>
#include <World/Physics/BodyShapeElement.h>

namespace rocks {

// 편집 메시의 단순 충돌 형상들이다(UE FKAggregateGeom — Docs/Design/DynamicMesh 6.5절). 자리와
// 크기는 컴포넌트 공간 cm다. 정적 메시의 단순 충돌(SimpleCollision)과 형상이 같고 볼록체만 다르다:
// 거기서는 점이 에셋의 bulk에 있고, 여기서는 값 안에 있다.
//
// 사용 예:
//   DynamicMeshSimpleCollision shapes(allocator);
//   CollisionBox box;
//   box.size = Vec3d(100.0, 50.0, 20.0);
//   if (auto added = shapes.boxes.TryPushBack(box); !added) {
//       return added;
//   }
//   return component.SetSimpleCollision(shapes);
ROCKS_STRUCT()
struct DynamicMeshSimpleCollision {
    ROCKS_GENERATED_BODY()

    // body 하나의 원소 상한에서 메시의 삼각형 몫 하나를 뺀 값이다.
    static constexpr usize MaxShapes = BodyGeometryMaxElements - 1;

    explicit DynamicMeshSimpleCollision(Allocator& allocator) noexcept
        : spheres(allocator), boxes(allocator), capsules(allocator), taperedCapsules(allocator),
          cylinders(allocator), convexes(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Collision", ElementTitle = "name")
    Array<CollisionSphere> spheres;
    ROCKS_PROPERTY(Edit, Category = "Collision", ElementTitle = "name")
    Array<CollisionBox> boxes;
    ROCKS_PROPERTY(Edit, Category = "Collision", ElementTitle = "name")
    Array<CollisionCapsule> capsules;
    ROCKS_PROPERTY(Edit, Category = "Collision", ElementTitle = "name")
    Array<CollisionTaperedCapsule> taperedCapsules;
    ROCKS_PROPERTY(Edit, Category = "Collision", ElementTitle = "name")
    Array<CollisionCylinder> cylinders;
    ROCKS_PROPERTY(Edit, Category = "Collision")
    Array<ProceduralCollisionConvex> convexes;

    usize ShapeCount() const noexcept {
        return spheres.Size() + boxes.Size() + capsules.Size() + taperedCapsules.Size() +
               cylinders.Size() + convexes.Size();
    }
};

} // namespace rocks
