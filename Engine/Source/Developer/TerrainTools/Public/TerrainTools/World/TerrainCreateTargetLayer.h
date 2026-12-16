#pragma once

#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

// 새 지형의 칠 layer 하나다(Docs/Design/Terrain 8.5절 TN2d3 — UE NewLandscape_Layers의
// FLandscapeImportLayer 이름·LayerInfo). CreateTerrain이 받은 순서대로 TerrainProxy::targetLayers에
// 넣는다.
//
// 사용 예:
//   const TerrainCreateTargetLayer layers[] = {{grassName, grassLayerInfo}, {rockName, AssetId{}}};
struct TerrainCreateTargetLayer {
    // 칠 layer 이름이다(None이면 CreateTerrain이 거부한다 — 대소문자 무시로 서로 달라야 한다).
    Name name;
    // 칠 layer 정의 에셋이다(null이면 아직 만들지 않은 layer — TN8이 만든다).
    AssetId layerInfo;
};

} // namespace rocks
