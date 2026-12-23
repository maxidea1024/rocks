#pragma once

#include <Base/Types.h>

namespace rocks {

// 지형의 크기를 바꿀 수 없는 까닭이다(CheckTerrainResize).
enum class TerrainResizeRefusal : uint8 {
    None,
    // component가 하나도 없다.
    Empty,
    // region이 있는 지형이다. region의 격자를 다시 나누는 것은 아직 없다.
    HasRegions,
    // section의 크기나 수가 허용하는 값이 아니다.
    InvalidSize,
    // 지금 크기와 같다.
    SameSize,
    // 한 변의 component 수가 상한(TerrainSizing::MaxComponentCount)을 넘는다.
    TooLarge,
    // 줄인 범위에 component가 하나도 남지 않는다. 가운데가 빈 지형을 Clip으로 줄일 때다.
    NothingLeft
};

} // namespace rocks
