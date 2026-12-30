#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Terrain/Components/TerrainCookedComponentData.h>
#include <Terrain/Components/TerrainWeightmapAllocation.h>
#include <Terrain/Edit/TerrainMergedData.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>

namespace rocks {

// 지형 component 하나의 병합 결과로 쿠킹 렌더 데이터를 만든다(Docs/Design/Terrain 9.7.3절).
// 에디터의 렌더 데이터(TerrainWorldRenderData)와 같은 함수로 mip과 bounds를 계산하고, 텍스처는
// 이웃과 나누지 않는다. World를 쓰지 않는다.
//
// 사용 예:
//   auto texels = TerrainComponentTexels::Create(63, 1);
//   auto cooked = TerrainComponentCook::Build(texels.Value(), data.merged, allocations);
//   if (!cooked) { ... }
struct ROCKS_TERRAINTOOLS_API TerrainComponentCook {
    // weightmap은 allocations의 textureIndex 순서다. 이 component의 channel만 채우고 나머지는
    // 0이다. 병합 결과에 없는 칠 layer도 0이다. 오류: 병합한 높이가 없음 NotFound, 평면의 크기가
    // 틀리거나 배치가 손상됨 CorruptData, 할당 실패.
    static Result<TerrainCookedComponentData>
    Build(const TerrainComponentTexels& texels, const TerrainMergedData& merged,
          Span<const TerrainWeightmapAllocation> allocations) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
