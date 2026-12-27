#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

// 절차 메시의 볼록 충돌 하나다(UE CollisionConvexElems — Docs/Design/DynamicMesh 4.1절). 점들의
// 볼록 껍질이 형상이고, 넷 이상이어야 한다. 위치는 컴포넌트 공간 cm다.
ROCKS_STRUCT()
struct ProceduralCollisionConvex {
    ROCKS_GENERATED_BODY()

    explicit ProceduralCollisionConvex(Allocator& allocator) noexcept : points(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Collision")
    Array<Vec3> points;
};

} // namespace rocks
