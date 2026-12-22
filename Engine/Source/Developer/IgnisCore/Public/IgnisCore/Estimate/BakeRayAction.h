#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 교차 후보를 다루는 법이다.
enum class BakeRayAction : uint8 {
    // 없는 것으로 친다.
    Pass = 0,
    // 광선을 막는다(가장 가까운 hit의 후보).
    Block = 1,
    // 투과율을 곱하고 발광을 더하며 지나간다.
    Transmit = 2,
};

} // namespace rocks::ignis
