#pragma once

#include <Core/Math/Interval.h>
#include <Meta/Annotations.h>

namespace rocks {

// StateTreeMakeIntervalPropertyFunction의 입력과 결과다.
ROCKS_STRUCT()
struct StateTreeMakeIntervalPropertyFunctionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parameter") float min = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Parameter") float max = 1.0f;
    ROCKS_PROPERTY(BindOutput) Interval<float> result { 0.0f, 1.0f };
};

} // namespace rocks
