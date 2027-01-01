#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 인스턴스 층이 그릴 LOD다(Docs/Design/Hlod 4.2절).
ROCKS_ENUM()
enum class HlodInstanceLod : uint8 {
    // 메시의 마지막 LOD다.
    Lowest = 0,
    // 층이 보이기 시작하는 거리에서 고른 LOD다.
    ByDistance = 1
};

} // namespace rocks
