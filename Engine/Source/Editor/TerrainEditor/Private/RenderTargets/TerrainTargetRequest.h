#pragma once

#include "TerrainTargetOperation.h"

#include <Core/Text/String.h>
#include <Terrain/TerrainAllocator.h>
#include <World/Terrain/TerrainHeightChannels.h>

namespace rocks {

// 지형과 render target 사이의 주고받기 하나다(Docs/Design/Terrain 17.6절).
struct TerrainTargetRequest {
    TerrainTargetOperation operation = TerrainTargetOperation::ExportHeights;
    // render target 에셋의 논리 경로다("/Game/Textures/RT_Height").
    String target{TerrainAllocator()};
    // Outliner의 이름이다. 비어 있으면 하나뿐인 지형이다.
    String terrain{TerrainAllocator()};
    // edit layer의 이름이다. 비어 있으면 가져오기는 맨 아래 layer, 내보내기는 병합한 값이다.
    String layer{TerrainAllocator()};
    // 칠 layer의 이름이다. weight일 때만 쓴다.
    String paint{TerrainAllocator()};
    // 높이일 때만 쓴다.
    TerrainHeightChannels channels = TerrainHeightChannels::RedGreen;
};

} // namespace rocks
