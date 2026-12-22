#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// StateTreeCompareNameCondition의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeCompareNameConditionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) Name left;
    ROCKS_PROPERTY(Edit, Category = "Parameter") Name right;
};

} // namespace rocks
