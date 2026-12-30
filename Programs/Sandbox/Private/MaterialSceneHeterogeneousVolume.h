#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/RenderView.h>

// 장면 HV(이종 볼륨 단일 산란 — Docs/Design/Renderer 47.5b절 HV2)다. 카메라(x 100)가 +X를 보고,
// 하늘 0·안개 없는 장면 가운데에 Volume 상수 머티리얼(M_VolumeConstant — 소멸 0.002/local unit)
// 이종 볼륨 하나(해상도 16³, pivot 중심, world 중심 (2100, 0, 0), local unit = 37.5 cm — world 반
// 크기 300)를 둔다. 해(위)는 그림자 맵 없이 볼륨 그림자만 켠다. 그림자 run 둘(47.5e절 HV6a)은 같은
// world box를 local 범위 128(local unit = 600/256 cm — 광선이 box를 지나는 local 길이 256)로
// 두고, 그 아래 DefaultLit 바닥(M_LitOccluded — 윗면 z −900)과 그림자 맵을 켠 해를 더한다. 반투명
// run 셋(47.5e절 HV6c1·HV6c2)은 볼륨 앞(x 1000)에 Unlit 반투명 판(M_TranslucentCloudFogging — 발광
// (0.2, 0.3, 0.4), opacity 0.5)을 둔다. preshading run 둘(47.5f절 HV7a)은 볼륨 run과 같은 장면을
// 구운 텍스처로 그린다. voxel 격자 run 둘(47.5f절 HV7b1)은 그림자 run·AVSM 카메라 맵 run을 격자
// pipeline으로 그린다(카메라 맵 run의 볼륨도 castShadow — 격자는 castShadow 볼륨이다). 격자 디버그
// 보기 run(47.5f절 HV7b2)은 볼륨 run 장면을 격자 pipeline·debug 2(표본 행진)로 그린다(볼륨
// castShadow).
namespace sandbox {

inline constexpr rocks::uint32 HeterogeneousVolumeSceneRunCount = 21;

// run 종류다: 볼륨 없음(기준), 볼륨(Deferred — 기본 조명 캐시 in-scattering), show flag 끔,
// Forward+ view, 숨긴 볼륨, 조명 캐시 끔(방식 0), 투과율 캐시(방식 1 — 47.5c절 HV3), 축소 2(업샘플
// bilinear·필터 Gaussian 3×3 — 47.5d절 HV5), 바닥 위 볼륨 그림자 켬·끔(47.5e절 HV6a), AVSM
// 그림자 맵(방식 0)·AVSM 그림자 맵과 조명 캐시 자기 그림자(47.5e절 HV6b), 볼륨 앞 반투명 판의
// 반투명 합성 끔·켬(47.5e절 HV6c1 — 끔은 볼륨을 반투명 뒤에 합성, 켬은 Beer 카메라 맵·반투명 앞
// 합성)·AVSM 카메라 맵 합성(47.5e절 HV6c2 — 종류 0), 판 없이 AVSM 카메라 맵을 읽는 겹친
// 볼륨(HV6c2), preshading(47.5f절 HV7a — 기본 형식 R11G11B10Float)·R16Float 형식 preshading,
// 격자 그림자 맵(47.5f절 HV7b1 — pipeline 1, 종류 1이어도 AVSM)·격자 AVSM 카메라 맵 합성, 격자
// 디버그 보기(47.5f절 HV7b2 — 표본 행진).
// runner는 jitter·CLOD를 끈다(CPU 참조와 같은 step — preshading 굽기 해상도도 볼륨 해상도다).
enum class HeterogeneousVolumeSceneMode : rocks::uint8 {
    NoVolume,
    Volume,
    ShowFlagOff,
    ForwardPlus,
    Hidden,
    LightingCacheOff,
    TransmittanceCache,
    Downsampled,
    Shadow,
    ShadowOff,
    ShadowAvsm,
    SelfShadowAvsm,
    TranslucentFront,
    TranslucentFrontComposite,
    TranslucentFrontAvsm,
    OverlappingVolumes,
    Preshading,
    PreshadingR16,
    VoxelGridShadow,
    VoxelGridCameraMap,
    VoxelGridDebug
};

// run의 조명 캐시 방식 값이다(scalability Cinematic에서 — 47.5c절).
rocks::int32 HeterogeneousVolumeSceneCacheMode(HeterogeneousVolumeSceneMode mode) noexcept;

inline const rocks::Vec3d HeterogeneousVolumeSceneCenter(2100.0, 0.0, 0.0);
inline constexpr double HeterogeneousVolumeSceneWorldPerLocal = 37.5;
inline constexpr rocks::int32 HeterogeneousVolumeSceneResolution = 16;
// 그림자 run(바닥·그림자 맵·local 범위 128 볼륨)인가다.
bool HeterogeneousVolumeSceneShadowRun(HeterogeneousVolumeSceneMode mode) noexcept;
// 그림자 run 볼륨의 local 반 크기와 바닥(DefaultLit 상자 — 윗면 z −900)이다.
inline constexpr double HeterogeneousVolumeSceneShadowExtent = 128.0;
inline const rocks::Vec3d HeterogeneousVolumeSceneFloorCenter(2100.0, 0.0, -910.0);
inline const rocks::Vec3d HeterogeneousVolumeSceneFloorHalf(1500.0, 1500.0, 10.0);
rocks::render::RenderLightDesc
HeterogeneousVolumeSceneSun(HeterogeneousVolumeSceneMode mode) noexcept;
// 반투명 run(볼륨 앞 판)인가와 판(Unlit 반투명 상자 — 앞면 x 995, 반 크기 y·z 400)이다.
bool HeterogeneousVolumeSceneTranslucentRun(HeterogeneousVolumeSceneMode mode) noexcept;
inline const rocks::Vec3d HeterogeneousVolumeScenePlaneCenter(1000.0, 0.0, 0.0);
inline const rocks::Vec3d HeterogeneousVolumeScenePlaneHalf(5.0, 400.0, 400.0);
// run의 볼륨이다(그림자 run은 world box가 같고 local 범위 128, castShadow).
rocks::render::RenderHeterogeneousVolumeDesc
HeterogeneousVolumeSceneVolume(rocks::render::RenderMaterialId material, bool visible,
                               HeterogeneousVolumeSceneMode mode) noexcept;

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
    // 그림자 진단(실패 문구용)이다: view의 HV 그림자 맵 수·광원 칸에 기록된 맵 수·맵을 못 만든
    // 수·AVSM 상한 초과 수, 첫 광원의 동적 그림자 view 수(광원 칸 6.y)다.
    rocks::uint32 shadowMaps = 0;
    rocks::uint32 shadowRecorded = 0;
    rocks::uint32 shadowSetupFailures = 0;
    rocks::uint32 shadowAvsmTooLarge = 0;
    float lightShadowViews = 0.0f;
    // 첫 맵의 시전 볼륨 수·면 수·추적 거리와 바닥 밑 점이 고른 면·그림자 좌표다(실패 문구용).
    char shadowDetail[256] = {};
};

using HeterogeneousVolumeSceneCheck = void (*)(bool, const char*) noexcept;

// 스물한 run을 CPU 참조와 대조한다(47.5b–47.5f절 장면 run): (1) 볼륨 run 셋(캐시 2·0·1)의
// 가운데 픽셀이 같은 방식의 CPU 참조(EvaluateHeterogeneousVolumeBox — 같은 step·자기 그림자 행진·
// 캐시)와 상대 1e−2 안이고 볼륨 없는 run보다 밝다(축소 2 run은 상대 3e−2 — 상수 매질이라 이웃이
// 같다), (2) 볼륨에서 먼 픽셀은 볼륨 없는 run과 같다, (3) show flag 끔·Forward+·숨긴 볼륨 run은
// 볼륨 없는 run과 같다, (4) 그림자 run의 볼륨 밑 바닥 픽셀 ÷ 그림자 끈 run의 같은 픽셀이 CPU 참조
// 투과율 exp(−σ·256)과 3e−2 안이고, 그림자 밖 바닥 픽셀의 비는 1과 1e−2 안이다(AVSM run 둘도
// 같다), (5) AVSM 자기 그림자 run의 가운데 픽셀은 행진 자기 그림자(그림자 끈 run)와 상대 3e−2
// 안이다. (6) 반투명 합성 끔 run의 가운데 픽셀은 볼륨 run + T·α·E(볼륨을 판 뒤에 합성 — T는 가운데
// 광선의 CPU 투과율), 켬 run(Beer·AVSM 카메라 맵 둘)은 α·E + (1 − α)·볼륨 run(판이 볼륨 앞)과 상대
// 1e−2 안이다. (7) 겹친 볼륨 run의 가운데 픽셀은 볼륨 run(행진 투과율)과 상대 3e−2 안이다.
// (8) preshading run의 가운데 픽셀은 볼륨 run과 상대 2e−2 안이다(R11G11B10Float 굽기 반올림 —
// 상수 매질이라 삼선형은 정확하다). R16Float run은 R이 볼륨 run R과 상대 1e−2 안이고 G·B는 볼륨
// 없는 run과 같다(굽기가 r만 남겨 albedo·발광·소멸의 G·B가 0이다). (9) 격자 그림자 run은 (4)의
// 바닥 비 검사, 격자 카메라 맵 run은 (6)의 AVSM 카메라 맵 run과 같은 식이다. (10) 격자 디버그 보기
// run의 가운데 픽셀은 (1 − T) + 볼륨 없는 run·T(디버그 휘도 1 − T, alpha 휘도(T) — T는 가운데
// 광선의 CPU 투과율 exp(−σ·16))와 절대 (1 − exp(−σ·1))(표본 step 하나 — R_top 1이라 step = local 1)
// + 상대 1e−2 안이다.
void CheckHeterogeneousVolumeScene(
    const HeterogeneousVolumeSceneReadback (&runs)[HeterogeneousVolumeSceneRunCount],
    HeterogeneousVolumeSceneCheck check) noexcept;

} // namespace sandbox
