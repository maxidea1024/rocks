#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 실수 하나를 받는 함수의 입력과 결과다(Invert·Absolute).
ROCKS_STRUCT()
struct StateTreeSingleFloatPropertyFunctionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parameter") float input = 0.0f;
    ROCKS_PROPERTY(BindOutput) float result = 0.0f;
};

} // namespace rocks
