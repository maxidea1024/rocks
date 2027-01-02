#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Growth/PlantAgingMode.h>

namespace rocks::plant {

// 늙은 가지가 없어지는 법이다(UE FPVAgeSenescenceParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantAgeSenescenceSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantAgeSenescenceSettings& settings) noexcept;

    ROCKS_PROPERTY(
        Edit, Category = "Age Senescence",
        Help = "When an earlier Grower is continued, its branches count their years again from 0.")
    bool resetOnResume = true;
    ROCKS_PROPERTY(Edit, Category = "Age Senescence",
                   Help = "Old branches weaken until they break, or fall after some years.")
    PlantAgingMode mode = PlantAgingMode::Degrade;
    ROCKS_PROPERTY(Edit, Category = "Age Senescence", Min = 1, Max = 1000, SliderMax = 50,
                   Help = "Years until a branch is old. It does not grow any further.")
    int32 age = 20;
    ROCKS_PROPERTY(Edit, Category = "Age Senescence", Min = 0, Max = 100, SliderMax = 1,
                   EnableIf = "mode == PlantAgingMode::Degrade",
                   Help = "How much an old branch weakens each year.")
    float degradation = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Age Senescence", Min = 0, Max = 1000, SliderMax = 20,
                   EnableIf = "mode == PlantAgingMode::Fall",
                   Help = "Fewest years an old branch stays on.")
    int32 minYears = 1;
    ROCKS_PROPERTY(Edit, Category = "Age Senescence", Min = 0, Max = 1000, SliderMax = 20,
                   EnableIf = "mode == PlantAgingMode::Fall",
                   Help = "Most years an old branch stays on.")
    int32 maxYears = 5;
    ROCKS_PROPERTY(Edit, Category = "Age Senescence", Min = 0, Max = 1,
                   Help = "Lets thinner branches stay on. 0 keeps only branches that are as thick "
                          "as 100 years of growth.")
    float retention = 0.0f;
};

} // namespace rocks::plant
