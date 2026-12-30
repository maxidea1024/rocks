#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RendererSystemSettings.h>

// 장면 RI(히트에서 조명 — Docs/Design/RayScene 8.4절)다. 카메라 앞의 거울이 카메라 뒤의 표면들을
// 비춘다. 거울 건너편에 대칭으로 놓은 카메라로 같은 표면을 래스터로 그리면 반사와 같은 그림이
// 나온다(좌우만 뒤집힌다). 추적한 반사의 층을 그 그림과 픽셀마다 견준다. 벽의 표면들은 카드가
// 없어 surface cache로는 검정이다. 위쪽의 둘째 거울은 첫 거울과 마주 본다. 그것을 보면 벽이 두 번
// 비치므로, 두 번 튕기는 반사(8.4.7절)를 두 거울에 대칭으로 옮긴 카메라의 래스터와 견준다. 끝의 두
// 그림은 간접광 없이 광선 추적 반사(9.2절)만 켠다. 장치가 광선을 쏘지 못하면 그리지 않는다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId RadiaHitLightingSceneId{83, 1, 0};
inline constexpr rocks::IntVec2 RadiaHitLightingSceneSize{192, 144};

enum class RadiaHitLightingObject : rocks::uint8 {
    // 카메라 앞의 거울(M_SsrMirror)이다.
    Mirror,
    // 카드가 있는 cube(M_LitConstant)다. 벽의 아래 가운데에 그림자를 드리운다.
    Caster,
    // 여기부터 벽의 사각형이다: M_LitConstant 둘, M_Subsurface, M_UnlitConstant, 뒤에서 보는
    // M_LitTwoSided, M_TwoSidedFoliage.
    Spotted,
    Shadowed,
    Subsurface,
    Unlit,
    TwoSided,
    Foliage,
    // 첫 거울과 마주 보는 거울(M_SsrMirror)이다. 앞의 그림들에는 보이지 않는다.
    SecondMirror
};

inline constexpr rocks::uint32 RadiaHitLightingObjects = 9;
inline constexpr rocks::uint32 RadiaHitLightingLights = 4;

// 견주는 그림이다. 순서대로 그린다.
enum class RadiaHitLightingImage : rocks::uint8 {
    // 대칭인 카메라의 래스터다. 앞의 것은 광원이 그림자를 드리우지 않는다.
    OpenRaster,
    ShadowRaster,
    // 추적한 반사다: surface cache, 히트에서 조명(그림자 방식 2, 1, 0).
    SurfaceCache,
    AreaShadows,
    CenterShadows,
    NoShadows,
    // 둘째 거울을 보는 카메라를 두 거울에 대칭으로 옮긴 래스터와, 한 번·두 번 튕기는 반사다. 앞의
    // 것은 CVar가, 뒤의 것은 view의 설정이 히트에서 조명을 켠다(8.4.8절).
    BouncedRaster,
    OneBounce,
    TwoBounces,
    // 간접광 없이 ReflectionMethod::RayTraced로 추적한 반사다. Radia의 광선 추적은 꺼 둔다. 뒤의
    // 것은 색이 균일한 하늘을 더한다.
    Standalone,
    StandaloneSky
};

inline constexpr rocks::uint32 RadiaHitLightingImages = 11;

struct RadiaHitLightingStep {
    RadiaHitLightingImage image = RadiaHitLightingImage::OpenRaster;
    // 이 프레임의 그림을 읽는다. 거짓이면 준비나 누적을 기다린다.
    bool reads = false;

    constexpr bool IsRaster() const noexcept {
        return image <= RadiaHitLightingImage::ShadowRaster ||
               image == RadiaHitLightingImage::BouncedRaster;
    }

    constexpr bool LooksAtSecondMirror() const noexcept {
        return image >= RadiaHitLightingImage::BouncedRaster &&
               image <= RadiaHitLightingImage::TwoBounces;
    }

    constexpr bool IsStandalone() const noexcept {
        return image >= RadiaHitLightingImage::Standalone;
    }

    constexpr bool HasSky() const noexcept {
        return image == RadiaHitLightingImage::StandaloneSky;
    }

    constexpr bool CastsShadows() const noexcept {
        return image != RadiaHitLightingImage::OpenRaster;
    }
};

rocks::uint32 RadiaHitLightingSceneFrames() noexcept;
RadiaHitLightingStep RadiaHitLightingSceneStepOf(rocks::uint32 frame) noexcept;

// cube와 사각형은 한 변이 100 cm다.
rocks::Mat4d RadiaHitLightingTransform(RadiaHitLightingObject object) noexcept;
// 방향광, 점, 스폿, 잎 뒤의 점(그림자 없음)이다.
rocks::render::RenderLightDesc RadiaHitLightingLight(rocks::uint32 light,
                                                     bool castsShadows) noexcept;
// 균일한 하늘의 색이다.
rocks::Vec3 RadiaHitLightingSky() noexcept;
rocks::render::ViewDesc MakeRadiaHitLightingView(const RadiaHitLightingStep& step) noexcept;
rocks::render::RendererSystemSettings
RadiaHitLightingSettings(const RadiaHitLightingStep& step) noexcept;

using RadiaHitLightingCheckFn = void (*)(bool, const char*) noexcept;

struct RadiaHitLightingReadback {
    explicit RadiaHitLightingReadback(rocks::Allocator& allocator) noexcept : images(allocator) {
    }

    // RadiaHitLightingImage 순서의 RGBA16Float 그림(줄 사이 빈 곳 없음)이다. 래스터는 후처리 앞의
    // 장면 색이고 나머지는 추적한 반사의 층이다.
    rocks::Array<rocks::Array<rocks::uint8>> images;
};

void CheckRadiaHitLightingScene(const RadiaHitLightingReadback& run,
                                RadiaHitLightingCheckFn check) noexcept;

} // namespace sandbox
