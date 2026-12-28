#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 스크립트 brush를 붙일 곳이다(Docs/Design/Terrain 18.9절).
struct TerrainScriptBrushPlace {
    // 지형의 주인 Actor다. null이면 brush와 같은 레벨에서 고른다: brush의 원점 아래에 component가
    // 있는 지형, 없으면 색인의 첫 지형이다.
    ObjectHandle terrain{};
    // edit layer의 GUID다. 0이면 그 지형에서 brush를 받는 첫 layer다. terrain이 null이면 쓰지
    // 않는다.
    Guid layer{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
