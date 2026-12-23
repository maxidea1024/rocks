#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// StateTreeObjectIsValidCondition의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeObjectIsValidConditionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) WeakObjectRef<Object> object;
};

} // namespace rocks
