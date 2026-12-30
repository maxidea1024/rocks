#pragma once

#include <Base/Types.h>

namespace rocks {

// edit layer 목록에서 할 수 있는지 묻는 일이다(Docs/Design/Terrain 8.11.2절 —
// TerrainEditLayerEditing::Check). 늘 할 수 있는 일(잠그기, 하나만 보이기, 모두 보이기)은 없다.
enum class TerrainEditLayerAction : uint8 {
    Create,
    Delete,
    Rename,
    // 보이기와 숨기기다.
    Show,
    Alpha,
    // 바로 아래 layer로 합친다.
    Collapse,
    CollapseAll,
    // 지금 대상의 자료를 지운다.
    Clear,
    Reorder
};

} // namespace rocks
