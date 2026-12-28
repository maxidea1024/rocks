#pragma once

#include <Terrain/Patches/TerrainPatchHeightEncoding.h>
#include <Terrain/Patches/TerrainTexturePatch.h>

namespace rocks {

// 부호화를 고를 때 놓는 두 값이다. 거짓이면 값을 그대로 둔다(UE ResetHeightEncodingMode).
inline bool DefaultPatchEncodingValues(TerrainPatchHeightEncoding encoding, double& zero,
                                       double& scale) noexcept {
    switch (encoding) {
    case TerrainPatchHeightEncoding::ZeroToOne:
        zero = TerrainTexturePatch::DefaultZeroToOneZero;
        scale = TerrainTexturePatch::DefaultZeroToOneScale;
        return true;
    case TerrainPatchHeightEncoding::WorldUnits:
        zero = 0.0;
        scale = 1.0;
        return true;
    case TerrainPatchHeightEncoding::NativePackedHeight:
        break;
    }

    return false;
}

} // namespace rocks
