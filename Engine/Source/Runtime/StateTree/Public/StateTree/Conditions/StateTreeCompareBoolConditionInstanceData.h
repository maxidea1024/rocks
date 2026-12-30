#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// StateTreeCompareBoolCondition의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeCompareBoolConditionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) bool left = false;
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool right = false;
};

} // namespace rocks
