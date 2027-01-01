#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Growth/PlantPhyllotaxyType.h>
#include <PlantGraph/Growth/PlantSpiralForm.h>

namespace rocks::plant {

// 놓은 것이 가지를 돌며 놓이는 법이다(Docs/Design/Foliage 17.12절 — UE
// FPVParametricPhyllotaxySettings와 FPVHormonePhyllotaxySettings).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantArrangementSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantArrangementSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Arrangement",
                   Help = "How instances are placed around a branch.")
    PlantPhyllotaxyType type = PlantPhyllotaxyType::Spiral;
    ROCKS_PROPERTY(Edit, Category = "Arrangement", EnableIf = "type == PlantPhyllotaxyType::Spiral",
                   Help = "Angle from one instance to the next.")
    PlantSpiralForm form = PlantSpiralForm::Octastichous;
    ROCKS_PROPERTY(Edit, Category = "Arrangement", Min = 1, Max = 10,
                   EnableIf = "type == PlantPhyllotaxyType::Whorled",
                   Help = "Fewest instances in one whorl.")
    int32 minBuds = 2;
    ROCKS_PROPERTY(Edit, Category = "Arrangement", Min = 1, Max = 10,
                   EnableIf = "type == PlantPhyllotaxyType::Whorled",
                   Help = "Most instances in one whorl.")
    int32 maxBuds = 3;
    ROCKS_PROPERTY(Edit, Category = "Arrangement",
                   Help = "Places one instance at the tip of a branch, whatever the type.")
    bool isTipSingle = true;
    ROCKS_PROPERTY(Edit, Category = "Arrangement", Min = -360, Max = 360, Units = "Degrees",
                   Help = "Added to the angle from one instance to the next.")
    float additionalAngle = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Arrangement", Min = -360, Max = 360, Units = "Degrees",
                   Help = "Turns the whole pattern around the branch.")
    float offset = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Arrangement",
                   Help = "Starts the pattern of each branch from its own up direction.")
    bool isReset = false;
};

} // namespace rocks::plant
