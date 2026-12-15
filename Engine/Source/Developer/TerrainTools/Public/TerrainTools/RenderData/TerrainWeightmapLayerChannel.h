#pragma once

#include <Base/Types.h>

namespace rocks {

// component 칠 layer 하나가 놓인 weightmap 자리다(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 6 —
// UE FWeightmapLayerAllocationInfo).
//
// - layerIndex: component 입력(TerrainWeightmapComponentLayers::layers)의 칠 layer 번호다. TN2가
//   이 번호를 layerInfo로 바꿔 TerrainWeightmapAllocation에 넣는다.
// - textureIndex: component 자기 텍스처 목록(TerrainWeightmapComponentLayout::textures)의 번호다.
// - channel: 0 – 3(R·G·B·A)이다.
struct TerrainWeightmapLayerChannel {
    int32 layerIndex = 0;
    int32 textureIndex = 0;
    int32 channel = 0;
};

} // namespace rocks
