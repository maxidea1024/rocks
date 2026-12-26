#pragma once

#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectSlotHandle.h>

namespace rocks {

// IsSlotHandleValidCondition의 instance data다.
ROCKS_STRUCT()
struct IsSlotHandleValidConditionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) SmartObjectSlotHandle slot;
};

} // namespace rocks
