#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// StateTreeCompareFloatCondition의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeCompareFloatConditionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) double left = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Parameter") double right = 0.0;
};

} // namespace rocks
