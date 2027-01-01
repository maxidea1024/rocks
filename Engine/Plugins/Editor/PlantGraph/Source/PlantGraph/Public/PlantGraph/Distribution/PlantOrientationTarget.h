#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Distribution/PlantOrientationKind.h>

namespace rocks::plant {

// 놓은 것을 돌릴 쪽과 세기다(Docs/Design/Foliage 17.14절).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantOrientationTarget {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantOrientationTarget& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Orientation", Help = "Direction to turn to.")
    PlantOrientationKind kind = PlantOrientationKind::BranchUpFlatten;
    ROCKS_PROPERTY(
        Edit, Category = "Orientation",
        EnableIf =
            "kind == PlantOrientationKind::Axis || kind == PlantOrientationKind::AxisFlatten",
        Help = "Direction in the space of the plant. Z is up.")
    Vec3 axis = Vec3(0.0f, 0.0f, 1.0f);
    ROCKS_PROPERTY(Edit, Category = "Orientation", Min = 0, Max = 1,
                   Help = "0 does not turn and 1 turns all the way.")
    float strength = 1.0f;
};

} // namespace rocks::plant
