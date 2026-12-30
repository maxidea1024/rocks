#pragma once

#include <Base/Types.h>

namespace rocks {

// 기록을 적용하는 방향이다(Docs/Design/Terrain 5.7절 TN2d4 — TerrainApplyLayerEntry).
//
// - Undo: 기록 전 상태로 되돌린다(Added 항목은 빼고 Removed 항목은 넣는다).
// - Redo: 기록 뒤 상태로 다시 한다(Removed 항목은 빼고 Added 항목은 넣는다).
enum class TerrainRecordDirection : uint8 {
    Undo,
    Redo
};

} // namespace rocks
