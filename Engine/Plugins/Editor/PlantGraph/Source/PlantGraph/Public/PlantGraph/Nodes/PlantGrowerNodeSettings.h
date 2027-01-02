#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/Growth/PlantGrowerSettings.h>
#include <PlantGraph/Nodes/PlantObstacleSettings.h>

namespace rocks::plant {

// Grower 노드의 설정이다(Docs/Design/Foliage 16.7, 16.8절): 키우는 법과 빛을 가리는 메시.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantGrowerNodeSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantGrowerNodeSettings(Allocator& allocator) noexcept
        : grower(allocator), leafMesh(allocator), obstacles(allocator) {
    }

    bool HasDefaultCurves() const noexcept {
        return grower.HasDefaultCurves();
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantGrowerNodeSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantGrowerNodeSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Grower", FlattenStruct)
    PlantGrowerSettings grower;
    ROCKS_PROPERTY(Edit, Category = "Foliage",
                   Help = "Leaf that shades the plant. It grows along +X with its top side up. "
                          "Without a mesh, a small flat leaf is used.")
    SoftObjectRef<StaticMesh> leafMesh;
    ROCKS_PROPERTY(Edit, Category = "Obstacles", Help = "Objects that shade the plant.")
    Array<PlantObstacleSettings> obstacles;
};

} // namespace rocks::plant
