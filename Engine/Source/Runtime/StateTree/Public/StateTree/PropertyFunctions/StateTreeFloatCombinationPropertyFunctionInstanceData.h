#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 두 실수를 받는 함수의 입력과 결과다(Add·Subtract·Multiply·Divide).
ROCKS_STRUCT()
struct StateTreeFloatCombinationPropertyFunctionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parameter") float left = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Parameter") float right = 0.0f;
    ROCKS_PROPERTY(BindOutput) float result = 0.0f;
};

} // namespace rocks
