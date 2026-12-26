#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Optional.h>

namespace rocks {

// render target의 값을 지형의 값으로 푼 결과다(Docs/Design/Terrain 17.4절).
struct TerrainTargetReading {
    // 범위를 벗어나 가장 가까운 값으로 바꾼 texel의 수다.
    usize clamped = 0;
    // 수가 아닌 값(NaN, 무한대)이 있는 첫 texel이다. 있으면 그림은 비어 있다.
    Optional<IntVec2> invalid;
};

} // namespace rocks
