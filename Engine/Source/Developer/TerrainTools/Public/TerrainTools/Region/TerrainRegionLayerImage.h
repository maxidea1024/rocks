#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Object/AssetId.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

namespace rocks {

// MakeTerrainRegionClip이 복사본에 넣을 칠 layer 하나다(Docs/Design/Terrain 8.10.6절). image는
// 빌리고 null이 아니며, 높이의 그림과 크기가 같아야 한다.
struct TerrainRegionLayerImage {
    AssetId layerInfo;
    const TerrainWeightImage* image = nullptr;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
