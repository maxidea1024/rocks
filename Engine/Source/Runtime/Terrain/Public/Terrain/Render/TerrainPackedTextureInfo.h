#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Terrain/Render/TerrainPackedTextureKind.h>

namespace rocks {

// 압축한 지형 텍스처의 헤더 값이다(TerrainTextureCodec::ReadInfo가 낸다).
struct TerrainPackedTextureInfo {
    TerrainPackedTextureKind kind = TerrainPackedTextureKind::Heightmap;
    // mip 0의 texel 수다.
    IntVec2 size{};
    int32 mipCount = 0;

    bool operator==(const TerrainPackedTextureInfo&) const noexcept = default;
};

} // namespace rocks
