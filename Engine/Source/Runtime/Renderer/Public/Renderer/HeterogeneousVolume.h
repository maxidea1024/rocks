#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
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
inline constexpr int32 HeterogeneousVolumeScalabilityEpic = 2;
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

// 간접광을 더하는 자리다(47.5h절 HV4 — UE r.HeterogeneousVolumes.IndirectLighting.Mode).
enum class HeterogeneousVolumeIndirectLighting : uint8 {
    Off = 0,
    LightingCache = 1,
    SingleScattering = 2
};

// 조명 캐시 CS가 가림 볼륨을 만드는 방식 값이다(HeterogeneousVolumeLightingCache 값 다음 —
// 셰이더와 같다, 설정값이 아니다).
inline constexpr uint32 HeterogeneousVolumeAmbientOcclusionCacheMode = 3;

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
    // blue noise jitter를 쓰는가다(UE Jitter 1 — 47.5d절 HV5).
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
    // 안개를 얹는가(UE HeightFog 1·VolumetricFog 1)와 in-scattering 방식(0 끔·1 참조·2 선형 근사 —
    // UE ApplyFogInscattering 2, Cinematic만 읽는다)이다(47.5d절 HV5).
    bool heightFog = true;
    bool volumetricFog = true;
    int32 fogInscatteringMode = 2;
    // 볼륨을 카메라 거리로 정렬하는가다(UE DepthSort 1 — 끄면 장면 표 행 순서).
    bool depthSort = true;
    // CLOD를 쓰는가와 bias다(UE CLOD 1·CLOD.Bias 0 — 양수면 거칠다).
    bool continuousLod = true;
    float continuousLodBias = 0.0f;
    // 축소 렌더 배율(UE DownsampleFactor 1 — int로 [1, 8]), 업샘플(0 끔·1 최근접·2 bilinear — UE
    // Upsample 2), 필터(0 끔·1 bilateral·2 Gaussian 3×3·3 Gaussian 5×5 — UE Filter 2)와 bilateral
    // 폭(UE Filter.Width 3 — [0, 11])이다.
    float downsampleFactor = 1.0f;
    int32 upsampleMode = 2;
    int32 filterMode = 2;
    int32 filterWidth = 3;
    // velocity를 쓰는가(UE Velocity 0 — Cinematic만)와 오프라인 렌더의 stochastic filtering(0 끔·1
    // 상수·2 선형·3 3차 — UE StochasticFiltering 3)이다.
    bool velocity = false;
    int32 stochasticFiltering = 3;
    // HV가 드리우는 그림자(47.5e절 HV6a — UE Shadows 0), 그림자 맵 종류(0 AVSM — HV6b, 1 Beer —
    // UE Shadows.Type 1), 해상도(UE Shadows.Resolution 512 — [1, 2048]), 정밀도(0 RGBA16Float·1
    // RGBA32Float — UE Shadows.Precision 0), point·rect·spot 투영 near(cm — UE
    // Shadows.NearClippingDistance 1)다.
    bool shadows = false;
    int32 shadowType = 1;
    int32 shadowResolution = 512;
    int32 shadowPrecision = 0;
    float shadowNearClippingDistance = 1.0f;
    // directional cascade 방식(0 끔·1 view frustum·2 clipmap·3 autofit — UE Shadows.Cascades 1)과
    // pixel snapping 단위(UE Shadows.Cascades.PixelSnapping 16)다.
    int32 shadowCascades = 1;
    int32 shadowCascadePixelSnapping = 16;
    // 광원 종류마다 HV 그림자를 만드는가다(UE Shadows.LightType.* 1).
    bool shadowLightTypeDirectional = true;
    bool shadowLightTypePoint = true;
    bool shadowLightTypeSpot = true;
    bool shadowLightTypeRect = true;
    // AVSM(47.5e절 HV6b): 픽셀당 표본 수 상한(UE Shadows.MaxSampleCount 8 — [2, 64]), 표본을 더할
    // 절대·상대 오차 문턱(UE Shadows.AbsoluteErrorThreshold 0·RelativeErrorThreshold 0.05 — 0
    // 이상), 넘치면 최소 오차 노드를 바꾸는가(UE Shadows.UseAVSMCompression 1), HV 자기 그림자를
    // 행진 대신 그림자 맵에서 읽는가(UE LightingCache.UseAVSM 0)다.
    int32 shadowMaxSampleCount = 8;
    float shadowAbsoluteErrorThreshold = 0.0f;
    float shadowRelativeErrorThreshold = 0.05f;
    bool shadowUseAvsmCompression = true;
    bool lightingCacheUseAvsm = false;
    // 반투명 합성(47.5e절 HV6c1): 반투명과 합성하는가(UE r.Translucency.HeterogeneousVolumes 0),
    // 카메라 맵 종류(0 AVSM — HV6c2, 1 Beer — UE .Type 1, clamp 0–1), 합성 순서(0 반투명 앞·1
    // 뒤 — UE Composition 0, 합성이 꺼져 있으면 늘 뒤), 굴절 누적을 카메라 맵 투과율로 거르는가와
    // 그 문턱(UE CompositeWithTranslucency.Refraction.UseAVSM 1·TransmittanceThreshold 0.9)이다.
    bool translucencyComposite = false;
    int32 translucencyType = 1;
    int32 composition = 0;
    bool refractionUseAvsm = true;
    float refractionTransmittanceThreshold = 0.9f;
    // AVSM 카메라 맵(47.5e절 HV6c2): 축소 배율(UE Shadows.CameraDownsampleFactor 2 — max(값, 1)),
    // 광선을 장면 깊이에서 자르는가(UE Shadows.UseCameraSceneDepth 0), 단일 산란이 행진 투과율 대신
    // 카메라 맵을 읽어 겹친 볼륨이 서로 가리는가(UE SupportOverlappingVolumes 0 — 합성 켬 ∧ 종류
    // 0일 때만)다.
    int32 shadowCameraDownsampleFactor = 2;
    bool shadowUseCameraSceneDepth = false;
    bool supportOverlappingVolumes = false;
    // preshading(47.5f절 HV7a): 머티리얼을 3D 텍스처로 구워 그것으로 추적하는가(UE Preshading 0),
    // 굽기 해상도 방식(1 CLOD 계수로 나눔·2 조명 캐시 해상도·그 밖 볼륨 해상도 — UE
    // Preshading.CLOD 1), 구운 텍스처 형식(0 R16Float·1·2 R11G11B10Float·3 RGBA16Float·그 밖 2 —
    // UE Preshading.PixelFormat 2)이다.
    bool preshading = false;
    int32 preshadingClod = 1;
    int32 preshadingPixelFormat = 2;
    // 볼륨 voxel 해상도 덮어쓰기다(UE VolumeResolution.X·Y·Z 0): 성분이 > 0이면 그 축을 바꾼다.
    // preshading 굽기와 조명 캐시 해상도(live 포함)가 읽고, live step의 voxel 크기는 읽지 않는다.
    IntVec3 volumeResolutionOverride{0, 0, 0};
    // voxel 격자 그림자 pipeline이다(47.5f절 HV7b1 — UE .Shadows.Pipeline 0, clamp 0–1): 0 live
    // 광원·카메라 맵(HV6), 1 voxel 격자로 만드는 AVSM 맵이다.
    int32 shadowPipeline = 0;
    // 격자 맵 행진 step(world 단위 — UE .Shadows.StepSize 2, ≥ 0.01), frustum 안·밖 shading
    // rate(UE .Shadows.ShadingRate 1·.Shadows.OutOfFrustumShadingRate 2 — int, ≥ 0.1)와 격자
    // 래스터 jitter(UE .Shadows.Jitter 0)다.
    float shadowGridStepSize = 2.0f;
    float shadowShadingRate = 1.0f;
    int32 shadowOutOfFrustumShadingRate = 2;
    bool shadowGridJitter = false;
    // ortho 격자(UE OrthoGrid 1)와 bottom 단계 메모리 상한(MB — UE
    // OrthoGrid.MaxBottomLevelMemoryInMegabytes 128, ≥ 1)이다.
    bool orthoGrid = true;
    int32 orthoGridMaxBottomLevelMemoryMb = 128;
    // bottom 해상도(UE Tessellation.BottomLevelGrid.Resolution 4 — clamp 1–4)·균질 합치기(1)·그
    // 문턱(1e−3)이다.
    int32 gridBottomLevelResolution = 4;
    bool gridHomogeneousAggregation = true;
    float gridHomogeneousThreshold = 1.0e-3f;
    // indirection 격자(UE Tessellation.IndirectionGrid 1)와 해상도(4 — clamp 1–4)다.
    bool gridIndirection = true;
    int32 gridIndirectionResolution = 4;
    // frustum 안·밖 최소 voxel 크기(UE Tessellation.MinimumVoxelSizeInFrustum 0.1·
    // …OutsideFrustum 100 — ≥ 0.01)다.
    float gridMinVoxelSizeInFrustum = 0.1f;
    float gridMinVoxelSizeOutsideFrustum = 100.0f;
    // majorant 격자(UE Tessellation.MajorantGrid 1)와 최대 majorant 줄이기(UE
    // …MajorantGrid.Max 0)다(47.5f절 HV7b2).
    bool gridMajorant = true;
    bool gridMajorantMax = false;
    // 디버그 보기(UE r.HeterogeneousVolumes.Debug 0 — 범위 없음)다: 0이 아니면 view의 HV pass 대신
    // 격자 투과율 보기(방식 clamp(값 − 1, 0, 8) — HeterogeneousVolumeVoxelGridDebugMode)다.
    int32 debug = 0;
    // Radia의 간접광 볼륨에서 받는 빛의 배율(0이면 없다)과 더하는 자리(0 끔·1 조명 캐시·2 단일
    // 산란)다(47.5h절 HV4).
    float indirectLighting = 0.0f;
    int32 indirectLightingMode = 0;
    // 볼륨이 스스로 가리는 만큼 간접광을 줄이는가와, 가림 볼륨의 해상도를 나누는 수(0.125–32),
    // 칸마다 광선 수(각 1–8), 광선의 길이(cm)와 최대 step 수다.
    bool ambientOcclusion = false;
    float ambientOcclusionDownsampleFactor = 4.0f;
    int32 ambientOcclusionRayCountX = 4;
    int32 ambientOcclusionRayCountY = 4;
    float ambientOcclusionMaxTraceDistance = 1000.0f;
    int32 ambientOcclusionMaxStepCount = 64;
};

// local bounds다(중심·반 크기). sphereRadius는 world bounds의 구 반경이다(UE FBoxSphereBounds —
// HeterogeneousVolumeWorldBounds가 채운다, local bounds에서는 0).
struct HeterogeneousVolumeBounds {
    Vec3d origin;
    Vec3d extent;
    double sphereRadius = 0.0;
};

// 해상도의 local bounds다: 반 크기 = 해상도 ÷ 2(voxel 하나 = 1 unit), 중심 = pivot이면 0, 아니면
// 반 크기(UE CalcBounds — HeterogeneousVolumeComponent.cpp:371–386). 해상도 성분은 ≥ 1이어야 한다.
ROCKS_RENDERER_API HeterogeneousVolumeBounds
HeterogeneousVolumeLocalBounds(const IntVec3& resolution, bool pivotAtCentroid) noexcept;

// local bounds 여덟 꼭짓점을 instanceToLocal × localToWorld(행 벡터 — p × M)로 옮긴 world AABB다
// (UE FBoxSphereBounds::TransformBy(FrameTransform × LocalToWorld)). 구 반경 = min(행렬 열 길이
// 최대 × |local 반 크기|, |world 반 크기|)다(같은 UE 함수 — 47.5d절 HV5).
ROCKS_RENDERER_API HeterogeneousVolumeBounds
HeterogeneousVolumeWorldBounds(const HeterogeneousVolumeBounds& local, const Mat4d& instanceToLocal,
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
ROCKS_RENDERER_API HeterogeneousVolumeSteps
HeterogeneousVolumeStepCount(float localTMin, float localTMax, float stepSize,
                             const Vec3& localExtent, int32 maxStepCount) noexcept;

// 광선과 local box의 교차 구간이다(hit 거짓이면 빗나감). tMin은 0 아래를 0으로 자른다(원점이 안).
struct HeterogeneousVolumeHit {
    bool hit = false;
    float tMin = 0.0f;
    float tMax = 0.0f;
};

ROCKS_RENDERER_API HeterogeneousVolumeHit
IntersectHeterogeneousVolumeBox(const Vec3& origin, const Vec3& direction, const Vec3& boundsOrigin,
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
    // 사방에서 고르게 오는 간접광의 평균 × 배율이다(47.5h절 HV4).
    Vec3 indirect{0.0f, 0.0f, 0.0f};
};

// 표본 소멸·발광의 상한이다(UE LiveShadingUtils.ush:36–74 — 47.5f절 HV2 정정).
inline constexpr float HeterogeneousVolumeSampleMax = 65000.0f;

// 머티리얼 표본 자르기다(47.5f절 HV2 정정 — 셰이더 HeterogeneousVolumeSample과 같다): 소멸·발광을
// 성분마다 [0, 65000]으로, albedo를 [0, 1]로 자른다. CPU 참조 함수는 매질을 이것으로 자른 뒤
// 쓴다.
//   medium.albedo = {2, 0.5, -1};  // → {1, 0.5, 0}
//   const auto clamped = HeterogeneousVolumeClampSample(medium);
ROCKS_RENDERER_API HeterogeneousVolumeReferenceMedium
HeterogeneousVolumeClampSample(const HeterogeneousVolumeReferenceMedium& medium) noexcept;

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
// 값 = voxel 중심에서 transmittanceDistance까지 행진한 투과율이다(소멸이 모든 성분 1e−7 아래면
// 0·1). bias(local) = |2 × 반 크기 ÷ resolution| × voxelBias다(UE CalcShadowBias).
struct HeterogeneousVolumeReferenceCache {
    HeterogeneousVolumeLightingCache mode = HeterogeneousVolumeLightingCache::Off;
    IntVec3 resolution{1, 1, 1};
    // 볼륨 shadowBiasFactor(UE GetShadowBiasFactor)다.
    float voxelBias = 0.5f;
    // 투과율 캐시의 광원 쪽 거리(local 단위 — UE GetMaxShadowTraceDistance)다.
    float transmittanceDistance = HeterogeneousVolumeDefaultMaxTraceDistance;
};

// 가림 광선의 수(x, y — 각 1–8), 길이(cm)와 최대 step 수다. 길이와 step 수는 그림자 광선의 상한을
// 넘지 않는다.
struct HeterogeneousVolumeAmbientOcclusionRays {
    IntVec2 count{1, 1};
    float distance = 0.0f;
    int32 maxStepCount = 1;
};

// 광선 하나의 휘도와 투과율이다.
struct HeterogeneousVolumeReferenceResult {
    Vec3 radiance{0.0f, 0.0f, 0.0f};
    Vec3 transmittance{1.0f, 1.0f, 1.0f};
    uint32 steps = 0;
};

// 상수 매질 box 하나를 지나는 광선을 셰이더와 같은 단계 적분으로 계산한다(UE RayMarchingUtils.ush
// :405–580): 표본 t = tMin + step × (jitter + i), 마지막 step은 tMax − (t − jitter × step)로
// 줄인다. 휘도 += 발광 × step × T + 입사 × albedo × 소멸 × 1/(4π) × T × step, T ×= exp(−소멸 ×
// step), 모든 성분 T < 1e−7이면 T = 0으로 멈춘다. 입사 = 광원 휘도 × (그림자면 shadow 행진 투과율 —
// 상수 매질이면 exp(−소멸 × step × 수)). 광선이 box를 빗나가면 (0, 1)이다.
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

// 상수 매질 box 안의 자리 position에서 rays.count의 방향(구를 고르게 나눈 칸의 가운데)마다 행진한
// 투과율의 휘도의 평균이다(47.5h절 HV4 — 셰이더의 가림 칸 하나와 같다). 1이면 가리지 않는다.
// rays.distance는 local 단위이고, shadow의 distance와 maxStepCount 대신 rays의 값을 쓴다.
//   const float open = HeterogeneousVolumeReferenceAmbientOcclusion(
//       {0, 0, 0}, {0, 0, 0}, {128, 128, 128}, {0.002f, 0.002f, 0.002f}, shadow, rays);
ROCKS_RENDERER_API float HeterogeneousVolumeReferenceAmbientOcclusion(
    const Vec3& position, const Vec3& boundsOrigin, const Vec3& boundsExtent,
    const Vec3& extinction, const HeterogeneousVolumeReferenceShadow& shadow,
    const HeterogeneousVolumeAmbientOcclusionRays& rays) noexcept;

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
ROCKS_RENDERER_API bool
HeterogeneousVolumeLightAffectsBounds(const RenderLightDesc& light,
                                      const HeterogeneousVolumeBounds& worldBounds) noexcept;

// 유효 조명 캐시 방식이다(UE GetLightingCacheMode — 47.5c절 HV3): scalability가 Cinematic이면
// clamp(lightingCacheMode, 0, 2), 아니면 in-scattering이다.
ROCKS_RENDERER_API HeterogeneousVolumeLightingCache
HeterogeneousVolumeLightingCacheMode(const HeterogeneousVolumeSettings& settings) noexcept;

// 안개 in-scattering 방식이다(47.5d절 HV5 — 셰이더 GetFogInscatteringMode와 같다).
enum class HeterogeneousVolumeFogInscattering : uint8 {
    Off = 0,
    Reference = 1,
    LinearApproximation = 2
};

// 유효 안개 방식이다: scalability가 Cinematic이면 clamp(fogInscatteringMode, 0, 2), 아니면 선형
// 근사다.
ROCKS_RENDERER_API HeterogeneousVolumeFogInscattering
HeterogeneousVolumeFogInscatteringMode(const HeterogeneousVolumeSettings& settings) noexcept;

// 유효 간접광 방식이다(47.5h절 HV4): 배율이 0 이하이거나 scalability가 Low·High면 끔, Epic이면
// 조명 캐시, Cinematic이면 clamp(indirectLightingMode, 0, 2)다.
ROCKS_RENDERER_API HeterogeneousVolumeIndirectLighting
HeterogeneousVolumeIndirectLightingMode(const HeterogeneousVolumeSettings& settings) noexcept;

// 축소 배율이다(UE GetDownsampleFactor — int(clamp(downsampleFactor, 1, 8))).
ROCKS_RENDERER_API int32
HeterogeneousVolumeDownsampleFactor(const HeterogeneousVolumeSettings& settings) noexcept;

// 축소 크기다(UE DivideAndRoundUp — ceil(size ÷ factor), factor ≥ 1).
ROCKS_RENDERER_API IntVec2 HeterogeneousVolumeDownsampledSize(const IntVec2& size,
                                                              int32 factor) noexcept;

// 업샘플 방식(clamp 0–2)·필터 방식(clamp 0–3)·bilateral 폭(clamp 0–11)이다.
ROCKS_RENDERER_API int32
HeterogeneousVolumeUpsampleMode(const HeterogeneousVolumeSettings& settings) noexcept;
ROCKS_RENDERER_API int32
HeterogeneousVolumeFilterMode(const HeterogeneousVolumeSettings& settings) noexcept;
ROCKS_RENDERER_API int32
HeterogeneousVolumeFilterWidth(const HeterogeneousVolumeSettings& settings) noexcept;

// 업샘플 반복 계획이다(UE CompositeHeterogeneousVolumes :1598–1677): 단계마다 배율(3 또는 2)과
// 합성이 읽을 남은 배율이다.
inline constexpr uint32 HeterogeneousVolumeMaxUpsampleSteps = 3;

struct HeterogeneousVolumeUpsamplePlan {
    int32 steps[HeterogeneousVolumeMaxUpsampleSteps] = {};
    uint32 stepCount = 0;
    int32 residualFactor = 1;
};

// 방식이 0이 아니면 배율 f > 1 동안 i = (f mod 3 = 0 ? 3 : 2)로 나눈다. f가 i로 나누어떨어지지
// 않으면(5·7) 멈춘다(47.5d절 결정 — UE는 텍스처 밖을 읽는다). 남은 f가 residualFactor다.
//   // 배율 6 → 단계 3, 2, 남은 배율 1
//   const auto plan = HeterogeneousVolumeUpsampleSteps(6, 2);
ROCKS_RENDERER_API HeterogeneousVolumeUpsamplePlan
HeterogeneousVolumeUpsampleSteps(int32 downsampleFactor, int32 upsampleMode) noexcept;

// velocity를 쓰는가다(UE ShouldWriteVelocity ∧ Cinematic — 셰이더 permutation).
ROCKS_RENDERER_API bool
HeterogeneousVolumeWritesVelocity(const HeterogeneousVolumeSettings& settings) noexcept;

// 오프라인 렌더 경로인가다(UE IsOfflineRender — Cinematic ∧ view offlineRender).
ROCKS_RENDERER_API bool
HeterogeneousVolumeOfflineRender(const HeterogeneousVolumeSettings& settings,
                                 const RenderView& view) noexcept;

// 볼륨을 holdout으로 그리는가다(UE IsHoldout — alpha 전파 ∧ 볼륨 holdout). propagateAlpha는 view
// 상수 ViewFlagPropagateAlpha bit다.
ROCKS_RENDERER_API bool HeterogeneousVolumeIsHoldout(const RenderHeterogeneousVolumeDesc& volume,
                                                     bool propagateAlpha) noexcept;

// CLOD 값이다(UE FLODValue — 기본 0, 0).
struct HeterogeneousVolumeLod {
    float lod = 0.0f;
    float bias = 0.0f;
};

// 볼륨의 CLOD다(UE CalcLOD — HeterogeneousVolumes.cpp:800–850, 원근 식만): 꺼졌으면 {0, 0}이다.
// MaxLOD = floor(log2(min 해상도)), world bounds가 view frustum과 겹치면 LOD = min(max(log2(min
// 해상도 ÷ 덮는 픽셀), 0), MaxLOD)(덮는 픽셀 = 2 × max(world 반 크기) ÷ (max(|중심 − 카메라| − 구
// 반경, near) × tan(가로 FOV/2) ÷ (render 폭 × 0.5 ÷ 축소 배율))), 아니면 MaxLOD다. bias =
// min(볼륨 mipBias + continuousLodBias, MaxLOD − LOD)다.
ROCKS_RENDERER_API HeterogeneousVolumeLod HeterogeneousVolumeContinuousLod(
    const HeterogeneousVolumeSettings& settings, const RenderView& view,
    const RenderHeterogeneousVolumeDesc& volume, const HeterogeneousVolumeBounds& worldBounds,
    int32 downsampleFactor) noexcept;

// LOD 계수 2^(lod + bias)다(UE CalcLODFactor).
ROCKS_RENDERER_API float HeterogeneousVolumeLodFactor(float lod, float bias) noexcept;

// 조명 캐시 해상도다(UE GetLightingCacheResolution — LOD 0): 계수 = (설정 덮어쓰기 > 0 ? 그것 :
// 볼륨 lightingDownsampleFactor)를 0.125 아래로 자르고, int(HeterogeneousVolumeResolution ÷
// 계수)를 x·y [1, 1024], z [1, 512]로 자른다.
//   // 해상도 128³, 계수 2 → 64³
//   const IntVec3 size = HeterogeneousVolumeLightingCacheResolution(desc, settings);
ROCKS_RENDERER_API IntVec3
HeterogeneousVolumeLightingCacheResolution(const RenderHeterogeneousVolumeDesc& volume,
                                           const HeterogeneousVolumeSettings& settings) noexcept;

// LOD를 넣은 캐시 해상도다(47.5d절 HV5): 볼륨 계수에 2^lod(bias 없음 — UE CalcLODFactor(LOD,
// 0))를 곱한다. 설정 덮어쓰기는 LOD와 무관하다.
ROCKS_RENDERER_API IntVec3 HeterogeneousVolumeLightingCacheResolution(
    const RenderHeterogeneousVolumeDesc& volume, const HeterogeneousVolumeSettings& settings,
    float lod) noexcept;

// 덮어쓰기를 넣은 볼륨 해상도다(UE GetVolumeResolution — 47.5f절 HV7a): 축마다 설정
// volumeResolutionOverride 성분이 > 0이면 그 값, 아니면 볼륨 voxelResolution 성분을 [1, 1024]로
// 자른다. 조명 캐시와 preshading 굽기 해상도가 읽는다.
//   // 볼륨 128³, 덮어쓰기 (0, 64, 0) → (128, 64, 128)
//   const IntVec3 size = HeterogeneousVolumeResolution(desc, settings);
ROCKS_RENDERER_API IntVec3
HeterogeneousVolumeResolution(const RenderHeterogeneousVolumeDesc& volume,
                              const HeterogeneousVolumeSettings& settings) noexcept;

// preshading 굽기 해상도다(UE RenderWithPreshading — PreshadingPipeline.cpp:1655–1668).
// preshadingClod 1이면 d = max(int(2^(lod + bias)), 1)(UE는 FIntVector ÷ float에서 float를 int로
// 자른다 — d = 0의 0 나눗셈 대신 1 하한)로 HeterogeneousVolumeResolution을 축마다 정수 나눗셈해
// [1, 1024]로 자른다. 2면 LOD를 넣은 조명 캐시 해상도, 그 밖이면 HeterogeneousVolumeResolution이다.
//   // 128³, lod 1.5·bias 0 → d = int(2.83) = 2 → 64³
//   const IntVec3 size = HeterogeneousVolumePreshadingResolution(desc, settings, {1.5f, 0.0f});
ROCKS_RENDERER_API IntVec3 HeterogeneousVolumePreshadingResolution(
    const RenderHeterogeneousVolumeDesc& volume, const HeterogeneousVolumeSettings& settings,
    const HeterogeneousVolumeLod& lod) noexcept;

// 가림 볼륨의 해상도다(47.5h절 HV4): HeterogeneousVolumeResolution을
// ambientOcclusionDownsampleFactor (0.125–32) × 2^lod로 나누어 조명 캐시처럼 자른다.
//   // 128³, 나누는 수 4, lod 1 → 16³
//   const IntVec3 size = HeterogeneousVolumeAmbientOcclusionResolution(desc, settings, 1.0f);
ROCKS_RENDERER_API IntVec3 HeterogeneousVolumeAmbientOcclusionResolution(
    const RenderHeterogeneousVolumeDesc& volume, const HeterogeneousVolumeSettings& settings,
    float lod) noexcept;

// settings가 정하는 가림 광선이다.
ROCKS_RENDERER_API HeterogeneousVolumeAmbientOcclusionRays
HeterogeneousVolumeAmbientOcclusionRaysOf(const HeterogeneousVolumeSettings& settings) noexcept;

// 구운 텍스처 형식이다(UE GetPreshadingPixelFormat): 0 R16Float, 1·2 RG11B10Ufloat(UE
// PF_FloatR11G11B10·PF_FloatRGB — 같은 형식), 3 RGBA16Float, 그 밖 RG11B10Ufloat다.
ROCKS_RENDERER_API graphics::PixelFormat
HeterogeneousVolumePreshadingFormat(const HeterogeneousVolumeSettings& settings) noexcept;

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
    // CLOD 값이다(47.5d절 HV5 — 캐시 해상도도 이 LOD다).
    HeterogeneousVolumeLod lod;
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

// 보이고 머티리얼이 있는 볼륨을 행 순서로 out에 담는다. 광원, 캐시 해상도, CLOD의 칸은 기본값이다.
// 오류: 할당 실패.
ROCKS_RENDERER_API Result<void>
GatherHeterogeneousVolumes(const RenderHeterogeneousVolumeTable& table,
                           Array<HeterogeneousVolumeViewItem>& out) noexcept;

// 장면 표에서 view 목록을 만든다(47.5b절): 보이고 머티리얼이 있고 world bounds가 frustum과 겹치는
// 볼륨을 depthSort면 world bounds 중심과 카메라의 거리 제곱 오름차순(같으면 행 순서 — UE
// FDepthCompareHeterogeneousVolumes), 아니면 행 순서로 놓고 볼륨마다 광원·CLOD(47.5d절 HV5)를
// 채운다. wanted가 거짓이면 빈 목록이다. 오류: 할당 실패.
//   HeterogeneousVolumeView volumes(allocator);
//   BuildHeterogeneousVolumeView(scene.HeterogeneousVolumes(), scene.Lights(), result.lights,
//                                result.lightGrid.localCount, settings, view, wanted, volumes);
ROCKS_RENDERER_API Result<void> BuildHeterogeneousVolumeView(
    const RenderHeterogeneousVolumeTable& table, const RenderLightTable& lightTable,
    const ViewLights& lights, uint32 localCount, const HeterogeneousVolumeSettings& settings,
    const RenderView& view, bool wanted, HeterogeneousVolumeView& out) noexcept;

} // namespace rocks::render
