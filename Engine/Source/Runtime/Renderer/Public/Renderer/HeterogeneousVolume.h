#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>

// 이종 볼륨의 CPU 몫이다(Docs/Design/Renderer 47.5a절 HV1 — UE HeterogeneousVolumeComponent.cpp
// bounds·최소 voxel, HeterogeneousVolumesRayMarchingTypes.ush step, HeterogeneousVolumesRayMarching
// Utils.ush 적분). 셰이더(HV2)와 같은 식이라 CPU 참조로 장면 run을 대조한다.
namespace rocks::render {

// UE 기본값·한계다(R/HeterogeneousVolumes/HeterogeneousVolumes.cpp CVar, RayMarchingTypes.ush).
inline constexpr int32 HeterogeneousVolumeDefaultMaxStepCount = 512;
inline constexpr float HeterogeneousVolumeDefaultMaxTraceDistance = 30000.0f;
inline constexpr float HeterogeneousVolumeMinStepSize = 0.01f;
inline constexpr float HeterogeneousVolumeMinVoxelSize = 0.001f;
// 투과율이 모든 성분에서 이보다 작으면 멈춘다(UE Epsilon 1e-7).
inline constexpr float HeterogeneousVolumeTransmittanceEpsilon = 1.0e-7f;

// 렌더러 설정이다(UE r.HeterogeneousVolumes.* — 47.5a절, 호스트가
// HeterogeneousVolumeSettingsFromCVars로 채운다). 기본값은 UE와 같다.
struct HeterogeneousVolumeSettings {
    // 이종 볼륨을 그리는가다(UE r.HeterogeneousVolumes ∧ r.HeterogeneousVolumes.Allowed).
    bool enabled = true;
    // 한 광선의 최대 step 수다(≥ 1 — UE MaxStepCount).
    int32 maxStepCount = HeterogeneousVolumeDefaultMaxStepCount;
    // 고정 step 크기(local 단위)다. 0 이하면 voxel에서 계산한다(UE StepSize −1).
    float stepSize = -1.0f;
    float shadowStepSize = -1.0f;
    // 최대 추적 거리(cm)다(UE MaxTraceDistance·MaxShadowTraceDistance).
    float maxTraceDistance = HeterogeneousVolumeDefaultMaxTraceDistance;
    float maxShadowTraceDistance = HeterogeneousVolumeDefaultMaxTraceDistance;
    // blue noise jitter를 쓰는가다(UE Jitter 1 — HV5 전까지는 읽기만 하고 0으로 적분한다).
    bool jitter = true;
    // 광원 종류마다 이종 볼륨을 비추는가다(UE LightType.*).
    bool lightTypeDirectional = true;
    bool lightTypePoint = true;
    bool lightTypeSpot = true;
    bool lightTypeRect = true;
};

// local bounds다(중심·반 크기).
struct HeterogeneousVolumeBounds {
    Vec3d origin;
    Vec3d extent;
};

// 해상도의 local bounds다: 반 크기 = 해상도 ÷ 2(voxel 하나 = 1 unit), 중심 = pivot이면 0, 아니면
// 반 크기(UE CalcBounds — HeterogeneousVolumeComponent.cpp:371–386). 해상도 성분은 ≥ 1이어야 한다.
ROCKS_RENDERER_API HeterogeneousVolumeBounds HeterogeneousVolumeLocalBounds(
    const IntVec3& resolution, bool pivotAtCentroid) noexcept;

// local bounds 여덟 꼭짓점을 instanceToLocal × localToWorld(행 벡터 — p × M)로 옮긴 world AABB다
// (UE FBoxSphereBounds::TransformBy(FrameTransform × LocalToWorld)).
ROCKS_RENDERER_API HeterogeneousVolumeBounds HeterogeneousVolumeWorldBounds(
    const HeterogeneousVolumeBounds& local, const Mat4d& instanceToLocal,
    const Mat4d& localToWorld) noexcept;

// 최소 voxel 크기다: max(min(2 × world 반 크기 ÷ 해상도), 0.001)(UE 프록시 —
// HeterogeneousVolumeComponent.cpp:94–99, world bounds를 쓰는 UE 식 그대로).
ROCKS_RENDERER_API float HeterogeneousVolumeMinimumVoxelSize(const Vec3d& worldExtent,
                                                            const IntVec3& resolution) noexcept;

// step 크기(local 단위)다: stepSize > 0이면 그 값, 아니면 voxel = 반 크기 ÷ 해상도(UE 그대로 — 반
// voxel)와 광선의 축별 t = |voxel ÷ 방향|의 최소 × stepFactor다. 결과는 0.01 이상이다(UE
// CalcStepSize — RayMarchingTypes.ush:146–157). 방향 성분 0인 축은 건너뛴다(t = +∞).
ROCKS_RENDERER_API float HeterogeneousVolumeStepSize(const Vec3& localDirection, float stepSize,
                                                    float stepFactor, const Vec3& localExtent,
                                                    const IntVec3& resolution) noexcept;

// step 크기와 수다.
struct HeterogeneousVolumeSteps {
    float stepSize = 0.0f;
    uint32 count = 1;
};

// bounds 대각선 ÷ step이 maxStepCount를 넘으면 step = 대각선 ÷ maxStepCount로 늘리고, 수 =
// max(ceil((tMax − tMin) ÷ step), 1)이다(UE RecalculateStepSize·CalcStepCount — :173–190).
ROCKS_RENDERER_API HeterogeneousVolumeSteps HeterogeneousVolumeStepCount(
    float localTMin, float localTMax, float stepSize, const Vec3& localExtent,
    int32 maxStepCount) noexcept;

// 광선과 local box의 교차 구간이다(hit 거짓이면 빗나감). tMin은 0 아래를 0으로 자른다(원점이 안).
struct HeterogeneousVolumeHit {
    bool hit = false;
    float tMin = 0.0f;
    float tMax = 0.0f;
};

ROCKS_RENDERER_API HeterogeneousVolumeHit IntersectHeterogeneousVolumeBox(
    const Vec3& origin, const Vec3& direction, const Vec3& boundsOrigin,
    const Vec3& boundsExtent) noexcept;

// CPU 참조의 상수 매질과 directional 광원 하나다(local 단위 — 시험 box는 world 배율 1).
struct HeterogeneousVolumeReferenceMedium {
    // 소멸 계수(1/unit — UE SubsurfaceColor rgb), albedo(BaseColor), 발광 휘도(Emissive)다.
    Vec3 extinction{0.0f, 0.0f, 0.0f};
    Vec3 albedo{0.0f, 0.0f, 0.0f};
    Vec3 emission{0.0f, 0.0f, 0.0f};
    // 광원 휘도와 광원 쪽 단위 방향(표본에서 광원으로)이다. 휘도 0이면 직접광 없음이다.
    Vec3 lightLuminance{0.0f, 0.0f, 0.0f};
    Vec3 toLight{0.0f, 0.0f, 1.0f};
    // 자기 그림자 투과율을 곱하는가다(UE bApplyShadowTransmittance — 광원 CastsVolumetricShadow).
    bool shadowTransmittance = true;
};

// 광선 하나의 휘도와 투과율이다.
struct HeterogeneousVolumeReferenceResult {
    Vec3 radiance{0.0f, 0.0f, 0.0f};
    Vec3 transmittance{1.0f, 1.0f, 1.0f};
    uint32 steps = 0;
};

// 상수 매질 box 하나를 지나는 광선을 셰이더와 같은 단계 적분으로 계산한다(UE RayMarchingUtils.ush
// :405–580): 표본 t = tMin + step × (jitter + i), 마지막 step은 tMax − (t − jitter × step)로 줄인다.
// 휘도 += 발광 × step × T + 입사 × albedo × 소멸 × 1/(4π) × T × step, T ×= exp(−소멸 × step), 모든
// 성분 T < 1e−7이면 T = 0으로 멈춘다. 입사 = 광원 휘도 × (그림자면 광원 쪽 box 출구까지
// exp(−소멸 × 거리)). 광선이 box를 빗나가면 (0, 1)이다.
//   const auto hit = IntersectHeterogeneousVolumeBox(origin, dir, {0, 0, 0}, extent);
//   const auto steps = HeterogeneousVolumeStepCount(hit.tMin, hit.tMax, step, extent, 512);
//   const auto r = EvaluateHeterogeneousVolumeBox(origin, dir, {0, 0, 0}, extent, medium, steps,
//                                                 0.0f);
ROCKS_RENDERER_API HeterogeneousVolumeReferenceResult EvaluateHeterogeneousVolumeBox(
    const Vec3& origin, const Vec3& direction, const Vec3& boundsOrigin, const Vec3& boundsExtent,
    const HeterogeneousVolumeReferenceMedium& medium, const HeterogeneousVolumeSteps& steps,
    float jitter) noexcept;

} // namespace rocks::render
