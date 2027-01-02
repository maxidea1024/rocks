#pragma once

#include <Base/Types.h>
#include <Core/Math/Interval.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Distribution/PlantTurnAxis.h>

namespace rocks::plant {

// 놓은 것을 무작위로 돌리는 법이다(Docs/Design/Foliage 17.14절 — UE FPVRollPitchYawSettings).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantTurnEntry {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantTurnEntry& settings) noexcept;

    ROCKS_PROPERTY(
        Edit, Category = "Random Turn",
        Help = "Axis of the turn. Roll turns around the direction the instance points in.")
    PlantTurnAxis axis = PlantTurnAxis::Roll;
    ROCKS_PROPERTY(Edit, Category = "Random Turn", Min = -180, Max = 180, Units = "Degrees",
                   Help = "Each instance is turned by a random angle of this range.")
    Interval<float> angle;
    ROCKS_PROPERTY(Edit, Category = "Random Turn", Help = "Another number gives other angles.")
    int32 randomSeed = 123456;
};

} // namespace rocks::plant
