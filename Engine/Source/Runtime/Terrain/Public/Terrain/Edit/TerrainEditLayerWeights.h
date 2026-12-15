#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// edit layer 하나에 든 칠 layer 하나의 weight 평면이다(Docs/Design/Terrain 2.3절
// `layers[i].weights`). 평면은 component 정점 (CSQ + 1)²개를 행 우선(y 바깥, x 안)으로 둔다.
//
// - weights: 정점마다 0–255(255 = weight 1).
// - alpha: 비어 있으면 없음(표준 layer — alpha 1, 더하기). 있으면 정점마다 상위 14 bit alpha·하위
//   2 bit 섞기 표지(UE PackWeightAlpha — LandscapeCommon.ush:79–93)이고 alpha 섞기 layer만 쓴다.
//
// 에디터 데이터 빌드에만 있다(편집 원천 — 쿠킹 게임에는 없다). 평면은 Terrain 모듈 할당기를 쓴다.
struct TerrainEditLayerWeights {
    AssetId layerInfo;
    Array<uint8> weights{TerrainAllocator()};
    Array<uint16> alpha{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
