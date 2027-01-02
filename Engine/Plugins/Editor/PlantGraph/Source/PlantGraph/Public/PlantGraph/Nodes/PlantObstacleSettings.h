#pragma once

#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks::plant {

// Grower의 식물에 그늘을 드리우는 물체 하나다(Docs/Design/Foliage 16.8절 — UE FPVGrowerObstacle).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantObstacleSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantObstacleSettings(Allocator& allocator) noexcept : mesh(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantObstacleSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 자세나 0인 배율 InvalidArgument.
    static Result<void> Validate(const PlantObstacleSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Obstacle", Help = "Mesh that casts a shadow on the plants.")
    SoftObjectRef<StaticMesh> mesh;
    ROCKS_PROPERTY(Edit, Category = "Obstacle", Help = "Where the mesh is, next to the plants.")
    Transform placement;
};

} // namespace rocks::plant
