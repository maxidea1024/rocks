#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Edit/TerrainEditLayerState.h>

namespace rocks {

// World 편집 묶음(TerrainWorldEdit)이 주인 Terrain의 edit layer 하나에서 읽은 값이다(Docs/Design/
// Terrain 2.7절 TN2d1 세부 — TN1e TerrainEditLayerState에는 weight 쪽이 없어 함께 담는다).
//
// - state: 높이 병합·편집 접근에 쓰는 상태(MakeTerrainEditLayerState — 5.2절 TN2a).
// - weightAlpha: weight 병합의 edit layer alpha(TerrainEditLayer::AlphaForTargetType(Weightmap) —
//   지원하지 않는 layer는 1).
// - subtractiveLayers: 이 edit layer가 빼기로 섞는 칠 layer id(TerrainEditLayer::subtractiveLayers
//   순서 그대로 — null은 묶음을 열 때 거부한다).
//
// 사용 예:
//   const TerrainWorldEditLayer& layer = edit.LayerAt(0);
//   const bool subtract = layer.IsSubtractive(rockLayer);
//
// 소유: 목록은 Terrain 모듈 할당기를 쓴다. 이동만 된다(묶음이 들고 있다).
struct TerrainWorldEditLayer {
    // layerInfo가 빼기 목록에 있는지다. 선형 탐색이다(목록은 보통 몇 개다).
    bool IsSubtractive(const AssetId& layerInfo) const noexcept {
        return subtractiveLayers.Contains(layerInfo);
    }

    TerrainEditLayerState state;
    float weightAlpha = 1.0f;
    Array<AssetId> subtractiveLayers{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
