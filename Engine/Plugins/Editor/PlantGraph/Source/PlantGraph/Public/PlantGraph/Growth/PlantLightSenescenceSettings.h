#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 빛을 받지 못한 가지가 떨어지는 법이다(UE FPVLightSenescenceParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantLightSenescenceSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantLightSenescenceSettings& settings) noexcept;

    ROCKS_PROPERTY(
        Edit, Category = "Light Senescence", Min = 0, Max = 1,
        Help = "A branch with less light than this stops growing. Open sky gives about 0.5.")
    float threshold = 0.33f;
    ROCKS_PROPERTY(Edit, Category = "Light Senescence", Min = 0, Max = 1000, SliderMax = 20,
                   Help = "Fewest dark years before the branch falls.")
    int32 minYears = 1;
    ROCKS_PROPERTY(Edit, Category = "Light Senescence", Min = 0, Max = 1000, SliderMax = 20,
                   Help = "Most dark years before the branch falls.")
    int32 maxYears = 5;
    ROCKS_PROPERTY(Edit, Category = "Light Senescence", Min = 0, Max = 1,
                   Help = "Lets thinner branches stay on. 0 keeps only branches that are as thick "
                          "as 100 years of growth.")
    float retention = 0.0f;
};

} // namespace rocks::plant
