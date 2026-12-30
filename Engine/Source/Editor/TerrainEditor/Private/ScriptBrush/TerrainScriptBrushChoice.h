#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// edit layer에 붙일 수 있는 스크립트 brush 하나다(Assign Existing Brush 메뉴의 한 항목 —
// Docs/Design/Terrain 18.10.2절).
struct TerrainScriptBrushChoice {
    ObjectHandle brush{};
    // 화면에 보이는 이름이다.
    String label{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
