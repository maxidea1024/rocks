#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 두 bool을 받는 함수의 입력과 결과다(And·Or·XOr).
ROCKS_STRUCT()
struct StateTreeBooleanOperationPropertyFunctionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parameter") bool left = false;
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool right = false;
    ROCKS_PROPERTY(BindOutput) bool result = false;
};

} // namespace rocks
