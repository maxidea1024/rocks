#pragma once

#include <Base/Guid.h>
#include <Core/Text/String.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 편집할 수 있는 지형 하나다(패널의 대상 지형 콤보 한 항목 — Docs/Design/Terrain 7.9.6절).
struct TerrainEditChoice {
    Guid terrainGuid{};
    // 지형 Actor의 label이다. 주 Actor가 없으면 첫 영역의 것이다.
    String label{TerrainAllocator()};
};

} // namespace rocks
