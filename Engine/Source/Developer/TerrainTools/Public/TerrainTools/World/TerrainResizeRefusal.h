#pragma once

#include <Base/Types.h>

namespace rocks {

// 지형의 크기를 바꿀 수 없는 까닭이다(CheckTerrainResize).
enum class TerrainResizeRefusal : uint8 {
    None,
    // component가 하나도 없다.
    Empty,
    // section의 크기나 수가 허용하는 값이 아니다.
    InvalidSize,
    // region 격자가 허용하는 값(0–256)이 아니다.
    InvalidGrid,
    // 지금 크기와 같다.
    SameSize,
    // 한 변의 component 수가 상한(TerrainSizing::MaxComponentCount)을 넘는다.
    TooLarge,
    // 줄인 범위에 component가 하나도 남지 않는다. 가운데가 빈 지형을 Clip으로 줄일 때다.
    NothingLeft,
    // 스크립트 brush의 결과가 아직 없거나 낡았다. 새 지형에서 brush가 다시 돌기 전까지 그 모양을
    // 잃는다.
    BrushesUpdating
};

} // namespace rocks
