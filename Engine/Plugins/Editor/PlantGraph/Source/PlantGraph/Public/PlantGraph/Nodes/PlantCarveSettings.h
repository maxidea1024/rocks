#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Nodes/PlantCarveBasis.h>

namespace rocks::plant {

// Carve 노드의 설정이다(Docs/Design/Foliage 15.4절 — UE FPVCarveParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantCarveSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantCarveSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Carve", Help = "What decides which part is cut off.")
    PlantCarveBasis basis = PlantCarveBasis::LengthFromRoot;
    ROCKS_PROPERTY(Edit, Category = "Carve", Min = 0, Max = 1, Help = "How much is cut off.")
    float carve = 0.0f;
};

} // namespace rocks::plant
