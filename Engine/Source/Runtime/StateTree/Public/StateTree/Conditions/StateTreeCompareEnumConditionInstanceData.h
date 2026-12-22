#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeAnyEnum.h>

namespace rocks {

// StateTreeCompareEnumCondition의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeCompareEnumConditionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) StateTreeAnyEnum left;
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeAnyEnum right;
};

} // namespace rocks
