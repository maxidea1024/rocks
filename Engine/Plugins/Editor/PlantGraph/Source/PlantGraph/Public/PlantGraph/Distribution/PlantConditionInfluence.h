#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 조건 하나가 고르기에 드는 정도다(Docs/Design/Foliage 17.14절 — UE
// FPVDistributionConditionInfluence).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantConditionInfluence {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantConditionInfluence& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Conditions", Help = "Uses this condition.")
    bool isActive = false;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Min = 0, Max = 1, EnableIf = "isActive",
                   Help = "How much this condition counts against the others.")
    float weight = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Min = -1, Max = 1, EnableIf = "isActive",
                   Help = "Added to the value of the place before it is compared.")
    float offset = 0.0f;
};

} // namespace rocks::plant
