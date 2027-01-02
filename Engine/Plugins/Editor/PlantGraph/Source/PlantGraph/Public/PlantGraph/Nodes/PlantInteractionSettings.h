#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Nodes/PlantColliderSettings.h>

namespace rocks::plant {

// Object Interaction 노드의 설정이다(Docs/Design/Foliage 16.9절 — UE FPVObjectInteractionParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantInteractionSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantInteractionSettings(Allocator& allocator) noexcept : colliders(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantInteractionSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantInteractionSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Object Interaction",
                   Help = "Meshes the plants react to, one after another.")
    Array<PlantColliderSettings> colliders;
};

} // namespace rocks::plant
