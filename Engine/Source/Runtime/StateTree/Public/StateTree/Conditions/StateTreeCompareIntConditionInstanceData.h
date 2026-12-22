#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// StateTreeCompareIntCondition의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeCompareIntConditionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) int32 left = 0;
    ROCKS_PROPERTY(Edit, Category = "Parameter") int32 right = 0;
};

} // namespace rocks
