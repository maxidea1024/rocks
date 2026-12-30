#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Text/Name.h>

namespace rocks {

// 지형의 패치 layer 하나다(TerrainPatchBinding::ListLayers — Docs/Design/Terrain 15.11절).
struct TerrainPatchLayerEntry {
    Guid guid{};
    // World의 이름 풀에 있는 이름이다.
    Name name{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
