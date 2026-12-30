#pragma once

#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

// 지형 엔진 콘텐츠의 고정 AssetId다(Docs/Design/Terrain 2.6절 TN2a 세부). 에셋은 엔진 콘텐츠
// `/Engine/Terrain/HoleLayer`(Engine/Content/Terrain/HoleLayer.rasset)이고 `asset-new
// TerrainLayerInfo /Engine/Terrain/HoleLayer layerName=Hole`로 만든 에디터 패키지다(id
// 81dfd10d-56ef-4e83-8afb-c6449c6562de). 지형이 Hard로 참조하므로 `Engine/Config/
// EngineContent.json5`의 requiredAssets에는 넣지 않는다(지형 없는 게임에 들지 않게). 시험
// Terrain_HoleLayerEngineAsset이 이 상수와 저장소 패키지를 대조한다. 패키지 형식 판을 올리면
// `asset-new --asset-id`(TNR16)로 같은 id에 다시 만든다 — 이 값은 그대로 둔다.
//
// 사용 예(칠 layer가 구멍 layer인지):
//   const bool hole = layerInfo.Id() == EngineTerrainHoleLayerId;
namespace rocks {

// 구멍 layer(UE ALandscapeProxy::VisibilityLayer)다. 칠하면 weight ≥ 2/3인 곳을 렌더·충돌에서 뺀다.
inline constexpr AssetId EngineTerrainHoleLayerId{
    Guid{0x81dfd10d56ef4e83ull, 0x8afbc6449c6562deull}};

// 구멍 layer의 layerName이다(같은 시험이 엔진 콘텐츠 값과 대조한다). 지형 색인의 칠 layer 사용
// 표가 이 이름의 빈 자리를 구멍 layer로 채운다(2.7절 TN2c2a — UE VisibilityLayer의 이름).
inline constexpr StringView EngineTerrainHoleLayerName{"Hole"};

} // namespace rocks
