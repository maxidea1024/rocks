#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/RenderIds.h>

// 이종 볼륨의 CPU 몫이다(Docs/Design/Renderer 47.5a절 HV1 — UE HeterogeneousVolumeComponent.cpp
// bounds·최소 voxel, HeterogeneousVolumesRayMarchingTypes.ush step, HeterogeneousVolumesRayMarching
// Utils.ush 적분). 셰이더(HV2)와 같은 식이라 CPU 참조로 장면 run을 대조한다.
namespace rocks::render {

struct RenderLightDesc;
struct RenderView;
struct ViewLights;
class RenderHeterogeneousVolumeTable;
class RenderLightTable;

// UE 기본값·한계다(R/HeterogeneousVolumes/HeterogeneousVolumes.cpp CVar, RayMarchingTypes.ush).
inline constexpr int32 HeterogeneousVolumeDefaultMaxStepCount = 512;
inline constexpr float HeterogeneousVolumeDefaultMaxTraceDistance = 30000.0f;
inline constexpr float HeterogeneousVolumeMinStepSize = 0.01f;
inline constexpr float HeterogeneousVolumeMinVoxelSize = 0.001f;
// 투과율이 모든 성분에서 이보다 작으면 멈춘다(UE Epsilon 1e-7).
inline constexpr float HeterogeneousVolumeTransmittanceEpsilon = 1.0e-7f;
// directional 광원 쪽 그림자 광선 길이(cm — UE ComputeInscattering ToLight = L × 10000)와 그림자
// 표본 위치(step 비율 — UE ComputeTransmittance ShadowBias 0.5)다(47.5b절 HV2).
inline constexpr float HeterogeneousVolumeDirectionalShadowLength = 10000.0f;
inline constexpr float HeterogeneousVolumeShadowJitter = 0.5f;
// scalability 단계(UE r.HeterogeneousVolumes.Scalability — 0 Low·1 High·2 Epic·3 Cinematic, 기본
// 3)다(47.5c절 HV3).
inline constexpr int32 HeterogeneousVolumeScalabilityCinematic = 3;
// 조명 캐시 해상도 상한(x·y, z — UE GetLightingCacheResolution)과 다운샘플 계수 하한이다.
inline constexpr int32 HeterogeneousVolumeLightingCacheMaxXY = 1024;
inline constexpr int32 HeterogeneousVolumeLightingCacheMaxZ = 512;
inline constexpr float HeterogeneousVolumeLightingCacheMinDownsample = 0.125f;
// 조명 캐시 CS 묶음 한 변이다(UE THREADGROUP_SIZE_3D 4).
inline constexpr int32 HeterogeneousVolumeLightingCacheGroupSize = 4;

// 조명 캐시 방식이다(UE r.HeterogeneousVolumes.LightingCache — 47.5c절 HV3): 끔, 광원 쪽 투과율
// (UE deprecated), 광원마다 입사 합(기본).
enum class HeterogeneousVolumeLightingCache : uint8 {
    Off = 0,
    Transmittance = 1,
    Inscattering = 2
};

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
    // scalability 단계(0–3 — UE Scalability 기본 3 Cinematic)다. Cinematic이 아니면 조명 캐시는 늘
    // in-scattering이다(47.5c절 HV3).
    int32 scalability = HeterogeneousVolumeScalabilityCinematic;
    // 조명 캐시 방식 값(0–2 — UE LightingCache 2), 다운샘플 덮어쓰기(0 이하면 볼륨 값 — UE
    // LightingCache.DownsampleFactor 0), 광원 bounds로 voxel 범위를 자르는가(UE
    // LightingCache.BoundsCulling 1)다.
    int32 lightingCacheMode = 2;
    float lightingCacheDownsampleFactor = 0.0f;
    bool lightingCacheBoundsCulling = true;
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

// CPU 참조 자기 그림자 행진 값이다(47.5b절 HV2 — 셰이더 HeterogeneousVolumeShadowTransmittance와
// 같다): 광원 쪽 광선 [0, distance]와 box 교차 구간을 step = HeterogeneousVolumeStepSize(toLight,
// stepSize, stepFactor), 수 = HeterogeneousVolumeStepCount(maxStepCount)로 나누고 표본 t = tMin +
// step × (0.5 + i)마다 T ×= exp(−σ × step)이다(마지막 step을 줄이지 않는다 — UE
// RayMarchTransmittance).
struct HeterogeneousVolumeReferenceShadow {
    float stepSize = -1.0f;
    float stepFactor = 2.0f;
    IntVec3 resolution{128, 128, 128};
    int32 maxStepCount = HeterogeneousVolumeDefaultMaxStepCount;
    // 광원까지 거리(local 단위 — directional은 HeterogeneousVolumeDirectionalShadowLength)다.
    float distance = HeterogeneousVolumeDirectionalShadowLength;
};

// CPU 참조의 조명 캐시다(47.5c절 HV3 — 상수 매질, world 배율이 축마다 같은 box). 방식 2면 voxel
// 값 = 광원 휘도 × (그림자면 voxel 중심 + toLight × bias에서 행진한 투과율)이고, 방식 1이면 voxel
// 값 = voxel 중심에서 transmittanceDistance까지 행진한 투과율이다(소멸이 모든 성분 1e−7 아래면 0·1).
// bias(local) = |2 × 반 크기 ÷ resolution| × voxelBias다(UE CalcShadowBias).
struct HeterogeneousVolumeReferenceCache {
    HeterogeneousVolumeLightingCache mode = HeterogeneousVolumeLightingCache::Off;
    IntVec3 resolution{1, 1, 1};
    // 볼륨 shadowBiasFactor(UE GetShadowBiasFactor)다.
    float voxelBias = 0.5f;
    // 투과율 캐시의 광원 쪽 거리(local 단위 — UE GetMaxShadowTraceDistance)다.
    float transmittanceDistance = HeterogeneousVolumeDefaultMaxTraceDistance;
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
// 성분 T < 1e−7이면 T = 0으로 멈춘다. 입사 = 광원 휘도 × (그림자면 shadow 행진 투과율 — 상수
// 매질이면 exp(−소멸 × step × 수)). 광선이 box를 빗나가면 (0, 1)이다.
//   const auto hit = IntersectHeterogeneousVolumeBox(origin, dir, {0, 0, 0}, extent);
//   const auto steps = HeterogeneousVolumeStepCount(hit.tMin, hit.tMax, step, extent, 512);
//   const auto r = EvaluateHeterogeneousVolumeBox(origin, dir, {0, 0, 0}, extent, medium, steps,
//                                                 0.0f, HeterogeneousVolumeReferenceShadow{});
ROCKS_RENDERER_API HeterogeneousVolumeReferenceResult EvaluateHeterogeneousVolumeBox(
    const Vec3& origin, const Vec3& direction, const Vec3& boundsOrigin, const Vec3& boundsExtent,
    const HeterogeneousVolumeReferenceMedium& medium, const HeterogeneousVolumeSteps& steps,
    float jitter, const HeterogeneousVolumeReferenceShadow& shadow) noexcept;

// 조명 캐시를 쓰는 같은 적분이다(47.5c절 HV3): 방식 2면 표본의 입사 = 캐시 삼선형(UVW =
// saturate((위치 − local min) ÷ (2 × 반 크기)))이고, 방식 1이면 자기 그림자 투과율 = 캐시
// 삼선형(위치 = 표본 + toLight × bias)이다. 방식 0이면 위 함수와 같다.
ROCKS_RENDERER_API HeterogeneousVolumeReferenceResult EvaluateHeterogeneousVolumeBox(
    const Vec3& origin, const Vec3& direction, const Vec3& boundsOrigin, const Vec3& boundsExtent,
    const HeterogeneousVolumeReferenceMedium& medium, const HeterogeneousVolumeSteps& steps,
    float jitter, const HeterogeneousVolumeReferenceShadow& shadow,
    const HeterogeneousVolumeReferenceCache& cache) noexcept;

// 참조 캐시 voxel 하나의 값이다(위 규칙 — voxel은 [0, resolution − 1]로 자른다).
ROCKS_RENDERER_API Vec3 HeterogeneousVolumeReferenceCacheVoxel(
    const IntVec3& voxel, const Vec3& boundsOrigin, const Vec3& boundsExtent,
    const HeterogeneousVolumeReferenceMedium& medium,
    const HeterogeneousVolumeReferenceShadow& shadow,
    const HeterogeneousVolumeReferenceCache& cache) noexcept;

// 참조 캐시의 삼선형 표본이다(셰이더 Common/TextureLoadFilter.rsh LoadTrilinear3D와 같다: 위치 =
// uvw × 해상도 − 0.5, 이웃 voxel은 가장자리로 자른다).
ROCKS_RENDERER_API Vec3 SampleHeterogeneousVolumeReferenceCache(
    const Vec3& uvw, const Vec3& boundsOrigin, const Vec3& boundsExtent,
    const HeterogeneousVolumeReferenceMedium& medium,
    const HeterogeneousVolumeReferenceShadow& shadow,
    const HeterogeneousVolumeReferenceCache& cache) noexcept;

// 상수 매질의 자기 그림자 투과율이다(position·toLight는 local, toLight는 단위 — 위 행진).
ROCKS_RENDERER_API Vec3 HeterogeneousVolumeReferenceShadowTransmittance(
    const Vec3& position, const Vec3& toLight, const Vec3& boundsOrigin, const Vec3& boundsExtent,
    const Vec3& extinction, const HeterogeneousVolumeReferenceShadow& shadow) noexcept;

// view가 이종 볼륨을 그리는가다(47.5b절 HV2 — UE ShouldRenderHeterogeneousVolumesForView):
// 설정 enabled ∧ view의 show flag ∧ Deferred ∧ 반사 capture view가 아님이다(보이는 볼륨 수는
// BuildHeterogeneousVolumeView가 정한다).
ROCKS_RENDERER_API bool HeterogeneousVolumesWanted(const HeterogeneousVolumeSettings& settings,
                                                  const RenderView& view,
                                                  bool reflectionCapture) noexcept;

// local 광원이 world bounds(중심·반 크기, 구 반경 = |반 크기|)에 닿는가다(UE
// FLocalLightSceneProxy::AffectsBounds — 거리² ≤ (반경 + 구 반경)², spot은
// FSpotLightSceneProxy::AffectsBounds 구-원뿔 검사). directional은 늘 참이다.
ROCKS_RENDERER_API bool HeterogeneousVolumeLightAffectsBounds(
    const RenderLightDesc& light, const HeterogeneousVolumeBounds& worldBounds) noexcept;

// 유효 조명 캐시 방식이다(UE GetLightingCacheMode — 47.5c절 HV3): scalability가 Cinematic이면
// clamp(lightingCacheMode, 0, 2), 아니면 in-scattering이다.
ROCKS_RENDERER_API HeterogeneousVolumeLightingCache
HeterogeneousVolumeLightingCacheMode(const HeterogeneousVolumeSettings& settings) noexcept;

// 조명 캐시 해상도다(UE GetLightingCacheResolution — LOD 0): 계수 = (설정 덮어쓰기 > 0 ? 그것 :
// 볼륨 lightingDownsampleFactor)를 0.125 아래로 자르고, int(voxel 해상도(축마다 [1, 1024]) ÷ 계수)를
// x·y [1, 1024], z [1, 512]로 자른다.
//   // 해상도 128³, 계수 2 → 64³
//   const IntVec3 size = HeterogeneousVolumeLightingCacheResolution(desc, settings);
ROCKS_RENDERER_API IntVec3 HeterogeneousVolumeLightingCacheResolution(
    const RenderHeterogeneousVolumeDesc& volume,
    const HeterogeneousVolumeSettings& settings) noexcept;

// 광원의 경계 구다(UE GetBoundingSphere): point·rect는 (위치, 감쇠 반경), spot은 원뿔 경계 구(UE
// ComputeBoundingSphereForCone — 축은 비추는 방향), directional은 반경 0이다.
struct HeterogeneousVolumeLightSphere {
    Vec3d center;
    double radius = 0.0;
};

ROCKS_RENDERER_API HeterogeneousVolumeLightSphere
HeterogeneousVolumeLightBoundingSphere(const RenderLightDesc& light) noexcept;

// 조명 캐시 voxel 범위다(양 끝 포함).
struct HeterogeneousVolumeVoxelRange {
    IntVec3 min{0, 0, 0};
    IntVec3 max{0, 0, 0};
};

// 광원 하나가 채울 캐시 voxel 범위다(UE RenderLightingCacheWithLiveShading :965–1009): 기본은 [0,
// 해상도 − 1]이고, boundsCulling이 참이고 directional이 아니면 광원 경계 구를 instance 공간으로
// 옮겨(중심은 점 변환, 반 크기 = world → instance 행렬 행 길이 × 반경 — UE GetScaleVector) local
// bounds 기준 UV로 바꾸고 min = clamp(floor(UV × 해상도)), max = clamp(ceil(UV × 해상도))이다(clamp
// 범위 [0, 해상도 − 1]). world → instance 역행렬이 없으면 기본 범위다.
ROCKS_RENDERER_API HeterogeneousVolumeVoxelRange HeterogeneousVolumeLightingCacheVoxelRange(
    const RenderLightDesc& light, const RenderHeterogeneousVolumeDesc& volume,
    const IntVec3& resolution, bool boundsCulling) noexcept;

// 범위를 dispatch하는가다(UE :1012–1013 — 모든 축에서 max − min > 0, 한 축이 voxel 하나면 그
// 광원은 캐시를 채우지 않는다).
ROCKS_RENDERER_API bool
HeterogeneousVolumeLightingCacheDispatches(const HeterogeneousVolumeVoxelRange& range) noexcept;

// 그림자 bias(world cm)다(UE CalcShadowBias): voxel 벡터 = 2 × local 반 크기 ÷ 캐시 해상도를
// instance → world 행렬로 방향 변환한 길이 × 볼륨 shadowBiasFactor다. 해상도 축이 0 이하면 0이다.
ROCKS_RENDERER_API float HeterogeneousVolumeShadowBias(const RenderHeterogeneousVolumeDesc& volume,
                                                      const IntVec3& cacheResolution) noexcept;

// 볼륨 하나를 비추는 광원의 광원 데이터 번호(directional 순서, 그다음 local — view 광원 데이터와
// 같은 순서)를 out 끝에 붙인다(UE GatherLights — HeterogeneousVolumes.cpp:1722–1735): 종류 설정이
// 켜지고, 광원 채널이 볼륨 채널과 겹치고, bounds에 닿는 광원이다. localCount는 광원 데이터에 실린
// local 수(상한으로 잘린 뒤)다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> GatherHeterogeneousVolumeLights(
    const RenderLightTable& table, const ViewLights& lights, uint32 localCount,
    const HeterogeneousVolumeSettings& settings, const RenderHeterogeneousVolumeDesc& volume,
    const HeterogeneousVolumeBounds& worldBounds, Array<uint32>& out) noexcept;

// view 하나의 볼륨 항목이다(가까운 것부터).
struct HeterogeneousVolumeViewItem {
    // 장면 표 행과 머티리얼이다.
    uint32 row = 0;
    RenderMaterialId material;
    // 장면 표 값의 복사본이다(GPU pass 상수가 읽는다).
    RenderHeterogeneousVolumeDesc desc;
    HeterogeneousVolumeBounds worldBounds;
    // 광원 번호 목록의 (시작, 수)다.
    uint32 lightOffset = 0;
    uint32 lightCount = 0;
    // 조명 캐시 해상도(방식 0이어도 계산한다 — 47.5c절 HV3)다.
    IntVec3 cacheResolution{1, 1, 1};
};

// view의 이종 볼륨 목록과 광원 번호 목록이다.
struct HeterogeneousVolumeView {
    explicit HeterogeneousVolumeView(Allocator& allocator) noexcept
        : volumes(allocator), lightIndices(allocator), lightRanges(allocator),
          lightVolumetricShadows(allocator) {
    }

    Array<HeterogeneousVolumeViewItem> volumes;
    Array<uint32> lightIndices;
    // lightIndices와 같은 자리의 조명 캐시 voxel 범위다(47.5c절 HV3 — 그 볼륨 캐시 해상도 기준).
    Array<HeterogeneousVolumeVoxelRange> lightRanges;
    // lightIndices와 같은 자리의 광원 볼륨 그림자 여부(1/0 — 광원 castVolumetricShadow, 방식 1이
    // 그 광원의 투과율 캐시를 채우는가)다.
    Array<uint8> lightVolumetricShadows;
};

// 장면 표에서 view 목록을 만든다(47.5b절): 보이고 머티리얼이 있고 world bounds가 frustum과 겹치는
// 볼륨을 world bounds 중심과 카메라의 거리 제곱 오름차순(같으면 행 순서 — UE
// FDepthCompareHeterogeneousVolumes)으로 놓고 볼륨마다 광원을 모은다. wanted가 거짓이면 빈
// 목록이다. 오류: 할당 실패.
//   HeterogeneousVolumeView volumes(allocator);
//   BuildHeterogeneousVolumeView(scene.HeterogeneousVolumes(), scene.Lights(), result.lights,
//                                result.lightGrid.localCount, settings, view, wanted, volumes);
ROCKS_RENDERER_API Result<void> BuildHeterogeneousVolumeView(
    const RenderHeterogeneousVolumeTable& table, const RenderLightTable& lightTable,
    const ViewLights& lights, uint32 localCount, const HeterogeneousVolumeSettings& settings,
    const RenderView& view, bool wanted, HeterogeneousVolumeView& out) noexcept;

} // namespace rocks::render
