#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// StateTreeBooleanNotPropertyFunction의 입력과 결과다.
ROCKS_STRUCT()
struct StateTreeBooleanNotOperationPropertyFunctionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parameter") bool input = false;
    ROCKS_PROPERTY(BindOutput) bool result = false;
};

} // namespace rocks
