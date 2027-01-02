#pragma once

#include <Base/Types.h>

namespace rocks {

// ScreenCanvas::AddHitArea의 옵션이다.
struct ScreenHitOptions {
    // 참이면 아래에 겹친 영역과 그 자리의 Actor가 입력을 받지 않는다(UE bConsumesInput).
    bool consumesInput = true;
    // 겹친 자리에서 큰 것이 먼저다. 같으면 위에 그린 소스가, 한 소스 안에서는 먼저 넣은 것이
    // 먼저다.
    int32 priority = 0;
};

} // namespace rocks
