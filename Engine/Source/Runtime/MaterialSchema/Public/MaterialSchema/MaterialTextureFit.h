#pragma once

#include <GraphicsTypes/TextureDimension.h>
#include <MaterialSchema/MaterialTextureKind.h>

namespace rocks::material {

// 셰이더가 읽는 텍스처 종류(MaterialArtifact::textures[k].kind)의 자리에 dimension 텍스처를 묶을 수
// 있는가다(Docs/Design/Renderer 21.13.1절). 예:
// MaterialTextureFits(MaterialTextureKind::TextureCube, graphics::TextureDimension::Texture2D)는
// 거짓이다. 차원이 다른 텍스처를 묶으면 장치가 형식 예외를 내므로 텍스처를 넘기는 쪽과 묶는 쪽이
// 함께 이 함수를 본다. External은 셰이더가 2D로 읽는다. SparseVolumeTexture와
// RuntimeVirtualTexture 자리는 텍스처 하나를 받지 않고, 종류를 모르는 자리(None)도 받지 않는다.
constexpr bool MaterialTextureFits(MaterialTextureKind kind,
                                   graphics::TextureDimension dimension) noexcept {
    switch (kind) {
    case MaterialTextureKind::Texture2D:
    case MaterialTextureKind::External:
        return dimension == graphics::TextureDimension::Texture2D;
    case MaterialTextureKind::TextureCube:
        return dimension == graphics::TextureDimension::TextureCube;
    case MaterialTextureKind::Texture2DArray:
        return dimension == graphics::TextureDimension::Texture2DArray;
    case MaterialTextureKind::TextureCubeArray:
        return dimension == graphics::TextureDimension::TextureCubeArray;
    case MaterialTextureKind::Texture3D:
        return dimension == graphics::TextureDimension::Texture3D;
    case MaterialTextureKind::None:
    case MaterialTextureKind::SparseVolumeTexture:
    case MaterialTextureKind::RuntimeVirtualTexture:
        return false;
    }

    return false;
}

} // namespace rocks::material
