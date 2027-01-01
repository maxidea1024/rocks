#pragma once

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/Nodes/PlantColliderMode.h>

namespace rocks::plant {

// Object Interaction 노드의 물체 하나다(Docs/Design/Foliage 16.9절 — UE FPVColliderParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantColliderSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantColliderSettings(Allocator& allocator) noexcept : mesh(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantColliderSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값, 0인 배율 InvalidArgument.
    static Result<void> Validate(const PlantColliderSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Collider",
                   Help = "Mesh the plants react to. Closed, simple meshes work best.")
    SoftObjectRef<StaticMesh> mesh;
    ROCKS_PROPERTY(Edit, Category = "Collider", Help = "Where the mesh is, next to the plants.")
    Transform placement;
    ROCKS_PROPERTY(Edit, Category = "Collider",
                   Help = "Avoid bends branches around the mesh. Trim Outside cuts them where they "
                          "leave it. Trim Inside cuts them where they enter it.")
    PlantColliderMode mode = PlantColliderMode::Avoid;
    ROCKS_PROPERTY(Edit, Category = "Collider", Min = 0, Max = 1000, SliderMax = 20,
                   EnableIf = "mode == PlantColliderMode::Avoid",
                   Help = "Number of points before the contact that bend along.")
    int32 smoothness = 0;
    ROCKS_PROPERTY(Edit, Category = "Collider", Min = 0, Max = 1,
                   EnableIf = "mode == PlantColliderMode::Avoid",
                   Help = "How much the points before the contact bend along.")
    float smoothnessStrength = 1.0f;
};

} // namespace rocks::plant
