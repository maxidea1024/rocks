#pragma once

#include <Base/Types.h>

namespace rocks::bake_texture {

// BakeTexture의 mip 하나다(크기와 texel 배열 안의 자리).
struct BakeTextureMip {
    uint32 sizeX = 0;
    uint32 sizeY = 0;
    // Texture3D의 깊이다(그 밖 1).
    uint32 sizeZ = 1;
    // BakeTexture::texels 안의 첫 texel 번호다(slice 0의 (0, 0)).
    usize firstTexel = 0;
};

} // namespace rocks::bake_texture
