#pragma once

#include <Base/Types.h>

namespace rocks {

// 스크립트 brush의 단 하나가 화면에 보이는 상태다(TerrainEditorBrushes::StatusOf).
enum class TerrainBrushStageStatus : uint8 {
    // 넣은 결과가 지금 상태와 맞다. 단이 없어도 이것이다.
    Current,
    // 낡았다. 그리는 중이거나 차례를 기다린다. 둘을 나누지 않는다: 프레임마다 스스로 바뀌는
    // brush에서 화면이 깜박인다.
    Updating,
    // 그리지 못했다. 앞의 결과가 지형에 남아 있다. 다시 그려 성공할 때까지 이것이다.
    Failed
};

} // namespace rocks
