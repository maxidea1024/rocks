#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainVertexPlace.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// component가 없는 정점까지, 모든 정점의 값을 어디서 읽을지 정한다(Docs/Design/Terrain 8.9.8절 "빈
// 칸의 값"). 크기를 바꾸거나 지형 전체를 파일로 쓸 때 쓴다.
// 1. 정점을 지형의 정점 범위로 자른다.
// 2. 그 정점을 가진 component가 없으면 가장 가까운 component의 정점 범위로 다시 자른다. 거리는 칸
//    단위의 유클리드 거리이고, 같으면 행 우선으로 앞선 칸이다.
//
// 사용 예(지형 하나의 높이를 한 장으로):
//   auto source = TerrainVertexSource::Create(quads, keys.View());
//   const TerrainVertexPlace place = source.Value().Find(IntVec2(x, y));
//   heights[at] = data[place.component].layers[0].heights[place.index];
//
// 수명: 칸 목록은 복사한다. 이동만 된다.
class ROCKS_TERRAINTOOLS_API TerrainVertexSource {
public:
    // keys는 component의 칸 키(sectionBase / componentSizeQuads)다. 오류: 빈 목록과 1보다 작은
    // componentSizeQuads InvalidArgument, 할당 실패 OutOfMemory. 같은 칸이 두 번 있으면 안 된다.
    static Result<TerrainVertexSource> Create(int32 componentSizeQuads,
                                              Span<const IntVec2> keys) noexcept;

    TerrainVertexPlace Find(IntVec2 vertex) const noexcept;

    // 칸 key에 component가 있는지다.
    bool HasCell(IntVec2 key) const noexcept;

    // 모든 component를 덮는 첫 정점과 마지막 정점이다.
    IntVec2 MinVertex() const noexcept;
    IntVec2 MaxVertex() const noexcept;

private:
    TerrainVertexSource() noexcept = default;

    // 칸 범위 안의 칸(왼쪽 위가 (0, 0))이 가리키는 component 번호의 자리다.
    usize CellAt(int32 x, int32 y) const noexcept;
    bool IsOwned(int32 x, int32 y) const noexcept;
    Result<void> FillMissing() noexcept;

    int32 quads_ = 1;
    IntVec2 minKey_{};
    // 칸 범위의 크기다.
    IntVec2 cells_{};
    Array<IntVec2> keys_{TerrainAllocator()};
    // 칸마다의 component 번호다. 빈 칸은 가장 가까운 것이다.
    Array<int32> nearest_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
