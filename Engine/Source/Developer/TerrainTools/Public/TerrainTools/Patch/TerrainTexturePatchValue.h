#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Patch/TerrainPatchHeightTexture.h>
#include <TerrainTools/Patch/TerrainPatchWeightTexture.h>

namespace rocks {

// 텍스처 패치를 지형 정점 공간의 값으로 굳힌 것이다(Docs/Design/Terrain 15.5절). 지형을 바꾸는 것만
// 든다.
struct TerrainTexturePatchValue {
    Optional<TerrainPatchHeightTexture> height;
    // 칠 layer마다 하나다.
    Array<TerrainPatchWeightTexture> weights{TerrainAllocator()};
    // weights의 칠 layer다(같은 순서).
    Array<AssetId> paintLayers{TerrainAllocator()};

    // paintLayer를 칠하는 것이다. 없으면 null이다.
    const TerrainPatchWeightTexture* FindWeight(const AssetId& paintLayer) const noexcept {
        for (const TerrainPatchWeightTexture& weight : weights) {
            if (weight.paintLayer == paintLayer) {
                return &weight;
            }
        }

        return nullptr;
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
