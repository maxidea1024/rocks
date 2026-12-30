#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 두 정수를 받는 함수의 입력과 결과다(Add·Subtract·Multiply·Divide).
ROCKS_STRUCT()
struct StateTreeIntCombinationPropertyFunctionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parameter") int32 left = 0;
    ROCKS_PROPERTY(Edit, Category = "Parameter") int32 right = 0;
    ROCKS_PROPERTY(BindOutput) int32 result = 0;
};

} // namespace rocks
