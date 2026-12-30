#pragma once

#include <Meta/Annotations.h>
#include <Tags/Tag.h>

namespace rocks {

// StateTreeTagSingleMatchCondition의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeTagSingleMatchConditionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) tags::Tag left;
    ROCKS_PROPERTY(Edit, Category = "Parameter") tags::Tag right;
};

} // namespace rocks
