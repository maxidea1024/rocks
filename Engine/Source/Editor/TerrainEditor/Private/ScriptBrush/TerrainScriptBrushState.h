#pragma once

#include <Base/Types.h>

namespace rocks {

// 스크립트 brush 목록의 상태 칸이 보이는 것이다(Docs/Design/Terrain 18.10.2절).
enum class TerrainScriptBrushState : uint8 {
    // 결과가 맞다. 숨긴 brush와 아무것도 바꾸지 않는 brush도 이것이다.
    None,
    // 다시 그리는 중이거나 차례를 기다린다.
    Updating,
    // 같은 layer의 다른 brush가 실패해 이 brush의 결과도 낡았다.
    Blocked,
    // 결과는 맞지만 바꿀 칠 layer 하나가 지형에 없거나 정의 에셋이 없다.
    PaintLayerMissing,
    // 이 brush가 실패했거나, 어느 brush가 실패했는지 모른다.
    Failed
};

} // namespace rocks
