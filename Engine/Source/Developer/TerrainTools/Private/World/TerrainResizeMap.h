#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainTools/World/TerrainResize.h>

namespace rocks {

class TerrainVertexSource;

// 크기를 바꾼 지형의 정점과 칸이 옛 지형의 어디인지다(Docs/Design/Terrain 8.9.8절의 테이블).
//
// 사용 예:
//   const TerrainResizeMap map = TerrainResizeMap::Of(current, oldMinKey, resize);
//   const IntVec2 old = map.OldVertex(IntVec2(0, 0)); // 새 Actor가 놓일 옛 정점
struct TerrainResizeMap {
    // current의 component 수와 minKey는 옛 지형의 칸 범위다.
    static TerrainResizeMap Of(const TerrainSizing& current, IntVec2 minKey,
                               const TerrainResize& resize) noexcept;

    // 새 정점 vertex의 옛 자리를 내림한 정점이다. Resample이 아니면 정확히 그 정점이다.
    IntVec2 OldVertex(IntVec2 vertex) const noexcept;

    // 옛 자리에서 내림하고 남은 것이다. next의 quad 수로 나누면 다음 정점까지의 비율(0–1)이다.
    IntVec2 Remainder(IntVec2 vertex) const noexcept;

    // 새 칸 key에 component를 두는지다. 옛 component와 넓이가 겹치면 참이다.
    bool KeepsCell(IntVec2 key, const TerrainVertexSource& source) const noexcept;

    // 새 지형에 component를 둘 칸을 행 우선으로 out에 담는다(먼저 비운다). 오류는 할당 실패다.
    Result<void> Cells(const TerrainVertexSource& source, Array<IntVec2>& out) const noexcept;

    // 새 지형의 크기다.
    TerrainSizing next;
    // 새 칸 범위의 첫 칸이다. Resample은 옛 칸과 같고 나머지는 (0, 0)이다.
    IntVec2 minKey{};
    // Resample이 아닐 때 새 정점 (0, 0)의 옛 정점이다.
    IntVec2 offset{};
    int32 oldQuads = 1;
    bool resamples = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
