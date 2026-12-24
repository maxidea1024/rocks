#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 이웃 component의 경계 바깥 한 줄 높이 하나다(비어 있으면 그 방향 이웃 높이가 없다).
struct TerrainNeighborEdge {
    bool IsEmpty() const noexcept {
        return heights.IsEmpty();
    }

    void Clear() noexcept {
        terrainGuid = Guid{};
        heights.Clear();
    }

    // 높이를 준 지형이다. 비어 있는 줄에서는 null이다. 줄이 있는데 null이면 모르는 것이다(판 2
    // 이하의 byte).
    Guid terrainGuid;
    Array<uint16> heights{TerrainAllocator()};
};

// 8방향 이웃 component의 경계 바깥 한 줄 병합 높이다(Docs/Design/Terrain 2.3절 `neighborEdges`·
// 9.3.1절). 같은 LOD 그룹의 이웃 지형 높이가 바뀌었는지 견주고, 이웃이 로드되지 않았을 때 경계
// 정점 법선을 계산하는 데 쓴다. 높이 병합이 적는다.
//
// 방향 번호는 (dx, dy) 행 우선이다: 0 (−1, −1), 1 (0, −1), 2 (+1, −1), 3 (−1, 0), 4 (+1, 0),
// 5 (−1, +1), 6 (0, +1), 7 (+1, +1). 변 방향(1·3·4·6)은 경계 바깥 한 줄 CSQ + 1개(x 또는 y 증가
// 순), 모서리 방향(0·2·5·7)은 정점 하나다. 비어 있으면 없음이다.
//
// 에디터 데이터 빌드에만 있다.
struct TerrainNeighborEdges {
    static constexpr usize DirectionCount = 8;

    TerrainNeighborEdge directions[DirectionCount];

    // 방향 direction이 모서리(정점 하나)인지다.
    static constexpr bool IsCorner(usize direction) noexcept {
        return direction == 0 || direction == 2 || direction == 5 || direction == 7;
    }

    // 방향 direction에 높이가 있을 때의 정점 수다(변은 CSQ + 1, 모서리는 1).
    static constexpr usize EdgeLength(usize direction, int32 componentSizeQuads) noexcept {
        return IsCorner(direction) ? 1 : static_cast<usize>(componentSizeQuads) + 1;
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
