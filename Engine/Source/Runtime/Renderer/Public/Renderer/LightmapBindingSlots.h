#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 라이트맵 정책 그리기가 묶는 atlas 텍스처 수다(계수, 정적 그림자, 하늘 가림 —
// Docs/Design/Renderer 30.6.4·30.6.7·30.6.9절). 이름은 StaticLighting/LightmapSample.rsh와 같다.
inline constexpr uint32 LightmapTextureCount = 3;
inline constexpr uint32 LightmapCoefficientsTexture = 0;
inline constexpr uint32 LightmapStaticShadowTexture = 1;
inline constexpr uint32 LightmapSkyOcclusionTexture = 2;

// 라이트맵 atlas의 픽셀 단계 자리다. 셰이더가 읽지 않는 텍스처는 "없음"이다.
struct LightmapBindingSlots {
    uint32 textures[LightmapTextureCount] = {0xFFFF'FFFFu, 0xFFFF'FFFFu, 0xFFFF'FFFFu};
    uint32 samplers[LightmapTextureCount] = {0xFFFF'FFFFu, 0xFFFF'FFFFu, 0xFFFF'FFFFu};
};

} // namespace rocks::render
