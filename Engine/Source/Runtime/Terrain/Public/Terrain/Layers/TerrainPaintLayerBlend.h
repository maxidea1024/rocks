#pragma once

#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <Terrain/Layers/TerrainLayerBlendMethod.h>

namespace rocks {

// 칠 layer 하나를 병합할 때 필요한 섞기 값이다(Docs/Design/Terrain 2.6절 — UE
// ULandscapeLayerInfoObject의 BlendMethod·BlendGroup과 구멍 layer 여부). 칠 layer 정의 에셋
// (TerrainLayerInfo, TN2)의 필드 가운데 병합이 읽는 것만 묶은 값이다. 병합(TerrainMerge)과 편집
// 원천은 칠 layer를 layerInfo(에셋 id)로 가리킨다.
//
// 구멍 layer는 layer 사이 섞기(FinalWeightBlending·PremultipliedAlphaBlending)에서 늘 빠진다(UE
// EWeightmapTargetLayerFlags::IsVisibilityLayer — LandscapeEditLayersWeightmaps.usf:104–125).
//
// 사용 예:
//   TerrainPaintLayerBlend grass;
//   grass.layerInfo = grassLayerId;
//   grass.blendMethod = TerrainLayerBlendMethod::FinalWeightBlending;
//   const bool normalized = grass.IsFinalWeightBlended();   // true
struct TerrainPaintLayerBlend {
    AssetId layerInfo;
    // 칠 layer 이름이다(UE LayerName). 섞기에는 쓰지 않고 weightmap 배치에 적힌다(14.7.1절).
    Name layerName;
    TerrainLayerBlendMethod blendMethod = TerrainLayerBlendMethod::None;
    // PremultipliedAlphaBlending layer의 묶음 이름이다. 같은 이름끼리 한 묶음이고 빈 이름도 한
    // 묶음이다(UE BlendGroup FName).
    Name blendGroup;
    // 구멍 layer(UE visibility layer)인지다. 렌더는 weight ≥ 2/3인 픽셀을 버린다(3.5절).
    bool hole = false;

    // 모든 edit layer 뒤 정규화에 드는지다(구멍 layer는 빠진다).
    constexpr bool IsFinalWeightBlended() const noexcept {
        return !hole && blendMethod == TerrainLayerBlendMethod::FinalWeightBlending;
    }

    // edit layer마다 묶음 섞기에 드는지다(구멍 layer는 빠진다).
    constexpr bool IsPremultipliedAlphaBlended() const noexcept {
        return !hole && blendMethod == TerrainLayerBlendMethod::PremultipliedAlphaBlending;
    }
};

} // namespace rocks
