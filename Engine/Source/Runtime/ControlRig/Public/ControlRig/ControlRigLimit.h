#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 에셋에 적은, 컨트롤 값의 수 하나에 거는 제한이다. 뜻은 RigControlLimit와 같다.
ROCKS_STRUCT()
struct ControlRigLimit {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Limit") double minimum = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Limit") double maximum = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Limit") bool hasMinimum = false;
    ROCKS_PROPERTY(Edit, Category = "Limit") bool hasMaximum = false;
};

} // namespace rocks
