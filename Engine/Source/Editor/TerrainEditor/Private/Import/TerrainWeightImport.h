#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Object/AssetId.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

namespace rocks {

// ApplyTerrainImport가 넣을 칠 layer 하나다. image는 빌리고 null이 아니다.
struct TerrainWeightImport {
    AssetId layerInfo;
    const TerrainWeightImage* image = nullptr;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
