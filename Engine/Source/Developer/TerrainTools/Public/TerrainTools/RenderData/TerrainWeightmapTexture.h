#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <TerrainTools/RenderData/TerrainWeightmapChannelOwner.h>

namespace rocks {

// 묶음 weightmap 텍스처 한 장의 channel 사용이다(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 5·6 —
// UE FWeightmapTextureAllocation·ULandscapeWeightmapUsage).
//
// - creatorCoordinate: 이 텍스처를 만든 component의 묶음 격자 좌표다(거리 비교 기준).
// - channelsInUse: 쓴 channel 수다. channel 0 – channelsInUse − 1만 주인이 있다.
// - channels: channel 0 – 3(R·G·B·A)의 주인이다.
struct TerrainWeightmapTexture {
    // 텍스처 한 장의 channel 수(R·G·B·A)다.
    static constexpr int32 ChannelCount = 4;

    IntVec2 creatorCoordinate;
    int32 channelsInUse = 0;
    TerrainWeightmapChannelOwner channels[ChannelCount];
};

} // namespace rocks
