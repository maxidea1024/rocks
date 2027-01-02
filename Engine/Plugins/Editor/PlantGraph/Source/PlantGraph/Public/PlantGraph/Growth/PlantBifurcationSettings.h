#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 끝이 여럿으로 갈라지는 법이다(UE FPVGrowerBifurcationParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantBifurcationSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantBifurcationSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Bifurcation", Help = "Growing tips can split into several.")
    bool isEnabled = false;
    ROCKS_PROPERTY(Edit, Category = "Bifurcation", Min = -90, Max = 90, Units = "Degrees",
                   EnableIf = "isEnabled",
                   Help = "How closely the new tips follow the old direction. 90 keeps them "
                          "together, and two tips spread by twice the rest.")
    float splitAngle = 60.0f;
    ROCKS_PROPERTY(
        Edit, Category = "Bifurcation", Min = -0.5, Max = 0.5, EnableIf = "isEnabled",
        Help =
            "Leans the whole split to one side, so one tip follows the old direction more closely.")
    float splitBias = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Bifurcation", Min = 2, Max = 64, SliderMax = 10,
                   EnableIf = "isEnabled", Help = "Fewest tips after a split.")
    int32 minSplits = 2;
    ROCKS_PROPERTY(Edit, Category = "Bifurcation", Min = 2, Max = 64, SliderMax = 10,
                   EnableIf = "isEnabled", Help = "Most tips after a split.")
    int32 maxSplits = 2;
    ROCKS_PROPERTY(Edit, Category = "Bifurcation", Min = 0, Max = 1, EnableIf = "isEnabled",
                   Help = "Chance that a tip that is ready splits.")
    float splitChance = 0.33f;
    ROCKS_PROPERTY(Edit, Category = "Bifurcation", Min = 0, Max = 1, EnableIf = "isEnabled",
                   Help = "How fast a tip gets ready to split. 1 takes one year.")
    float cytokininBuildup = 0.33f;
    ROCKS_PROPERTY(Edit, Category = "Bifurcation", Min = 0, Max = 1, EnableIf = "isEnabled",
                   Help = "How unevenly tips get ready to split.")
    float cytokininRandomness = 0.33f;
};

} // namespace rocks::plant
