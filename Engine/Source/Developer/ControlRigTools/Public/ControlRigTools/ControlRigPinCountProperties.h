#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 핀의 수를 고르는 노드의 속성이다. Sequence의 출력과 Select의 값이 쓴다.
ROCKS_STRUCT()
struct ControlRigPinCountProperties {
    ROCKS_GENERATED_BODY()

    // 핀의 수의 상한이다.
    static constexpr int32 MaxCount = 64;
    static constexpr int32 DefaultCount = 2;

    ROCKS_PROPERTY(Edit, Category = "Pins", Min = 1, Max = 64)
    int32 count = DefaultCount;
};

} // namespace rocks
