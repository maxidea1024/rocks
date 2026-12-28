#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Optional.h>
#include <TerrainTools/Patch/TerrainPatchTexture.h>
#include <TerrainTools/Patch/TerrainTexturePatchShape.h>

namespace rocks {

// 텍스처 패치의 높이나 칠 layer 하나가 병합에 넣는 값과 alpha다(Docs/Design/Terrain 15.5절).
struct TerrainPatchTextureLayer {
    TerrainPatchTexture value;
    // 없으면 alpha는 감쇠뿐이다.
    Optional<TerrainPatchTexture> alpha;
    TerrainTexturePatchShape shape;
    // 섞는 방식이다(TerrainAlphaCodec의 마커).
    uint8 blendFlags = 0;

    // 값을 읽지 못하는 까닭이다. None이면 읽을 수 있다.
    ErrorCode Failure() const noexcept {
        return value.failure == ErrorCode::None && alpha ? alpha->failure : value.failure;
    }

    // 정점 (x, y)의 alpha다. 감쇠와 alpha 텍스처의 곱이다. 값은 value.At이다.
    double AlphaAt(int32 x, int32 y) const noexcept {
        const double falloff = shape.AlphaAt(x, y);
        return falloff > 0.0 && alpha ? falloff * alpha->At(x, y) : falloff;
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
