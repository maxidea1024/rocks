#pragma once

#include <Base/Types.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks::ignis {

// 할당 파일이 담은 층의 bit다. 파일에 적히므로 값을 바꾸지 않는다.
inline constexpr uint32 BakedHighQualityLayer = 1u << 0;
inline constexpr uint32 BakedLowQualityLayer = 1u << 1;
inline constexpr uint32 BakedSkyOcclusionLayer = 1u << 2;
// AO material mask의 자리다(IG11). 지금은 쓰지 않는다.
inline constexpr uint32 BakedAoMaterialMaskLayer = 1u << 3;
// 그림자 채널 0의 자리다. 채널 c는 c칸 왼쪽이다.
inline constexpr uint32 BakedShadowLayerShift = 4;
inline constexpr uint32 BakedShadowLayers = uint32{StaticShadowChannelMaskBits}
                                            << BakedShadowLayerShift;

constexpr uint32 BakedShadowLayer(uint32 channel) noexcept {
    return 1u << (BakedShadowLayerShift + channel);
}

// texel마다의 덮음 byte에서 라이트맵의 bit다. 그림자 채널의 bit는 BakedShadowLayer와 같다.
inline constexpr uint8 BakedLightmapCoverage = 1u << 0;

} // namespace rocks::ignis
