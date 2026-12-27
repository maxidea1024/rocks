#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 전신 솔버의 관절이 한 축으로 도는 것을 막는 방법이다(UE EPBIKLimitType).
ROCKS_ENUM()
enum class FullBodyIkLimitMode : uint8 {
    Free,
    // 입력 pose에서 범위 안으로만 돈다.
    Limited,
    // 입력 pose의 각에서 돌지 않는다.
    Locked,
};

} // namespace rocks
