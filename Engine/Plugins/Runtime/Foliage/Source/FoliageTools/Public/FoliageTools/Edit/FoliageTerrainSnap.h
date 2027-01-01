#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <FoliageTools/Search/FoliageRowKey.h>
#include <Terrain/World/TerrainHeightsArea.h>

namespace rocks {

class FoliagePaintTypeSource;

// 바뀐 땅에 식생을 다시 붙이는 일이다(Docs/Design/Foliage 12.6절).
struct FoliageTerrainSnap {
    // 땅이 바뀐 지형(TerrainProxy::terrainGuid)이다.
    Guid terrain{};
    // 바뀐 곳이다(TerrainHeightsChange::areas). 밑동이 이 둘레 한 칸 안에 있는 식생만 본다.
    Span<const TerrainHeightsArea> areas{};
    // 그 지형의 컴포넌트를 가리키는 줄이다. 다른 바닥의 식생은 그대로다.
    Span<const FoliageRowKey> rows{};
    // 법선에 맞춘 식생의 규칙이다. null이거나 종류를 찾지 못하면 자리만 옮기고 회전은 둔다.
    FoliagePaintTypeSource* types = nullptr;
    // 구멍 위의 식생을 지운다. 거짓이면 둔다.
    bool removesOverHoles = true;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
