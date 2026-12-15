#pragma once

#include <Base/Types.h>

namespace rocks {

// weightmap 텍스처 channel 하나의 주인이다(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 6 — UE
// ULandscapeWeightmapUsage::ChannelUsage).
//
// - componentIndex: 배치 입력 component 번호다. 쓰지 않는 channel은 NoOwner다.
// - layerIndex: 그 component 입력의 칠 layer 번호다. 쓰지 않는 channel은 NoOwner다.
struct TerrainWeightmapChannelOwner {
    static constexpr int32 NoOwner = -1;

    int32 componentIndex = NoOwner;
    int32 layerIndex = NoOwner;
};

} // namespace rocks
