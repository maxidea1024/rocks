#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/RenderData/TerrainWeightmapLayerChannel.h>

namespace rocks {

// 배치 결과에서 component 하나의 몫이다(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 6 — UE
// WeightmapLayerAllocations·WeightmapTextures).
//
// - layers: weight가 하나라도 0이 아닌 칠 layer의 자리를 입력 순서대로 둔다(전부 0인 layer는
//   없다).
// - textures: component 자기 텍스처 목록이다. 값은 묶음 텍스처 번호
//   (TerrainWeightmapLayout::Textures)이고 순서는 처음 쓴 순서다.
struct TerrainWeightmapComponentLayout {
    Array<TerrainWeightmapLayerChannel> layers{TerrainAllocator()};
    Array<int32> textures{TerrainAllocator()};
};

} // namespace rocks
