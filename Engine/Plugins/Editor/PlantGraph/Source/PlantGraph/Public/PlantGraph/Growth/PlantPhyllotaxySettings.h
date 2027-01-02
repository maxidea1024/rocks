#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Growth/PlantPhyllotaxyType.h>
#include <PlantGraph/Growth/PlantSpiralForm.h>

namespace rocks::plant {

// 눈이 놓이는 법이다(Docs/Design/Foliage 16.7절 — UE FPVGrowerPhyllotaxyParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantPhyllotaxySettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantPhyllotaxySettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy", Min = -90, Max = 90, Units = "Degrees",
                   Help = "Branches: 90 grows along the parent and 0 straight out from it. Leaves: "
                          "0 lies along the branch and 90 stands straight out.")
    float axilAngle = 35.0f;
    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy", Help = "How buds are placed around the stem.")
    PlantPhyllotaxyType type = PlantPhyllotaxyType::Spiral;
    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy", EnableIf = "type == PlantPhyllotaxyType::Spiral",
                   Help = "Angle from one bud to the next.")
    PlantSpiralForm form = PlantSpiralForm::Octastichous;
    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy", Min = 1, Max = 64, SliderMax = 12,
                   EnableIf = "type == PlantPhyllotaxyType::Whorled",
                   Help = "Fewest buds in one whorl.")
    int32 minBuds = 3;
    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy", Min = 1, Max = 64, SliderMax = 12,
                   EnableIf = "type == PlantPhyllotaxyType::Whorled",
                   Help = "Most buds in one whorl.")
    int32 maxBuds = 6;
    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy", Min = -360, Max = 360, Units = "Degrees",
                   Help = "Added to the angle from one bud to the next.")
    float additionalAngle = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy", Min = -360, Max = 360, Units = "Degrees",
                   Help = "Turns the whole pattern around the stem.")
    float offset = 0.0f;
    ROCKS_PROPERTY(
        Edit, Category = "Phyllotaxy", Min = 0, Max = 1,
        Help = "Turns the branches or leaves into one plane. 0 keeps them around the stem.")
    float flatten = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy", Min = 0, Max = 1,
                   Help = "The stem bends away from each new branch. Leaves ignore it.")
    float stagger = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy",
                   Help =
                       "Each branch from the trunk, or each leafy shoot, starts the pattern again "
                       "from its own up direction. Smaller branches and the trunk ignore it.")
    bool isReset = false;
};

} // namespace rocks::plant
