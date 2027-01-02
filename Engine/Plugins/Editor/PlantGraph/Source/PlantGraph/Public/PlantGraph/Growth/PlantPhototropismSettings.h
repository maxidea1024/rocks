#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 빛을 찾아 자라는 법이다(UE FPVPhototropismParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantPhototropismSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantPhototropismSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Phototropism", Min = 0, Max = 1,
                   Help = "How strongly tips turn toward the light.")
    float apical = 0.25f;
    ROCKS_PROPERTY(Edit, Category = "Phototropism", Min = 0, Max = 1,
                   Help = "0 turns tips to the brightest side, 1 away from what shades them.")
    float apicalBias = 0.1f;
    ROCKS_PROPERTY(Edit, Category = "Phototropism", Min = 0, Max = 1,
                   Help = "How strongly a new branch starts toward the light.")
    float axillary = 0.1f;
    ROCKS_PROPERTY(
        Edit, Category = "Phototropism", Min = 0, Max = 1,
        Help = "0 starts new branches to the brightest side, 1 away from what shades them.")
    float axillaryBias = 0.75f;
    ROCKS_PROPERTY(Edit, Category = "Phototropism", Min = 0, Max = 1,
                   Help = "Least light a side bud needs to grow. Open sky gives about 0.5.")
    float lightRequirement = 0.0f;
};

} // namespace rocks::plant
