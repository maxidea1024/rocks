#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Object/AssetId.h>

namespace rocks {

// 충돌 데이터 만들기에 넣는 component 칠 layer 하나다(Docs/Design/Terrain 4.6절 4 — UE
// UpdateCollisionLayerData의 후보 layer). 목록은 component weightmapLayerAllocations 순서이고 그
// 순서가 우세 layer 번호(componentLayerInfos)가 된다.
//
// - layerInfo: 칠 layer info id다. 빈 id는 후보가 아니다(UE LayerInfo != nullptr).
// - weights: 병합 weight 평면이다(component 정점 (componentSizeQuads + 1)²개, 행 우선).
//
// 사용 예:
//   const TerrainCollisionLayerWeights layers[2] = {{grassId, grass.View()},
//                                                   {EngineTerrainHoleLayerId, hole.View()}};
//   input.layers = Span<const TerrainCollisionLayerWeights>(layers);
//
// 수명: 평면 byte를 빌려 볼 뿐이다. 만들기 호출이 끝날 때까지 평면이 살아 있어야 한다.
struct TerrainCollisionLayerWeights {
    AssetId layerInfo{};
    Span<const uint8> weights;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
