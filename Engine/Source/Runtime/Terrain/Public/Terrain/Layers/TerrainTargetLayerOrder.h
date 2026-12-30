#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 편집기가 지형의 칠 layer 목록을 보이는 차례다(Docs/Design/Terrain 8.10.5절 — UE
// ELandscapeTargetLayerDisplayOrder). Terrain::targetLayerOrder가 쓴다. 보이는 차례만 정한다. 목록
// (TerrainProxy::targetLayers)의 차례와 섞은 결과는 그대로다.
ROCKS_ENUM()
enum class TerrainTargetLayerOrder : uint8 {
    // 목록에 더한 차례다.
    Default,
    // 이름 순이다.
    Alphabetical,
    // 섞기 방식, 섞기 묶음, 이름 순이다.
    BlendMethod,
    // 사람이 끌어서 정한 차례(Terrain::targetLayerCustomOrder)다.
    Custom
};

} // namespace rocks
