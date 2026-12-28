#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <TerrainTools/Patch/TerrainPatchTextureLayer.h>

namespace rocks {

// 텍스처 패치의 높이다(Docs/Design/Terrain 15.5절 — UE ApplyLandscapeTextureHeightPatch).
struct TerrainPatchHeightTexture {
    TerrainPatchTextureLayer layer;
    // heightmap 값 = 32768 + scale · (텍스처 값 − zero) + offset.
    double scale = 1.0;
    double zero = 0.0;
    double offset = 0.0;

    // 정점 (x, y)의 heightmap 값이다. 범위 밖은 자른다.
    ROCKS_TERRAINTOOLS_API uint16 HeightAt(int32 x, int32 y) const noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
