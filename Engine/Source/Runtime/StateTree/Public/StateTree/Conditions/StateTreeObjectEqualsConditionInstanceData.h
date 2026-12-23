#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// StateTreeObjectEqualsCondition의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeObjectEqualsConditionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) WeakObjectRef<Object> left;
    ROCKS_PROPERTY(Edit, Category = "Parameter") WeakObjectRef<Object> right;
};

} // namespace rocks
