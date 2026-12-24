#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 정적 조명 정책 그리기가 묶는 텍스처다(Docs/Design/Renderer 30.6.4·30.6.7·30.6.9·30.6.10절). 앞의
// LightmapTextureCount장은 라이트맵 atlas(계수, 정적 그림자, 하늘 가림), 나머지는 장면의 볼륨
// 라이트맵(쌓은 층, ambient)이다. 이름은
// StaticLighting/LightmapSample.rsh·VolumeLightmapSample.rsh와 같다.
inline constexpr uint32 LightmapCoefficientsTexture = 0;
inline constexpr uint32 LightmapStaticShadowTexture = 1;
inline constexpr uint32 LightmapSkyOcclusionTexture = 2;
inline constexpr uint32 LightmapTextureCount = 3;
inline constexpr uint32 VolumeLightmapStackTexture = 3;
inline constexpr uint32 VolumeLightmapAmbientTexture = 4;
inline constexpr uint32 StaticLightingTextureCount = 5;

// 픽셀 단계 자리다. 셰이더가 선언하지 않은 텍스처는 "없음"이다. 한 셰이더는 한 정책의 텍스처만
// 선언한다.
struct StaticLightingBindingSlots {
    uint32 textures[StaticLightingTextureCount] = {0xFFFF'FFFFu, 0xFFFF'FFFFu, 0xFFFF'FFFFu,
                                                   0xFFFF'FFFFu, 0xFFFF'FFFFu};
    uint32 samplers[StaticLightingTextureCount] = {0xFFFF'FFFFu, 0xFFFF'FFFFu, 0xFFFF'FFFFu,
                                                   0xFFFF'FFFFu, 0xFFFF'FFFFu};
};

} // namespace rocks::render
