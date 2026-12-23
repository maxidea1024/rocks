#pragma once

#include <Core/Math/Interval.h>
#include <Meta/Annotations.h>

namespace rocks {

// StateTreeFloatInputConsideration의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeFloatInputConsiderationInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) float input = 0.0f;
    // 비율 0과 1이 될 값이다. 끝이 뒤집히면 비율은 늘 0이다(UE와 같다).
    ROCKS_PROPERTY(Edit, Category = "Parameter", DisplayName = "Input Range")
    Interval<float> interval{0.0f, 1.0f};
};

} // namespace rocks
