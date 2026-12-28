#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>

#include "MaterialSceneVolumeLightmap.h"

// 장면 BT(투명과 물의 구운 조명 — Docs/Design/Renderer 30.7.4·30.7.5절 RS7e5b)이다. 장면 VL의
// 볼륨과 판 셋을 그대로 쓰고, 판의 머티리얼을 조명 방식마다 바꿔 그린다. 배경은 검정이다.
//
// 처음은 불투명 M_LitConstant다. 라이트맵 판의 기준이다: 투명 판이 받는 조도는 같은 자리의 불투명
// 판과 같아야 한다. 나머지 두 판은 볼륨의 CPU 조회를 그 방식의 SH band 수로 자른 값과 대조한다.
// 머티리얼마다 확산 배율이 다르므로, 가림 없는 하늘이 더한 빛 ÷ 하늘 조도를 배율로 쓴다.
namespace sandbox {

enum class BakedTranslucencySurface : rocks::uint8 {
    Opaque,
    VolumetricNonDirectional,
    VolumetricDirectional,
    // Surface TranslucencyVolume이다.
    SurfaceVolume,
    PerVertexNonDirectional,
    PerVertexDirectional,
    // 화소마다 직접광을 더하는 Surface ForwardShading이다(Additive).
    SurfacePerPixel,
    Water,
    Count
};

inline constexpr rocks::uint32 BakedTranslucencySurfaceCount =
    static_cast<rocks::uint32>(BakedTranslucencySurface::Count);

enum class BakedTranslucencyFrame : rocks::uint8 {
    // 볼륨과 라이트맵만 있다.
    Baked,
    // 확산이 구워진 하늘, 가림 없이 더하는 하늘, 가림을 곱해 더하는 하늘이다.
    SkyBaked,
    SkyDynamic,
    SkyOccluded,
    // SkyOccluded에서 하늘 반사를 구운 조도와 섞는다.
    SkyMixed,
    // 가려지지 않은 태양과 채널 0을 받은 Stationary 태양이다.
    SunFull,
    SunMasked,
    // 표지 없는 판이 holdout이다. 나머지 판은 Baked와 같아야 한다.
    Holdout,
    Count
};

inline constexpr rocks::uint32 BakedTranslucencyFrameCount =
    static_cast<rocks::uint32>(BakedTranslucencyFrame::Count);

// 광원과 하늘을 정하는 장면 VL의 프레임이다.
VolumeLightmapSceneFrame BakedTranslucencyLighting(BakedTranslucencyFrame frame) noexcept;
rocks::render::ViewDesc MakeBakedTranslucencyView(rocks::render::RenderPath path,
                                                  BakedTranslucencyFrame frame) noexcept;

struct BakedTranslucencySceneTraits {
    bool deferred = false;
    // 그 view가 구운 mask를 읽었는가다(RenderViewResult::readsStaticShadows).
    bool readsMasks = false;
    // 이 형식의 TranslucentPass가 정적 조명 정책을 갖는가다(StaticLightingPassFitsFormat).
    bool fitsTranslucentPolicy = false;
    // 하늘 프레임이 읽은 조도다.
    VolumeLightmapSceneSkySh sky;
};

// images는 표면마다 BakedTranslucencyFrameCount개씩의 장면 색(RGBA16F,
// SpecifiedCaptureSceneSize)이다.
void CheckBakedTranslucencyScene(const rocks::Array<rocks::Array<rocks::uint8>>& images,
                                 const VolumeLightmapSceneVolume& volume,
                                 const BakedTranslucencySceneTraits& traits,
                                 DecalCheck check) noexcept;

} // namespace sandbox
