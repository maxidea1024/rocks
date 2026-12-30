#pragma once

#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <StaticLighting/Lightmap/LightmapTextureKind.h>

namespace rocks::bake_publish {

// 이번 게시가 만든 텍스처 하나다.
struct SavedLightmapTexture {
    explicit SavedLightmapTexture(Allocator& allocator) noexcept : path(allocator) {
    }

    AssetId id;
    String path;
    // LevelLightingData::atlases의 번호와 그 안의 종류다.
    uint32 atlas = 0;
    LightmapTextureKind kind = LightmapTextureKind::HqCoefficients;
};

} // namespace rocks::bake_publish
