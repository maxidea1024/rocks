#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class World;

// 편집할 수 있는 지형 하나다(패널의 대상 지형 콤보 한 항목 — Docs/Design/Terrain 7.9.6절).
struct TerrainEditChoice {
    Guid terrainGuid{};
    // 지형 Actor의 label이다. 주 Actor가 없으면 첫 영역의 것이다.
    String label{TerrainAllocator()};
};

#if ROCKS_WITH_EDITOR_DATA

// world의 지형들을 색인 순서로 out에 담는다(먼저 비운다). 지형 색인이 없는 World면 비어 있다.
// 오류: 할당 실패 OutOfMemory(out은 앞의 것만 담는다).
Result<void> CollectTerrainChoices(World& world, Array<TerrainEditChoice>& out) noexcept;

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
