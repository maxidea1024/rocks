#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 팔레트의 항목이 어울리는 자리다(Docs/Design/Foliage 17.14절 — UE FPVDistributionConditions). 모두
// 0–1이다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantConditionValues {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantConditionValues& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Conditions", Min = 0, Max = 1,
                   Help = "Light at the place. 0 is the darkest and 1 the brightest of the plant.")
    float light = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Min = 0, Max = 1,
                   Help = "Radius of the branch. 0 is the thinnest and 1 the thickest place.")
    float radius = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Min = 0, Max = 1,
                   Help = "Direction of the branch. 0 points down, 0.5 is level, and 1 points up.")
    float upwardness = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Help = "Made for the tip of a branch.")
    bool isTip = false;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Min = 0, Max = 1,
                   Help = "0 is the weakest and 1 the healthiest part of the plant.")
    float health = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Min = 0, Max = 1,
                   Help = "0 is the lowest and 1 the highest part of the plant.")
    float height = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Min = 0, Max = 1,
                   Help = "0 is the trunk and 1 the last generation.")
    float generation = 0.0f;
};

} // namespace rocks::plant
