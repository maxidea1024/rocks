#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// Bone Reduction 노드의 설정이다(Docs/Design/Foliage 18.1절 — UE UPVBoneReductionSettings).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantBoneReductionSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantBoneReductionSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Bones", Min = 0, Max = 1,
                   Help = "How many bones to remove. 0 keeps a bone at every point that grew. 1 "
                          "keeps only the bases of branches and the points they grow from. Fewer "
                          "bones cost less, but branches bend less smoothly and less far in the "
                          "wind.")
    float strength = 0.0f;
};

} // namespace rocks::plant
