#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderStaticLightingDesc.h>

#include "MaterialSceneDecals.h"

// 장면 LM(구운 라이트맵 — Docs/Design/Renderer 30.6.5절 RS7e1)이다. 장면 SC와 같은 카메라와 벽
// 둘(M_LitConstant)에서 왼쪽은 고품질, 오른쪽은 저품질 계수를 읽는다. 첫 프레임은 태양이 직접광을
// 구운 표시를 달아 벽에 라이트맵만 남고, 화소를 CPU
// 디코딩(StaticLighting/Lightmap/LightmapDecode.h)과 대조한다. 둘째 프레임은 태양이 그림자 채널을
// 받은 Stationary 광원이라 라이트맵에 태양 × 구운 mask가 더해진다(30.6.7절 RS7e2b). 오른쪽 벽은 그
// 채널이 없어 완전히 가려진 것으로 본다. 마지막 프레임은 라이트맵 없이 다시 놓아 태양이 벽을
// 비춘다(둘째 프레임의 기준이기도 하다).
//
// 그 사이의 네 프레임은 아래 반구만 빛나는 sky light를 더한다(30.6.9절 RS7e2d). SkyBaked는 확산이
// 라이트맵에 구워진 상태라 나머지 셋의 기준이다. SkyDynamic은 지금까지의 길로, SkyUnoccluded와
// SkyOccluded는 라이트맵 표본이 확산을 더한다. 왼쪽 벽만 하늘 가림이 있다.
namespace sandbox {

enum class LightmapSceneFrame : rocks::uint8 {
    Baked,
    Masked,
    SkyBaked,
    SkyDynamic,
    SkyUnoccluded,
    SkyOccluded,
    Unbaked,
    Count
};

inline constexpr rocks::uint32 LightmapSceneFrameCount =
    static_cast<rocks::uint32>(LightmapSceneFrame::Count);

// 0은 왼쪽 벽(고품질), 1은 오른쪽 벽(저품질)이다.
inline constexpr rocks::uint32 LightmapSceneSideCount = 2;
// atlas 가로와 세로(색 절반 + 방향 절반)다.
inline constexpr rocks::uint32 LightmapSceneAtlasSize = 16;

// 두 벽이 같이 쓰는 계수 텍스처 texel이다(품질마다 되돌리기 쌍이 다르다). 벽이 쓰는 자리 밖은 다른
// 값이라 자리 계산이 틀리면 색이 달라진다.
bool FillLightmapSceneTexels(rocks::Array<rocks::Color>& texels) noexcept;
// 두 벽이 같이 쓰는 정적 그림자 texel이다(크기는 계수 텍스처와 같다).
bool FillLightmapSceneShadowTexels(rocks::Array<rocks::Color>& texels) noexcept;
// 왼쪽 벽이 쓰는 하늘 가림 texel이다(크기는 계수 텍스처와 같다).
bool FillLightmapSceneSkyTexels(rocks::Array<rocks::Color>& texels) noexcept;
// atlas는 호출자가 채운다.
rocks::render::RenderStaticLightingDesc LightmapSceneLighting(rocks::uint32 side) noexcept;
rocks::render::RenderLightDesc LightmapSceneSun(LightmapSceneFrame frame) noexcept;
// 하늘 프레임이 아니면 sky light가 없다.
rocks::render::RenderSkyLightDesc LightmapSceneSky(LightmapSceneFrame frame) noexcept;

// frames는 프레임마다의 장면 색(RGBA16F, SpecifiedCaptureSceneSize)이다. readsMasks는 그 view가
// 구운 mask를 읽었는가다(RenderViewResult::readsStaticShadows). 읽지 못하는 형식에서는 태양이 동적
// 그림자로 벽을 모두 비춘다. readsSkyOcclusion은 그 형식·경로의 셰이더가 하늘 가림을 읽는가다.
void CheckLightmapScene(const rocks::Array<rocks::Array<rocks::uint8>>& frames, bool readsMasks,
                        bool readsSkyOcclusion, DecalCheck check) noexcept;

} // namespace sandbox
