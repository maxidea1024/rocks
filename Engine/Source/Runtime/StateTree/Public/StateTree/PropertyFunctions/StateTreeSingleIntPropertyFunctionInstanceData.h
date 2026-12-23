#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 정수 하나를 받는 함수의 입력과 결과다(Invert·Absolute).
ROCKS_STRUCT()
struct StateTreeSingleIntPropertyFunctionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parameter") int32 input = 0;
    ROCKS_PROPERTY(BindOutput) int32 result = 0;
};

} // namespace rocks
