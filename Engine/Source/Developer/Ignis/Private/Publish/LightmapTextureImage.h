#pragma once

#include <Core/Containers/Array.h>
#include <StaticLighting/Lightmap/LightmapTextureKind.h>
#include <Texture/TextureSource.h>

namespace rocks::bake_publish {

// 저장할 텍스처 하나의 원본이다. 배열은 mip 사슬 전체다.
struct LightmapTextureImage {
    LightmapTextureKind kind = LightmapTextureKind::HqCoefficients;
    TextureSourceFormat format = TextureSourceFormat::RGBA8;
    uint32 width = 0;
    uint32 height = 0;
    Array<uint8>* texels = nullptr;
};

} // namespace rocks::bake_publish
