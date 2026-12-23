#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// OIDN에 넣는 그림이다. 결과를 같은 자리에 쓴다.
struct OidnImage {
    // width × height(줄 순서)다.
    Vec3* pixels = nullptr;
    uint32 width = 0;
    uint32 height = 0;
    // 참이면 성분이 -1..1인 방향, 거짓이면 0 이상인 색이다.
    bool directional = false;
};

} // namespace rocks::ignis
