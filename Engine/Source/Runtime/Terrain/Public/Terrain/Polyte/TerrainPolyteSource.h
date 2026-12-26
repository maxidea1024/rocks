#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/IntVector.h>

namespace rocks {

struct TerrainComponentEditData;

// Polyte 메시의 재료가 되는 component 하나다(Docs/Design/Terrain 16.3절). 에디터 데이터 빌드에만
// 있다.
struct TerrainPolyteSource {
    // component의 칸(sectionBase ÷ componentSizeQuads)이다.
    IntVec2 cell{};
    // 병합이 끝난 편집 소스다. null이면 안 된다. 쓰는 동안 살아 있어야 한다.
    const TerrainComponentEditData* data = nullptr;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
