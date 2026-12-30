#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

// 새 지형의 칠 layer 하나다(Docs/Design/Terrain 8.5절 TN2d3 — UE NewLandscape_Layers의
// FLandscapeImportLayer 이름·LayerInfo·LayerData). CreateTerrain이 받은 순서대로
// TerrainProxy::targetLayers에 넣는다.
//
// 사용 예:
//   const TerrainCreateTargetLayer layers[] = {
//       {.name = grassName, .layerInfo = grassLayerInfo, .weights = grassWeights.View()},
//       {.name = rockName}};
struct TerrainCreateTargetLayer {
    // 칠 layer 이름이다(None이면 CreateTerrain이 거부한다 — 대소문자 무시로 서로 달라야 한다).
    Name name;
    // 칠 layer 정의 에셋이다(null이면 아직 만들지 않은 layer). null이 아니면 서로 달라야 한다.
    // 같으면 CreateTerrain이 거부한다.
    AssetId layerInfo = {};
    // 처음 edit layer에 칠할 weight다(8.10.6절). 지형 전체 정점의 값(행 우선, heights와 같은
    // 수)이고 비면 칠하지 않는다. 모두 0인 component에는 weight 평면을 만들지 않는다. 값이 있는데
    // layerInfo가 null이거나 수가 다르면 CreateTerrain이 InvalidArgument로 거부한다. 호출 동안만
    // 쓴다.
    Span<const uint8> weights = {};
};

} // namespace rocks
