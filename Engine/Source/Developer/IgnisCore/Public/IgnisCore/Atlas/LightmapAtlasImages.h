#pragma once

#include <Core/Containers/Array.h>
#include <IgnisCore/Atlas/LightmapAtlasSize.h>

namespace rocks::ignis {

// atlas 하나의 텍스처 원본들이다. 배열은 mip 사슬 전체의 byte이고(LightmapMipChain), atlas에 없는
// 층의 배열은 비어 있다.
struct LightmapAtlasImages {
    explicit LightmapAtlasImages(Allocator& allocator) noexcept
        : hqCoefficients(allocator), lqCoefficients(allocator), skyOcclusion(allocator),
          staticShadow(allocator) {
    }

    LightmapAtlasSize size;
    // size.width × (size.height × 2)인 RGBA8이다. 위 절반이 색, 아래 절반이 방향이다.
    Array<uint8> hqCoefficients;
    Array<uint8> lqCoefficients;
    // size.width × size.height인 RGBA8이다.
    Array<uint8> skyOcclusion;
    // size.width × size.height다. 채널 0만 쓰면 texel마다 1 byte(G8), 아니면 RGBA8이고 채널 0–3은
    // R·G·B·A다.
    Array<uint8> staticShadow;
    uint32 shadowBytesPerTexel = 0;
};

} // namespace rocks::ignis
