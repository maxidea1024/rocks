#pragma once

#include <Core/Containers/Array.h>
#include <Object/AssetId.h>

namespace rocks::ignis {

// atlas 하나의 texel 상태다.
struct LightmapTexelMarkAtlas {
    explicit LightmapTexelMarkAtlas(Allocator& allocator) noexcept : marks(allocator) {
    }

    // 게시한 HQ 계수 텍스처의 id다(LightmapAtlas::hqCoefficients). 다시 구우면 바뀐다.
    AssetId texture;
    // atlas의 크기다. HQ 텍스처의 높이는 이 두 배다.
    uint32 width = 0;
    uint32 height = 0;
    // texel마다 LightmapTexelMark다. 행 우선이고 빈틈이 없다.
    Array<uint8> marks;
};

} // namespace rocks::ignis
