#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Guid.h>

namespace rocks {

// 병합이 단 하나의 결과를 쓴 기록이다(Docs/Design/Terrain 18.5절). 높이와 weight를 따로 적는다.
struct TerrainBrushStageUse {
    Guid layer;
    // 결과가 없거나 지금의 입력으로 만든 것이 아니었는지다.
    bool isStale = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
