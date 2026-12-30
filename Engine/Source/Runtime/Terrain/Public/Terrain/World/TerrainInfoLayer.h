#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

// 지형 색인의 칠 layer 사용 테이블 항목이다(Docs/Design/Terrain 2.7절 TN2c2a — UE
// FLandscapeInfoLayerSettings, L/Classes/LandscapeInfo.h:66–100). 주인 Terrain의 targetLayers
// 항목 하나에서 만든다.
//
// - layerName: 칠 layer 이름(targetLayers의 키).
// - layerInfo: 칠 layer 정의 에셋 id다. null이면 이름만 있는 자리다(UE placeholder — 아직 layer
//   info를 고르지 않았다). 이름이 구멍 layer 이름인 빈 자리는 구멍 layer id로 채워져 있다.
//
// 사용 예:
//   if (const TerrainInfoLayer* layer = info->FindLayer(name)) {
//       const bool hole = layer->layerInfo == EngineTerrainHoleLayerId;
//   }
//
// 에디터 데이터 빌드에만 있다. 수명: TerrainInfo가 갖고, 테이블을 다시 만들면(주인
// 등록·targetLayers 편집·undo·주인 해제) 바뀐다.
struct TerrainInfoLayer {
    Name layerName{};
    AssetId layerInfo{};

    friend bool operator==(const TerrainInfoLayer&, const TerrainInfoLayer&) noexcept = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
