#pragma once

#include <Base/Types.h>

namespace rocks {

// 변경 기록(TerrainChangeRecord)이 가리키는 편집 원천 평면이다(Docs/Design/Terrain 5.5절·5.7절).
//
// - Heights: edit layer 높이(TerrainEditLayerData::heights, 16 bit).
// - HeightAlpha: edit layer height alpha(TerrainEditLayerData::heightAlpha, 16 bit).
// - Weights: edit layer 칠 layer weight(TerrainEditLayerWeights::weights, 8 bit).
enum class TerrainChangePlane : uint8 {
    Heights,
    HeightAlpha,
    Weights
};

} // namespace rocks
