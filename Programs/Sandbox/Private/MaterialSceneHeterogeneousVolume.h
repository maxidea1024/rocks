#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/RenderView.h>

// 장면 HV(이종 볼륨 단일 산란 — Docs/Design/Renderer 47.5b절 HV2)다. 카메라(x 100)가 +X를 보고, 하늘
// 0·안개 없는 장면 가운데에 Volume 상수 머티리얼(M_VolumeConstant — 소멸 0.002/local unit) 이종
// 볼륨 하나(해상도 16³, pivot 중심, world 중심 (2100, 0, 0), local unit = 37.5 cm — world 반 크기
// 300)를 둔다. 해(위)는 그림자 맵 없이 볼륨 그림자만 켠다.
namespace sandbox {

inline constexpr rocks::uint32 HeterogeneousVolumeSceneRunCount = 8;

// run 종류다: 볼륨 없음(기준), 볼륨(Deferred — 기본 조명 캐시 in-scattering), show flag 끔, Forward+
// view, 숨긴 볼륨, 조명 캐시 끔(방식 0), 투과율 캐시(방식 1 — 47.5c절 HV3), 축소 2(업샘플 bilinear·필터
// Gaussian 3×3 — 47.5d절 HV5). runner는 jitter·CLOD를 끈다(CPU 참조와 같은 step).
enum class HeterogeneousVolumeSceneMode : rocks::uint8 {
    NoVolume,
    Volume,
    ShowFlagOff,
    ForwardPlus,
    Hidden,
    LightingCacheOff,
    TransmittanceCache,
    Downsampled
};

// run의 조명 캐시 방식 값이다(scalability Cinematic에서 — 47.5c절).
rocks::int32 HeterogeneousVolumeSceneCacheMode(HeterogeneousVolumeSceneMode mode) noexcept;

inline const rocks::Vec3d HeterogeneousVolumeSceneCenter(2100.0, 0.0, 0.0);
inline constexpr double HeterogeneousVolumeSceneWorldPerLocal = 37.5;
inline constexpr rocks::int32 HeterogeneousVolumeSceneResolution = 16;
rocks::render::RenderLightDesc HeterogeneousVolumeSceneSun() noexcept;
rocks::render::RenderHeterogeneousVolumeDesc
HeterogeneousVolumeSceneVolume(rocks::render::RenderMaterialId material, bool visible) noexcept;

// run readback이다: 장면 색(RGBA16Float)과 view다.
struct HeterogeneousVolumeSceneReadback {
    explicit HeterogeneousVolumeSceneReadback(rocks::Allocator& allocator) noexcept
        : color(allocator) {
    }

    bool present = false;
    HeterogeneousVolumeSceneMode mode = HeterogeneousVolumeSceneMode::NoVolume;
    rocks::IntVec2 size;
    rocks::Array<rocks::uint8> color;
    rocks::render::RenderView view;
};

using HeterogeneousVolumeSceneCheck = void (*)(bool, const char*) noexcept;

// 여덟 run을 CPU 참조와 대조한다(47.5b·47.5c·47.5d절 장면 run): (1) 볼륨 run 셋(캐시 2·0·1)의
// 가운데 픽셀이 같은 방식의 CPU 참조(EvaluateHeterogeneousVolumeBox — 같은 step·자기 그림자 행진·
// 캐시)와 상대 1e−2 안이고 볼륨 없는 run보다 밝다(축소 2 run은 상대 3e−2 — 상수 매질이라 이웃이
// 같다), (2) 볼륨에서 먼 픽셀은 볼륨 없는 run과 같다, (3) show flag 끔·Forward+·숨긴 볼륨 run은 볼륨
// 없는 run과 같다.
void CheckHeterogeneousVolumeScene(
    const HeterogeneousVolumeSceneReadback (&runs)[HeterogeneousVolumeSceneRunCount],
    HeterogeneousVolumeSceneCheck check) noexcept;

} // namespace sandbox
