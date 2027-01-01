#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 감싸기가 땅에 놓인 열린 메시의 바닥을 막는 방법이다(UE EMeshApproximationBaseCappingType —
// Docs/Design/Hlod 4.4.2절).
ROCKS_ENUM()
enum class HlodBaseCapping : uint8 {
    // 막지 않는다.
    None = 0,
    // 바닥 점들의 볼록 다각형으로 막는다.
    ConvexPolygon = 1,
    // 바닥 점들의 볼록 입체로 막는다.
    ConvexSolid = 2
};

} // namespace rocks
