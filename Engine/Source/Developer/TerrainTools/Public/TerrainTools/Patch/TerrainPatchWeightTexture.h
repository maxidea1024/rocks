#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Object/AssetId.h>
#include <TerrainTools/Patch/TerrainPatchTextureLayer.h>

namespace rocks {

// 텍스처 패치가 칠하는 layer 하나다(Docs/Design/Terrain 15.5절 — UE
// ApplyLandscapeTextureWeightPatch).
struct TerrainPatchWeightTexture {
    // 칠 layer 정의 에셋이다. 구멍이면 EngineTerrainHoleLayerId다.
    AssetId paintLayer;
    TerrainPatchTextureLayer layer;

    // 정점 (x, y)의 weight다. 텍스처 값 0–1이 0–255다.
    ROCKS_TERRAINTOOLS_API uint8 WeightAt(int32 x, int32 y) const noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
