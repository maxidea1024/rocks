#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderLightDesc.h>
#include <RendererShaders/RendererShaderParameters.h>

// 볼륨 구름의 설정·층 기하·추적 구간·위상·octave와 CPU 참조다(Docs/Design/Renderer 44.5a절 VC1 —
// UE VolumetricCloudRendering.cpp·VolumetricCloud.usf). 추적 셰이더(VC2)와 같은 식이다.
//
// 사용 예(렌더러 — view마다):
//   const VolumetricCloudLayer layer = VolumetricCloudLayerOf(lights.VolumetricCloud(),
//                                                             lights.SkyAtmosphere());
//   const VolumetricCloudTraceRange range = ComputeVolumetricCloudTraceRange(
//       layer, cameraKm, direction, true, depthCm);
//   if (range.trace) {
//       const VolumetricCloudSampleCounts samples = VolumetricCloudSampleCount(
//           range.tMaxCm - range.tMinCm, settings,
//           VolumetricCloudSampleCountMax(settings, lights.VolumetricCloud(), false));
//   }
namespace rocks::render {

// 설정 기본값(UE r.VolumetricCloud.* — VolumetricCloudRendering.cpp:40–80)이다. 거리는 km다.
inline constexpr float VolumetricCloudDefaultDistanceToSampleMaxCount = 15.0f;
inline constexpr uint32 VolumetricCloudDefaultSampleMinCount = 2;
// clamp 수 기본은 int32 최대다(UE 2147483647 — CVar가 int32다).
inline constexpr uint32 VolumetricCloudDefaultSampleClampCount =
    static_cast<uint32>(NumericLimits<int32>::Max());
inline constexpr float VolumetricCloudDefaultViewRaySampleMaxCount = 768.0f;
inline constexpr float VolumetricCloudDefaultNearSampleSpacing = 4.0f;
inline constexpr float VolumetricCloudDefaultReflectionRaySampleMaxCount = 80.0f;
inline constexpr uint32 VolumetricCloudDefaultStepSizeOnZeroConservativeDensity = 1;
// 그림자 표본 수 최대 기본(UE r.VolumetricCloud.Shadow.ViewRaySampleMaxCount)과 그림자 표본 수
// 기준(UE UVolumetricCloudComponent::BaseShadowRaySampleCount), 그림자 추적 거리 아래 끝(km — UE
// FMath::Max(0.1f, …))이다.
inline constexpr float VolumetricCloudDefaultShadowViewRaySampleMaxCount = 80.0f;
// 반사 view 그림자 표본 수 최대 기본(44.5f절 VC6c2 — UE
// r.VolumetricCloud.Shadow.ReflectionRaySampleMaxCount)이다.
inline constexpr float VolumetricCloudDefaultShadowReflectionRaySampleMaxCount = 24.0f;
inline constexpr float VolumetricCloudBaseShadowRaySampleCount = 10.0f;
inline constexpr double VolumetricCloudMinShadowTracingDistanceKm = 0.1;
// view 표본 수 기준(UE UVolumetricCloudComponent::BaseViewRaySampleCount)과 표본 수 최대의 아래
// 끝(UE FMath::Max(2.0f, …))이다.
inline constexpr float VolumetricCloudBaseViewRaySampleCount = 96.0f;
inline constexpr float VolumetricCloudMinSampleCountMax = 2.0f;
// 표본 수 거리의 아래 끝(cm — UE FMath::Max(1.0f, km × 1e5))이다.
inline constexpr double VolumetricCloudMinDistanceToSampleMaxCountCm = 1.0;
inline constexpr double VolumetricCloudKilometersToCentimeters = 100000.0;
inline constexpr double VolumetricCloudCentimetersToMeters = 0.01;
// 위상 g 자르기(UE SamplePhaseFunction)다.
inline constexpr double VolumetricCloudMaxPhaseG = 0.999;
// 다중 산란 항 수 상한(UE MSCOUNT = 1 + 최대 octave 둘)이다.
inline constexpr uint32 VolumetricCloudMaxOctaveCount = 3;
// 안전 소멸 계수(1/m — UE SafeExtinctionThreshold)다.
inline constexpr double VolumetricCloudSafeExtinction = 0.000001;
// 지면 기여(44.5f절 VC6f — UE VolumetricCloud.usf:971–1029)의 광선 투과율 최대 하한, 지면 쪽 길이
// 상한(cm — 5 km), 표본 수(x² 분포), 지면 반구 등방 휘도 배율(2π × 1/(4π))이다.
inline constexpr double VolumetricCloudGroundMinTransmittance = 0.01;
inline constexpr double VolumetricCloudGroundMaxDistanceCm = 500000.0;
inline constexpr uint32 VolumetricCloudGroundSampleCount = 5;
inline constexpr double VolumetricCloudGroundHemisphereIsotropic = 0.5;
// 머티리얼 소멸·발광 상한(UE SampleExtinctionCoefficients·SampleEmissive — [0, 65000]로
// 자른다)이다.
inline constexpr double VolumetricCloudMaxCoefficient = 65000.0;
// 빈 공간 건너뛰기 구의 반지름 ÷ slice 깊이다(UE 0.5 × 1.73 — 정육면체 대각의 절반).
inline constexpr double VolumetricCloudSkippingRadiusScale = 0.5 * 1.73;
// 반투명 위 구름(44.5f절 VC6h2)의 soft blending 거리 기본값(km — UE
// r.VolumetricCloud.SoftBlendingDistanceOnTranslucent)과 아래 끝(UE FMath::Max(0.0001f, …)), 구름
// 버퍼 UV 상한의 texel 여유(UE (n − 0.51) / n)다.
inline constexpr float VolumetricCloudDefaultSoftBlendingDistanceOnTranslucentKm = 0.5f;
inline constexpr float VolumetricCloudMinSoftBlendingDistanceOnTranslucentKm = 0.0001f;
inline constexpr double VolumetricCloudOnTranslucentUvMargin = 0.51;
// 구름 없음 깊이(km — UE MaxHalfFloat, 추적 RT1과 CPU 참조의 "층 없음" 값)다.
inline constexpr double VolumetricCloudNoDepthKm = 65504.0;
// 볼륨 렌더 타깃 방식 기본값(UE r.VolumetricRenderTarget.Mode 0)과 가장 큰 값(3 — 큰 값은 UE처럼
// 자른다), 재투영 최소 거리 기본값(km — UE 0)이다(44.5c절 VC3·44.5g절 VC8e1).
inline constexpr uint32 VolumetricRenderTargetDefaultMode = 0;
inline constexpr uint32 VolumetricRenderTargetMaxMode = 3;
// Mode 2 재구성 크기 배율의 기본값·아래 끝(44.5g절 VC8e1 — UE r.VolumetricRenderTarget.Scale 1,
// [0.1, 1])이다.
inline constexpr float VolumetricRenderTargetDefaultScale = 1.0f;
inline constexpr float VolumetricRenderTargetMinScale = 0.1f;
inline constexpr float VolumetricRenderTargetDefaultMinDistanceKmToEnableReprojection = 0.0f;
// min/max 재구성·합성이 disocclusion·업샘플을 끄는 거리 기본값(km — 44.5g절 VC8c, UE
// r.VolumetricRenderTarget.MinimumDistanceKmToDisableDisoclusion 5)이다.
inline constexpr float VolumetricRenderTargetDefaultMinDistanceKmToDisableDisocclusion = 5.0f;
// 구름 그림자 맵 설정 기본값이다(44.5d절 VC4 — UE r.VolumetricCloud.ShadowMap.* :168–218):
// snap 길이(km), 추적 표본 최대, 광원 거리 덮어쓰기(km — 0이면 쓰지 않음), 지평 표본 배수, 최대
// 해상도, 공간 필터 반복 수(최대 4), 시간 필터 새 프레임 가중(1이면 끔)이다. 범위 상한은 CVar
// 범위다(광원 거리 덮어쓰기 — far = 2 × 거리가 RGBA16Float 안, 최대 해상도 — 장치 2D 한도).
inline constexpr float VolumetricCloudShadowMapDefaultSnapLength = 20.0f;
inline constexpr float VolumetricCloudShadowMapDefaultRaySampleMaxCount = 128.0f;
inline constexpr float VolumetricCloudShadowMapDefaultRaySampleHorizonMultiplier = 2.0f;
inline constexpr uint32 VolumetricCloudShadowMapDefaultMaxResolution = 2048;
inline constexpr uint32 VolumetricCloudShadowMapMaxResolutionLimit = 16384;
inline constexpr uint32 VolumetricCloudShadowMapDefaultSpatialFiltering = 1;
inline constexpr uint32 VolumetricCloudShadowMapMaxSpatialFiltering = 4;
inline constexpr float VolumetricCloudShadowMapMaxLightDistanceOverride = 32000.0f;
// 구름 sky AO 설정 기본값이다(44.5e절 VC5 — UE r.VolumetricCloud.SkyAO.* :138–166): snap 길이(km),
// 최대 해상도(상한은 그림자 맵과 같다), 추적 표본 수, 필터 켬. 표본 수 상한은 CVar 범위다.
inline constexpr float VolumetricCloudSkyAoDefaultSnapLength = 20.0f;
inline constexpr uint32 VolumetricCloudSkyAoDefaultMaxResolution = 2048;
inline constexpr uint32 VolumetricCloudSkyAoDefaultTraceSampleCount = 10;
inline constexpr uint32 VolumetricCloudSkyAoMaxTraceSampleCount = 65536;
// 실시간 sky light capture 구름의 해상도 나눔(44.5f절 VC6d1 — UE
// r.SkyLight.RealTimeReflectionCapture.VolumetricCloudResolutionDivider 2, [1, 8])과 그 구름의
// 머티리얼 발광 상한(UE MaterialMaxEmissiveValue — 10 bit float 최대)이다.
inline constexpr uint32 VolumetricCloudSkyCaptureDefaultResolutionDivider = 2;
inline constexpr uint32 VolumetricCloudSkyCaptureMaxResolutionDivider = 8;
// 빈 공간 건너뛰기(44.5h절 VC7a — UE r.VolumetricCloud.EmptySpaceSkipping.*)의 부피 깊이 기본값과
// 아래 끝(km — UE FMath::Max(1, CVar)), slice 수(UE ThreadGroupSizeZ 64 — CS 묶음 z), 앞 깊이
// 텍스처 한 변(UE 32)이다.
inline constexpr float VolumetricCloudDefaultEmptySpaceSkippingVolumeDepthKm = 40.0f;
inline constexpr float VolumetricCloudMinEmptySpaceSkippingVolumeDepthKm = 1.0f;
inline constexpr uint32 VolumetricCloudEmptySpaceSkippingSliceCount = 64;
inline constexpr uint32 VolumetricCloudEmptySpaceSkippingResolution = 32;
// local 광원 그림자 표본 수 기본값과 상한이다(44.5h절 VC7b — UE
// r.VolumetricCloud.LocalLights.ShadowSampleCount 12, clamp 0–128).
inline constexpr float VolumetricCloudDefaultLocalLightsShadowSampleCount = 12.0f;
inline constexpr float VolumetricCloudMaxLocalLightsShadowSampleCount = 128.0f;
inline constexpr double VolumetricCloudSkyCaptureMaxEmissive = 64512.0;

// 설정(render.volumetric_cloud.*)이다.
struct VolumetricCloudSettings {
    bool enabled = true;
    // 표본 수가 최대에 이르는 추적 거리(km)다.
    float distanceToSampleMaxCount = VolumetricCloudDefaultDistanceToSampleMaxCount;
    uint32 sampleMinCount = VolumetricCloudDefaultSampleMinCount;
    uint32 sampleClampCount = VolumetricCloudDefaultSampleClampCount;
    float viewRaySampleMaxCount = VolumetricCloudDefaultViewRaySampleMaxCount;
    float reflectionRaySampleMaxCount = VolumetricCloudDefaultReflectionRaySampleMaxCount;
    // 보수 밀도가 0인 표본을 만나면 건너뛰는 표본 수다(VC2 추적이 쓴다).
    uint32 stepSizeOnZeroConservativeDensity =
        VolumetricCloudDefaultStepSizeOnZeroConservativeDensity;
    // 그림자 ray march 표본 수 최대(VC2 — UE Shadow.ViewRaySampleMaxCount)다.
    float shadowViewRaySampleMaxCount = VolumetricCloudDefaultShadowViewRaySampleMaxCount;
    // 반사 view 그림자 ray march 표본 수 최대(44.5f절 VC6c2 — UE
    // Shadow.ReflectionRaySampleMaxCount)다.
    float shadowReflectionRaySampleMaxCount =
        VolumetricCloudDefaultShadowReflectionRaySampleMaxCount;
    // 앞의 구름에 가려진 표본의 그림자 ray march 표본 수를 줄이는 몫이다(44.5g절 14항 — UE에 없음,
    // 쓸 때 0–1). 표본 수 × (1 − 몫 × (1 − 그 표본까지의 투과율))이고, 0이면 늘 같은 수(UE)다.
    float shadowOccludedSampleReduction = 0.0f;
    // 가까운 구름의 매질을 읽는 간격(m, 44.5g절 VC8c 21 — UE에 없음)이다. 추적 표본의 간격이 이보다
    // 넓으면 칸마다 여러 자리에서 읽어 평균한다. 0이면 한 자리만 읽는다(UE). 반사와 하늘빛 capture
    // view는 쓰지 않는다.
    float nearSampleSpacing = VolumetricCloudDefaultNearSampleSpacing;
    // 먼 sky light·대기 광원을 구름 조명에 쓰는가다(UE EnableDistantSkyLightSampling·
    // EnableAtmosphericLightsSampling — 기본 켬).
    bool distantSkyLightSampling = true;
    bool atmosphericLightsSampling = true;
    // 구름에 공중 원근을 덮는가다(44.5f절 VC6a — UE
    // r.VolumetricCloud.EnableAerialPerspectiveSampling, 기본 켬). 대기가 없는 view는 켜도 적용하지
    // 않는다.
    bool aerialPerspectiveSampling = true;
    // 고품질 공중 원근(44.5f절 VC6h1 — UE r.VolumetricCloud.HighQualityAerialPerspective, 기본
    // 끔)이다. 켜면 추적은 AP·추적 안 안개를 빼고, 추적 해상도 AP ray march pass와 구름 위 안개
    // pass가 구름 버퍼를 덮는다(VolumetricCloudUsesHighQualityAerialPerspective가 view마다 정한다).
    bool highQualityAerialPerspective = false;
    // CS 추적을 끄는가다(44.5g절 VC8a — UE r.VolumetricCloud.DisableCompute, 기본 0). 끄면 모든
    // 추적이 PS다.
    bool disableCompute = false;
    // 빈 공간 건너뛰기(44.5h절 VC7a — UE r.VolumetricCloud.EmptySpaceSkipping, 기본 끔)다. 켜면
    // 추적 CS 앞에서 머티리얼 출력 노드(VolumetricCloudEmptySpaceSkippingOutput)로 view 32 × 32
    // 칸마다 매질이 시작하는 깊이를 구하고 추적이 그 앞을 건너뛴다(반사·하늘빛 capture view는 하지
    // 않는다). 부피 깊이(km — 쓸 때 1 이상, UE .VolumeDepth 40), 시작 slice bias(UE
    // .StartTracingSliceBias 0), 모서리 표본(UE .SampleCorners 1 — 켜면 slice마다 중심과 모서리
    // 여덟)이다.
    bool emptySpaceSkipping = false;
    float emptySpaceSkippingVolumeDepthKm = VolumetricCloudDefaultEmptySpaceSkippingVolumeDepthKm;
    float emptySpaceSkippingStartTracingSliceBias = 0.0f;
    bool emptySpaceSkippingSampleCorners = true;
    // local 광원 표본(44.5h절 VC7b — UE r.VolumetricCloud.EnableLocalLightsSampling, 기본 끔)이다.
    // 켜면 추적 CS가 표본마다 광원 격자의 local 광원(산란 배율 > 0)을 광원까지 그림자 행진해 더한다
    // (PS 추적은 하지 않는다 — UE도 CS 전용). 그림자 표본 수(UE .LocalLights.ShadowSampleCount
    // 12 — 쓸 때 0–128)다.
    bool localLightsSampling = false;
    float localLightsShadowSampleCount = VolumetricCloudDefaultLocalLightsShadowSampleCount;
    // 구름 안개(44.5f절 VC6b): 늦게 적용(합성 PS — UE r.VolumetricCloud.ApplyFogLate, 기본 켬, VRT
    // Mode 0일 때만)과 모든 추적 픽셀에 적용(UE r.VolumetricCloud.ApplyFogOnAllPixel, 기본 끔)이다.
    bool applyFogLate = true;
    bool applyFogOnAllPixel = false;
    // 반투명 위 구름(44.5f절 VC6h2 — UE r.VolumetricCloud.SoftBlendingDistanceOnTranslucent, km)의
    // soft blending 거리다: 반투명 표면이 구름 앞 깊이보다 이만큼 뒤에서 구름을 다 덮는다.
    float softBlendingDistanceOnTranslucentKm =
        VolumetricCloudDefaultSoftBlendingDistanceOnTranslucentKm;
    // 늦은 안개의 반투명 위 구름(44.5f절 VC6h3 — UE
    // r.VolumetricCloud.ApplyFogLate.CloudOnTranslucent, 기본 끔)이다. 켜고 늦은 안개(Mode 0)면
    // 재구성이 안개 든 버퍼를 하나 더 내고 반투명이 그것을
    // 읽는다(VolumetricCloudFogsCloudOnTranslucent).
    bool applyFogLateCloudOnTranslucent = false;
    // 볼륨 렌더 타깃 방식(44.5c절 VC3·44.5g절 VC8e1 — 0 = 1/4 추적 + 1/2 재구성 + 업샘플, 1 = 1/2
    // 추적 + 업샘플, 2 = 재구성의 1/4 추적 + 전체 해상도 재구성, 3 = 전체 해상도 추적 — UE
    // r.VolumetricRenderTarget.Mode, 3보다 크면 3)이다.
    uint32 renderTargetMode = VolumetricRenderTargetDefaultMode;
    // Mode 2 재구성 크기 배율(44.5g절 VC8e1 — UE r.VolumetricRenderTarget.Scale, [0.1, 1]로
    // 자름)이다.
    float renderTargetScale = VolumetricRenderTargetDefaultScale;
    // 재구성이 history를 재투영하는 최소 앞 깊이(km — UE MinimumDistanceKmToEnableReprojection)와
    // history 상자 제약(UE ReprojectionBoxConstraint)이다.
    float minDistanceKmToEnableReprojection =
        VolumetricRenderTargetDefaultMinDistanceKmToEnableReprojection;
    bool reprojectionBoxConstraint = false;
    // min/max 재구성·합성(44.5g절 VC8c)이 깊이가 모두 이 거리(km) 이상이면 disocclusion을 보지 않고
    // bilinear로 업샘플한다(UE MinimumDistanceKmToDisableDisoclusion — 0 아래는 0으로 본다).
    float minDistanceKmToDisableDisocclusion =
        VolumetricRenderTargetDefaultMinDistanceKmToDisableDisocclusion;
    // 구름 그림자 맵(44.5d절 VC4 — UE r.VolumetricCloud.ShadowMap.*)이다. 시간 필터 가중이 1보다
    // 작으면 1/2 해상도로 추적하고 프레임마다 오프셋을 돌린다(UE 실제 동작 — history 없음).
    bool shadowMap = true;
    float shadowMapSnapLength = VolumetricCloudShadowMapDefaultSnapLength;
    bool shadowMapSnapToPixelGrid = true;
    float shadowMapRaySampleMaxCount = VolumetricCloudShadowMapDefaultRaySampleMaxCount;
    float shadowMapLightDistanceOverride = 0.0f;
    float shadowMapRaySampleHorizonMultiplier =
        VolumetricCloudShadowMapDefaultRaySampleHorizonMultiplier;
    uint32 shadowMapMaxResolution = VolumetricCloudShadowMapDefaultMaxResolution;
    uint32 shadowMapSpatialFiltering = VolumetricCloudShadowMapDefaultSpatialFiltering;
    float shadowMapTemporalNewFrameWeight = 1.0f;
    // 대기 광원 0의 whole-scene directional 그림자를 구름 추적이 읽는가다(44.5d절 VC4b2 — UE
    // r.VolumetricCloud.Shadow.SampleAtmosphericLightShadowmap, 광원이 castShadowsOnClouds일 때).
    bool sampleAtmosphericLightShadowmap = true;
    // 반투명(Forward 조명)·물 표면이 대표 directional 광원의 구름 그림자를 정점마다 표본하는가다
    // (44.5d절 VC4b3b — UE r.SupportCloudShadowOnForwardLitTranslucent·
    // r.Water.SingleLayerWater.SupportCloudShadow, 둘 다 BootCVar 기본 끔). 상수
    // CloudShadowSampling의 정점 경로 마커가 된다.
    bool cloudShadowOnForwardLitTranslucent = false;
    bool cloudShadowOnSingleLayerWater = false;
    // 구름 sky AO 맵(44.5e절 VC5 — UE r.VolumetricCloud.SkyAO.*)이다. 켜도 sky light의
    // cloudAmbientOcclusion이 켜져 있어야 맵을 만든다. 필터는 켜면 한 번이다.
    bool skyAo = true;
    float skyAoSnapLength = VolumetricCloudSkyAoDefaultSnapLength;
    uint32 skyAoMaxResolution = VolumetricCloudSkyAoDefaultMaxResolution;
    uint32 skyAoTraceSampleCount = VolumetricCloudSkyAoDefaultTraceSampleCount;
    bool skyAoFiltering = true;
    // 실시간 sky light capture 구름 face의 해상도 나눔(44.5f절 VC6d1 — face 크기 = max(1, cube 크기
    // ÷ 나눔), [1, 8]로 자른다)이다.
    uint32 skyCaptureResolutionDivider = VolumetricCloudSkyCaptureDefaultResolutionDivider;
    // 실시간 sky light capture 구름이 주 view의 대기 광원 0 불투명 그림자를 읽는가(44.5f절 VC6d3 —
    // CVar render.sky_light.real_time_capture.shadow_from_opaque, UE 기본 0)다.
    bool skyCaptureShadowFromOpaque = false;
};

// 층 기하와 추적 거리다(UE FVolumetricCloudCommonShaderParameters 몫 — VolumetricCloudRendering.cpp
// :1747–1768). 반지름은 km, 거리는 cm다.
struct VolumetricCloudLayer {
    Vec3d centerKm;
    double planetRadiusKm = 0.0;
    double bottomRadiusKm = 0.0;
    double topRadiusKm = 0.0;
    double tracingStartMaxDistanceCm = 0.0;
    double tracingStartDistanceFromCameraCm = 0.0;
    double tracingMaxDistanceCm = 0.0;
    RenderVolumetricCloudTracingMaxDistanceMode tracingMaxDistanceMode =
        RenderVolumetricCloudTracingMaxDistanceMode::DistanceFromCloudLayerEntryPoint;
};

// 층 기하다. 대기가 있으면(present) 행성 중심·반지름은 대기 것이고 구름 planetRadiusKm은 쓰지
// 않는다(UE와 같다). 없으면 중심 (0, 0, −행성 반지름) km다(world 원점이 지면).
ROCKS_RENDERER_API VolumetricCloudLayer VolumetricCloudLayerOf(
    const RenderVolumetricCloudDesc& cloud, const RenderSkyAtmosphereDesc& atmosphere) noexcept;

// 광선 하나의 추적 구간이다. trace가 거짓이면 그리지 않는다(UE 셰이더 이른 return).
struct VolumetricCloudTraceRange {
    bool trace = false;
    double tMinCm = 0.0;
    double tMaxCm = 0.0;
};

// 추적 구간이다(UE VolumetricCloud.usf:529–705). rayOriginKm은 world km(층 중심과 같은 공간),
// rayDirection은 단위 벡터다. depthTest가 참이면(UE OpaqueIntersectionMode ≥ 2) 깊이 버퍼 거리
// depthDistanceCm이 층 진입보다 앞이면 그리지 않고 뒤면 그 거리에서 자른다.
// orthographic이면(44.5f절 VC6e — 광선 원점은 픽셀 근평면 점) 깊이 시험일 때 원점이 층 꼭대기 구
// 안이면 그리지 않고(UE :566), 깊이 시험은 tMax < orthoFarPlaneCm(카메라 기준 먼 평면)일 때만
// 한다(UE :626). 최대 거리 방식의 재진입 자르기는 깊이 시험이면 늘 한다(UE :683).
ROCKS_RENDERER_API VolumetricCloudTraceRange
ComputeVolumetricCloudTraceRange(const VolumetricCloudLayer& layer, const Vec3d& rayOriginKm,
                                 const Vec3d& rayDirection, bool depthTest, double depthDistanceCm,
                                 bool orthographic = false, double orthoFarPlaneCm = 0.0) noexcept;

// 표본 수 최대다: max(2, min(96 × view 배율, view 최대)). reflection이면 반사 배율·반사 최대다(UE
// VolumetricCloudRendering.cpp:1773·2356–2358).
ROCKS_RENDERER_API double VolumetricCloudSampleCountMax(const VolumetricCloudSettings& settings,
                                                        const RenderVolumetricCloudDesc& cloud,
                                                        bool reflection) noexcept;

// 가까운 구름의 매질을 읽는 간격(cm — nearSampleSpacing)이다. reflection(반사와 하늘빛 capture
// view)이면 0이고, 0은 표본 칸마다 한 자리만 읽는다는 뜻이다(44.5g절 VC8c 21).
ROCKS_RENDERER_API double
VolumetricCloudNearSampleSpacingCm(const VolumetricCloudSettings& settings,
                                   bool reflection) noexcept;

// 카메라에서 distanceCm 떨어진 표본 칸(길이 stepCm)에서 매질을 읽을 자리의 수(1 이상)다. 자리
// 사이는 spacingCm보다 촘촘하지 않고 멀수록 넓어진다. 추적 셰이더와 같은 식이다.
// 예: VolumetricCloudNearPartCount(50000.0, 7500.0, 800.0) == 8, 간격이 0이면 늘 1이다.
ROCKS_RENDERER_API uint32 VolumetricCloudNearPartCount(double distanceCm, double stepCm,
                                                       double spacingCm) noexcept;

// 구간 하나의 표본 수다: evaluated는 step(= 구간 ÷ evaluated)을 정하고, traced는 루프가 멈추는
// 수(clamp 뒤 — 걸리면 구간 앞부분만 추적한다)다(UE VolumetricCloud.usf:709–716).
struct VolumetricCloudSampleCounts {
    uint32 evaluated = 0;
    uint32 traced = 0;
};

// 구간 rangeCm의 표본 수다: evaluated = max(최소, 최대 × saturate(구간 ÷ max(1, 거리 km × 1e5)))를
// 내린 값, traced = min(evaluated, clamp 수)다.
ROCKS_RENDERER_API VolumetricCloudSampleCounts VolumetricCloudSampleCount(
    double rangeCm, const VolumetricCloudSettings& settings, double sampleCountMax) noexcept;

// 이중 Henyey–Greenstein 위상이다(UE SamplePhaseFunction): g·g2를 [−0.999, 0.999]로, blend를
// [0, 1]로 자르고 HG(g, −cosθ)와 HG(g2, −cosθ)를 blend로 섞는다. cosTheta는 광원 쪽 방향과 광선
// 방향의 내적이다.
ROCKS_RENDERER_API double VolumetricCloudPhase(double cosTheta, double g, double g2,
                                               double blend) noexcept;

// 다중 산란 항 하나다(산란·소멸 계수 1/m, 위상).
struct VolumetricCloudOctave {
    Vec3d scattering;
    Vec3d extinction;
    double phase = 0.0;
};

// 다중 산란 항들이다(count는 1 + octave 수).
struct VolumetricCloudOctaves {
    uint32 count = 1;
    VolumetricCloudOctave octaves[VolumetricCloudMaxOctaveCount];
};

// 다중 산란 항이다(UE SetupParticipatingMediaContext·SetupParticipatingMediaPhaseContext): 항 0은
// albedo × 소멸·소멸·기본 위상이고, 항 i는 앞 항의 산란·소멸에 배율을 곱하며(배율은 항마다 제곱),
// 위상은 lerp(등방, 기본 위상, 위상 배율)이다(위상 배율도 항마다 제곱). octaveCount는 덧붙는 항
// 수(0–2 — 넘으면 2)다.
ROCKS_RENDERER_API VolumetricCloudOctaves ComputeVolumetricCloudOctaves(
    const Vec3d& albedo, const Vec3d& extinction, double multiScatteringScattering,
    double multiScatteringExtinction, double multiScatteringPhase, uint32 octaveCount,
    double basePhase) noexcept;

// 그림자 표본 수다: max(2, min(10 × 그림자 배율, 그림자 view 최대))다(UE
// VolumetricCloudRendering.cpp:1774). reflection이면 반사 view 값(그림자 반사 배율·반사 최대
// — 44.5f절 VC6c2, UE :2359–2361)이다.
ROCKS_RENDERER_API double VolumetricCloudShadowSampleCount(const VolumetricCloudSettings& settings,
                                                           const RenderVolumetricCloudDesc& cloud,
                                                           bool reflection) noexcept;

// 구름 조명 광원 하나(대기 광원 번호 0·1)다: 광원 쪽 단위 벡터, 지면 투과율 뒤 조도 × 구름 산란
// 배율(대기 광원 표본을 끄면 0), 있음이다.
struct VolumetricCloudLight {
    Vec3d toLight;
    // 구름 조도(UE Light0IlluminanceFinal — raw × 구름 산란 배율, 대기 광원 표본을 끄면 0)다.
    Vec3d illuminance;
    // raw 조도(44.5f절 VC6f — UE Light0Illuminance: 표본마다 대기 투과율이면 대기 밖 조도, 아니면
    // 지면 투과율 뒤 조도)다. 지면 기여만 쓴다.
    Vec3d rawIlluminance;
    bool enabled = false;
};

// 구름이 표본마다 대기 투과율을 곱하는가다(44.5f절 VC6f — 구름
// usePerSampleAtmosphericLightTransmittance ∧ 대기 있음).
ROCKS_RENDERER_API bool
VolumetricCloudUsesPerSampleAtmosphere(const RenderVolumetricCloudDesc& cloud,
                                       const RenderSkyAtmosphereDesc& atmosphere) noexcept;

// 대기 광원 하나의 구름 입력이다(44.5b절 VC2·44.5f절 VC6f — UE :644–663). rawIlluminance는
// VolumetricCloudUsesPerSampleAtmosphere가 참이면 대기 밖 조도, 아니면 지면 투과율 뒤 조도다. 구름
// 조도는 그 값 × 광원의 구름 산란 배율이고, 대기 광원 표본을 끄면 0이다.
//
// 예: view.lights[i] = MakeVolumetricCloudLight(*light, outerSpaceIlluminance, settings);
ROCKS_RENDERER_API VolumetricCloudLight
MakeVolumetricCloudLight(const RenderLightDesc& light, const Vec3d& rawIlluminance,
                         const VolumetricCloudSettings& settings) noexcept;

// view 하나의 구름 상수 입력이다.
struct VolumetricCloudViewInputs {
    // 카메라 위치(world cm)다.
    Vec3d cameraLocationCm;
    VolumetricCloudLight lights[RenderAtmosphereLightCount];
    // 추적 텍스처 크기(view의 1/2 올림)다.
    IntVec2 traceSize;
    // 반사 view인가다(표본 수 최대가 반사 값).
    bool reflection = false;
    // 직교 view인가와 그 먼 평면(cm — 카메라 기준, 44.5f절 VC6e)이다.
    bool orthographic = false;
    double orthoFarPlaneCm = 0.0;
    // 표본마다 대기 투과율인가다(44.5f절 VC6f — 구름 usePerSampleAtmosphericLightTransmittance ∧
    // 대기 있음, UE ShouldUsePerSampleAtmosphereTransmittance).
    bool perSampleAtmosphereTransmittance = false;
};

// 추적 텍스처 크기(Mode 1 — ceil(view / 2))다.
ROCKS_RENDERER_API IntVec2 VolumetricCloudTraceSize(const IntVec2& viewSize) noexcept;

// view 하나의 볼륨 렌더 타깃 배치다(44.5c절 VC3·44.5g절 VC8e1 — UE
// FVolumetricRenderTargetViewStateData). 크기는 텍스처 크기, 오프셋은 재구성 픽셀 배수 × 배수 안의
// 이번 추적 자리다.
struct VolumetricCloudRenderTarget {
    uint32 mode = VolumetricRenderTargetDefaultMode;
    // 합성이 읽는 크기(Mode 0 재구성 ceil(view / 2), Mode 1 추적 ceil(view / 2), Mode 2 재구성
    // round(view × 배율), Mode 3 추적 view)와 추적 크기다.
    IntVec2 reconstructSize;
    IntVec2 traceSize;
    // 재구성 → 추적 배수(Mode 0은 2, Mode 2는 4 — 재구성이 없으면 1)다.
    uint32 reconstructDownsample = 1;
    // 이번 프레임 번호(0 — 배수² − 1)와 픽셀 오프셋(재구성이 없으면 늘 (0, 0))이다.
    uint32 frameId = 0;
    IntVec2 pixelOffset;
    // 추적 픽셀 t → 장면 픽셀 위치 t·S + B(view 기준)다.
    Vec2d traceScale;
    Vec2d traceBias;
    // 추적이 읽는 깊이 좌표 t·Z + 바이어스와 끝 자리(포함)다. 1/2 깊이(Mode 0·1)는 view 기준,
    // 장면 깊이(Mode 2·3·직접 배치 — fullResolutionDepth)는 view 원점을 더한 텍스처 좌표다.
    uint32 depthScale = 1;
    IntVec2 depthBias;
    IntVec2 depthLast;
    bool fullResolutionDepth = false;
    // 장면 색에 바로 추적하는 배치인가다(44.5f절 VC6c2 — 반사·sky capture view, UE VRT 없음).
    bool direct = false;
};

// 그리는 방식이다: 3보다 크면 3이다(UE FMath::Clamp(Mode, 0, 3)). 예:
// VolumetricCloudRenderTargetMode(7)은 3이다.
ROCKS_RENDERER_API uint32 VolumetricCloudRenderTargetMode(uint32 requested) noexcept;

// 방식이 history로 재구성하는가다(44.5g절 VC8e1 — Mode 0·2, UE GetCompositionCloudTextures). 예:
// VolumetricCloudRenderTargetReconstructs(2)는 참이다.
constexpr bool VolumetricCloudRenderTargetReconstructs(uint32 mode) noexcept {
    return mode == 0 || mode == 2;
}

// 구름 안개를 합성에서 늦게 덮는가다(44.5g절 VC8e1 — UE
// ShouldVolumetricCloudsApplyFogDuringUpsampling :387): applyFogLate ∧ Mode 0·2다. 예:
// VolumetricCloudAppliesFogLate(true, 1)은 거짓이다.
constexpr bool VolumetricCloudAppliesFogLate(bool applyFogLate, uint32 mode) noexcept {
    return applyFogLate && VolumetricCloudRenderTargetReconstructs(mode);
}

// 배치를 정한다(UE Initialise·GetTracingCoordTo*ScaleBias·추적 view jitter — 44.5g절 VC8e1 표).
// viewRectMin·viewSize는 장면 텍스처 안 view 사각형, previousFrameId는 직전 프레임 번호(history가
// 없으면 0)이고 이번 번호는 (직전 + 1) mod 배수², 오프셋은 UE 순서(2 × 2 {0, 2, 3, 1}, 4 × 4)다.
// scale은 Mode 2 재구성 크기 배율([0.1, 1]로 자른다 — 다른 방식은 읽지 않는다)이다. mode는
// VolumetricCloudRenderTargetMode를 거친다.
//
// 사용 예:
//   const VolumetricCloudRenderTarget target = VolumetricCloudRenderTargetOf(
//       view.viewRectMin, view.renderSize, mode, history ? history->frameId : 0u, scale);
ROCKS_RENDERER_API VolumetricCloudRenderTarget
VolumetricCloudRenderTargetOf(const IntVec2& viewRectMin, const IntVec2& viewSize, uint32 mode,
                              uint32 previousFrameId, float scale) noexcept;

// 반사·sky capture·직교 view의 직접 배치다(44.5f절 VC6c2 — UE :2903–2950): 추적 크기 = view 크기,
// 추적 픽셀 → 장면 픽셀 배율 1·치우침 0.5, 깊이는 장면 깊이 버퍼(배율 1, 바이어스 view 원점 —
// 44.5g절 VC8e1), 재구성 없음(방식 1 — 안개는 추적 안)이다.
//
// 사용 예:
//   const VolumetricCloudRenderTarget target =
//       VolumetricCloudDirectTargetOf(view.viewRectMin, view.renderSize);
ROCKS_RENDERER_API VolumetricCloudRenderTarget
VolumetricCloudDirectTargetOf(const IntVec2& viewRectMin, const IntVec2& viewSize) noexcept;

// 구름 history 재투영 행렬이다(44.5g절 VC8c 11): 현재 clip → 직전 clip에, history를 만든 뒤로
// 구름이 바람에 실려 간 거리 travel(world cm — 바람 속도 × 지난 시간)을 되돌리는 이동을 끼운다. 이
// 자리의 구름은 그때 travel만큼 뒤에 있었다. travel이 0이면 clipToPrevClip 그대로다. 행렬 둘은 TAA
// jitter를 뺀 현재 view의 것이다.
//
// 사용 예:
//   inputs.clipToPrevClip = VolumetricCloudClipToPrevClip(
//       result.clipToPrevClip, view.clipToTranslatedWorldNoJitter,
//       view.translatedWorldToClipNoJitter, cloud.windVelocity * (view.time - historyTime));
ROCKS_RENDERER_API Mat4d VolumetricCloudClipToPrevClip(const Mat4d& clipToPrevClip,
                                                       const Mat4d& clipToTranslatedWorld,
                                                       const Mat4d& translatedWorldToClip,
                                                       const Vec3d& travel) noexcept;

// 재구성 입력이다: history가 있는가, 노출 전 배율 보정(이번 ÷ 직전), 파란 잡음 jitter를 쓰는가(주
// view — 반사·capture는 0.5), 현재 clip → 직전 clip, TAA jitter를 뺀 clip → translated
// world(RenderView clipToTranslatedWorldNoJitter)다. forwardShading은 합성이 모든 픽셀을 물
// 픽셀로 보는가다(44.5f절 VC6j 개정 515 — GBuffer B가 없는 view, UE ForwardShadingEnable).
struct VolumetricCloudReconstructInputs {
    bool historyValid = false;
    float preExposureCorrection = 1.0f;
    bool jitter = true;
    bool forwardShading = false;
    Mat4d clipToPrevClip = Mat4d::Identity();
    Mat4d clipToTranslatedWorld = Mat4d::Identity();
};

// 구름 안개 칸 cloudFog(44.5f절 VC6b — UE :742–752·:2365·:2377–2388)를 싣는다. heightFog는 view가
// 장면 height fog를 그리는가, fog는 view가 안개 pass를 그리는가(height fog ∨ 지역 안개 볼륨),
// volumetricFog는 view가 볼륨 안개를 그리는가, mode는 실제로 그리는 VRT 방식(0–3)이다. 늦게 적용
// (VolumetricCloudAppliesFogLate — applyFogLate ∧ Mode 0·2)이면 추적 안 안개 둘을 끄고 합성
// 마커를 켠다(fog일 때 — UE FApplyFog).
ROCKS_RENDERER_API void ApplyVolumetricCloudFog(VolumetricCloudConstants& constants,
                                                const VolumetricCloudSettings& settings,
                                                bool heightFog, bool fog, bool volumetricFog,
                                                uint32 mode) noexcept;

// 고품질 공중 원근(44.5f절 VC6h1 — UE :2765–2770)을 view에 쓰는가다: 공중 원근 표본 켬 ∧
// atmospherePresent(view가 장면 대기를 그린다) ∧ 설정 켬 ∧ 반사·sky capture view 아님
// (reflectionCapture 거짓). 예: VolumetricCloudUsesHighQualityAerialPerspective(settings, true,
// false).
ROCKS_RENDERER_API bool
VolumetricCloudUsesHighQualityAerialPerspective(const VolumetricCloudSettings& settings,
                                                bool atmospherePresent,
                                                bool reflectionCapture) noexcept;

// 추적 CS 선택 입력이다(44.5g절 VC8a — UE ShouldUseComputeForCloudTracing).
struct VolumetricCloudComputeSupport {
    // VolumetricCloudSettings::disableCompute다.
    bool disableCompute = false;
    // 장치 형식 능력에서 RGBA16Float(휘도·투과율)·RG16Float(깊이)가 StorageRead·StorageWrite를
    // 모두 갖는가다(UE PF_FloatRGBA·PF_G16R16F typed UAV load).
    bool colorStorage = false;
    bool depthStorage = false;
    // 머티리얼에 추적 CS 항목이 있는가다(형식이 compute·typed UAV load를 컴파일했다).
    bool computeShader = false;
    // 출력 대상이 여러 표본인가다(직접 배치 MSAA 직교 view — UE도 MSAA는 PS다).
    bool multisample = false;
    // 출력 색 대상을 storage로 쓸 수 있는가다(44.5g절 VC8b): 추적 텍스처는 늘 참이고, 직접 배치는
    // 장면 색이 Storage 용도일 때(VolumetricCloudSceneColorStorage)다.
    bool targetStorage = false;
    // R16Float가 StorageWrite를 갖는가다(44.5g절 VC8e2 — 일반 추적 CS는 holdout 덮개 쓰기 slot 2를
    // 늘 묶는다, UE PF_R16F UAV).
    bool holdoutStorage = false;
};

// 볼륨 구름 추적을 CS로 하는가다(44.5g절 VC8a·VC8b·VC8e2): CVar가 끄지 않음 ∧ 두 형식 storage
// 읽기·쓰기 ∧ CS 항목 있음 ∧ 1표본 ∧ 출력 대상 storage ∧ R16Float storage 쓰기. 아니면 PS다(UE 정식
// 갈래). 예: 기본 장치에서 VolumetricCloudTraceUsesCompute({false, true, true, true, false, true,
// true})는 참이다.
constexpr bool
VolumetricCloudTraceUsesCompute(const VolumetricCloudComputeSupport& support) noexcept {
    return !support.disableCompute && support.colorStorage && support.depthStorage &&
           support.computeShader && !support.multisample && support.targetStorage &&
           support.holdoutStorage;
}

// 볼륨 구름 추적이 min/max 깊이 갈래인가다(44.5g절 VC8c — UE
// ShouldVolumetricCloudTraceWithMinMaxDepth ∧ FCloudMinAndMaxDepth): VRT Mode 0 ∧ 직접
// 배치(반사·capture·직교 view) 아님 ∧ CS 갈래 (VolumetricCloudTraceUsesCompute) ∧ 머티리얼에
// min/max CS 항목 있음. 참이면 1/4 min/max 깊이· closest 결과·min/max 재구성·합성을 쓴다. 예:
// VolumetricCloudTraceUsesMinMaxDepth(0, false, true, true)는 참이고 Mode 1이면 거짓이다.
constexpr bool VolumetricCloudTraceUsesMinMaxDepth(uint32 mode, bool direct, bool compute,
                                                   bool minMaxShader) noexcept {
    return mode == 0 && !direct && compute && minMaxShader;
}

// 볼륨 구름 추적 CS가 추적 안 안개에 지역 안개 볼륨을 덮는가다(44.5g절 VC8d — UE
// FCloudLocalFogVolume, VolumetricCloudRendering.cpp:2631): view에 지역 안개 볼륨이 있음 ∧ 늦은
// 안개 아님(VolumetricCloudAppliesFogLate — ApplyVolumetricCloudFog와 같은 식) ∧ 실시간 sky
// capture face 아님이다. 고품질 공중 원근과 무관하다(UE와 같다 — 그 안개 pass는 지역 안개가
// 없다). PS 갈래는 참이어도 읽지 않는다. 예: VolumetricCloudTraceAppliesLocalFogVolumes(true,
// true, 1, false)는 참이고 Mode 0이면 거짓이다.
constexpr bool VolumetricCloudTraceAppliesLocalFogVolumes(bool hasVolumes, bool applyFogLate,
                                                          uint32 mode,
                                                          bool realTimeCapture) noexcept {
    return hasVolumes && !VolumetricCloudAppliesFogLate(applyFogLate, mode) && !realTimeCapture;
}

// 직접 배치 view의 1표본 장면 색에 Storage 용도를 더하는가다(44.5g절 VC8b — UE SceneColor UAV):
// 추적이 장면 색에 바로 섞음(직접 배치 ∧ 고품질 공중 원근 아님) ∧ 1표본 ∧ CVar가 CS를 끄지 않음 ∧
// RGBA16Float storage 읽기·쓰기. 머티리얼에 CS가 없으면 그 용도는 쓰이지 않는다(PS 갈래).
// 예: VolumetricCloudSceneColorStorage(true, 1, false, true)는 참이다.
constexpr bool VolumetricCloudSceneColorStorage(bool directBlend, uint32 sampleCount,
                                                bool disableCompute, bool colorStorage) noexcept {
    return directBlend && sampleCount == 1 && !disableCompute && colorStorage;
}

// 빈 공간 건너뛰기 slice 깊이(cm — 44.5h절 VC7a, UE GetEmptySpaceSkippingSliceDepth)다: max(1, 부피
// 깊이) km ÷ slice 수(VolumetricCloudEmptySpaceSkippingSliceCount). 예: 기본 40 km면 62500 cm다.
ROCKS_RENDERER_API double
VolumetricCloudEmptySpaceSkippingSliceDepthCm(const VolumetricCloudSettings& settings) noexcept;

// local 광원 그림자 표본 수다(44.5h절 VC7b — UE clamp(CVar, 0, 128)). 예: 기본 12, 200이면 128이다.
ROCKS_RENDERER_API float
VolumetricCloudLocalLightsShadowSampleCount(const VolumetricCloudSettings& settings) noexcept;

// 빈 공간 건너뛰기를 하는가다(44.5h절 VC7a — UE ShouldUseComputeCloudEmptySpaceSkipping ∧ 반사
// 아님): 요청(설정 켬 ∧ 반사·하늘빛 capture view 아님 —
// VolumetricCloudTraceInputs::emptySpaceSkipping) ∧ 추적 CS 갈래(VolumetricCloudTraceUsesCompute) ∧
// 머티리얼에 빈 공간 건너뛰기 CS 있음. 예: VolumetricCloudUsesEmptySpaceSkipping(true, true,
// true)는 참이고 PS 갈래면 거짓이다.
constexpr bool VolumetricCloudUsesEmptySpaceSkipping(bool requested, bool compute,
                                                     bool shader) noexcept {
    return requested && compute && shader;
}

// 추적 CS 퍼뮤테이션이다(44.5h절 VC7b — UE FCloudSampleLocalLights): local 광원 요청 ∧ CS 갈래면
// 1(RendererShaders VolumetricCloudTraceLocalLightsPermutation), 아니면 0이다. PS 갈래는
// 퍼뮤테이션이 없다(렌더러가 Warning 한 번). 예: VolumetricCloudTraceLocalLightsPermutationId(true,
// false)는 0이다.
constexpr uint32 VolumetricCloudTraceLocalLightsPermutationId(bool requested,
                                                              bool compute) noexcept {
    return requested && compute ? 1u : 0u;
}

// 추적 출력 칸(44.5g절 VC8b — cloudTraceOutput)을 싣는다. blendSceneColor는 추적이 장면 색에 바로
// 섞는가(직접 배치 ∧ 고품질 공중 원근 아님)다. localFogVolumes는 추적 CS가 지역 안개 볼륨을
// 덮는가(VC8d — VolumetricCloudTraceAppliesLocalFogVolumes)다. accumulateHoldout은 추적 CS가
// holdout 덮개를 쓰는가(VC8e2 — VolumetricCloudAccumulatesHoldout ∧ 직접 배치 아님)다. 예:
// ApplyVolumetricCloudTraceOutput(constants, true, false, false)면 (1, 0, 0, 0)이다.
ROCKS_RENDERER_API void ApplyVolumetricCloudTraceOutput(VolumetricCloudConstants& constants,
                                                        bool blendSceneColor, bool localFogVolumes,
                                                        bool accumulateHoldout) noexcept;

// 고품질 공중 원근 view의 구름 상수를 고친다(44.5f절 VC6h1 — UE bSkipAerialPerspective·
// bSkipHeightFog): 추적 AP 칸(cloudAerialPerspective.x)과 추적 안 안개 칸(cloudFog.x·.y)을 0으로,
// cloudHighQuality를 (1, skyInMainPass, 0, 0)으로 둔다. 늦은 안개 칸(cloudFog.z)은 그대로다.
// skyInMainPass는 대기를 주 pass에 그리는가다(아니면 AP pass 휘도가 0 — UE 주 pass 숨김).
// ApplyVolumetricCloudFog 뒤에 부른다.
ROCKS_RENDERER_API void
ApplyVolumetricCloudHighQualityAerialPerspective(VolumetricCloudConstants& constants,
                                                 bool skyInMainPass) noexcept;

// 반투명 위 구름 칸(44.5f절 VC6h2 — HeightFogConstants::cloudOnTranslucent)을 싣는다. vrt는 view가
// 구름을 볼륨 렌더 타깃으로 그리는가(구름 pass를 그림 ∧ 반사·sky capture·직교 view 아님 — 직접
// 배치는 버퍼가 없다)다. 켜면 (1, max(1e-4, soft km), UV 상한)이고 UV 상한은 구름 버퍼(합성 원본 —
// VolumetricCloudRenderTarget::reconstructSize, 44.5g절 VC8e1) 크기 n의 (n − 0.51) / n이다. 끄면
// (0, soft, 1, 1)이다. 예: ApplyVolumetricCloudOnTranslucent(fog, settings, target.reconstructSize,
// true).
ROCKS_RENDERER_API void ApplyVolumetricCloudOnTranslucent(HeightFogConstants& constants,
                                                          const VolumetricCloudSettings& settings,
                                                          const IntVec2& cloudSize,
                                                          bool vrt) noexcept;

// 재구성이 반투명용 안개 든 버퍼를 내는가다(44.5f절 VC6h3 — UE
// ShouldVolumetricCloudsApplyFogDuringUpsamplingForCloudOnTranslucent): CVar
// applyFogLateCloudOnTranslucent ∧ 늦은 안개 표지(constants.cloudFog.z > 0 — 늦은 안개 ∧ Mode 0 ∧
// view 안개, ApplyVolumetricCloudFog 뒤의 상수)다. 예:
// VolumetricCloudFogsCloudOnTranslucent(settings, cloudConstants).
ROCKS_RENDERER_API bool
VolumetricCloudFogsCloudOnTranslucent(const VolumetricCloudSettings& settings,
                                      const VolumetricCloudConstants& constants) noexcept;

// 반투명 위 구름이 읽는 구름 버퍼 텍셀 하나다(44.5f절 VC6h2): 색(rgb는 노출 배율을 나눈 값, w는
// 투과율), 구름 앞 깊이와 추적이 끝난 깊이(km — 표면 거리보다 가까우면 표면 거리로 본다), bilinear
// 가중이다.
struct VolumetricCloudOnTranslucentTexel {
    Vec4d cloud;
    double frontKm = 0.0;
    double traceKm = 0.0;
    double weight = 0.0;
};

// 반투명 안개 위에 구름을 덮는다(44.5f절 VC6h2 — UE GetCloudLuminanceTransmittanceOverFog, 셰이더
// TranslucentFog와 같은 식). fog는 (rgb 노출 전, 투과율), texels는 표면 UV를 둘러싼 구름 버퍼 텍셀
// 넷(가중 합 1), distanceKm는 카메라 → 표면 거리, softKm는 soft blending 거리(> 0)다. 텍셀마다 안쪽
// 거리 = distanceKm − frontKm가 0 이하면 덮지 않고, 아니면 min(softKm, traceKm − frontKm)에 걸쳐
// 덮는다. 그래서 바로 뒤에 불투명 물체가 있는 표면은 그 물체와 같은 양의 구름을 받는다.
// 예: VolumetricCloudOnTranslucentTexel texel{cloud, 1.2, 40.0, 1.0};
//     VolumetricCloudOverTranslucentFog(fog, Span<const VolumetricCloudOnTranslucentTexel>(&texel,
//     1), 5.0, 0.5).
ROCKS_RENDERER_API Vec4d VolumetricCloudOverTranslucentFog(
    const Vec4d& fog, Span<const VolumetricCloudOnTranslucentTexel> texels, double distanceKm,
    double softKm) noexcept;

// 배치·재구성 값을 구름 상수에 싣는다(추적 크기·합성 크기·추적 좌표·1/2 깊이 좌표·재구성 칸).
ROCKS_RENDERER_API void
ApplyVolumetricCloudRenderTarget(VolumetricCloudConstants& constants,
                                 const VolumetricCloudRenderTarget& target,
                                 const VolumetricCloudSettings& settings,
                                 const VolumetricCloudReconstructInputs& inputs) noexcept;

// `VolumetricCloud` 상수 블록이다(44.5b절 — 층 중심은 카메라 기준 km, 먼 sky light는 셰이더가 대기
// LUT·sky SH로 정하고 상수는 켬만 싣는다).
ROCKS_RENDERER_API VolumetricCloudConstants ComputeVolumetricCloudConstants(
    const RenderVolumetricCloudDesc& cloud, const RenderSkyAtmosphereDesc& atmosphere,
    const VolumetricCloudSettings& settings, const VolumetricCloudViewInputs& view) noexcept;

// 추적 PS의 광원 투과율 방식이다(44.5d절 VC4b): RayMarch는 x² ray march(머티리얼 매크로
// MATERIAL_VOLUMETRIC_ADVANCED_RAYMARCH_VOLUME_SHADOW 1), ShadowMap은 구름 그림자 맵의 광학 깊이(0
// — 고급 출력 노드가 없는 머티리얼 포함, UE :1069–1077), None은 맵이 없는 ShadowMap(광원 투과율
// 1)이다.
enum class VolumetricCloudLightTransmittance : uint8 {
    RayMarch,
    ShadowMap,
    None
};

// 그림자 맵 광학 깊이 콜백이다: 대기 광원 번호와 표본의 translated 위치(cm — 카메라 상대, 광선 방향
// × 거리로 GPU와 같다)를 받아 광학 깊이를 돌려준다. 보통 Renderer/VolumetricCloudShadow.h
// SampleVolumetricCloudShadow로 구현한다. context는 입력의 shadowContext다.
using VolumetricCloudShadowOpticalDepthFunction = double (*)(uint32 light,
                                                             const Vec3d& translatedCm,
                                                             const void* context) noexcept;

// 불투명 그림자 콜백이다(44.5d절 VC4b2 — 대기 광원 0의 whole-scene directional 그림자): 표본의
// translated 위치(cm — 카메라 상대)를 받아 가시도(0–1)를 돌려준다. context는 입력의
// opaqueShadowContext다.
using VolumetricCloudOpaqueShadowFunction = double (*)(const Vec3d& translatedCm,
                                                       const void* context) noexcept;

// 대기 투과율 콜백이다(44.5f절 VC6f — UE GetAtmosphereTransmittance): 대기 광원 번호(0·1)와 표본의
// 행성 중심 기준 위치(km)를 받아 광원 쪽 투과율을 돌려준다. context는 입력의
// atmosphereTransmittanceContext다.
using VolumetricCloudAtmosphereTransmittanceFunction = Vec3d (*)(uint32 light,
                                                                 const Vec3d& planetPositionKm,
                                                                 const void* context) noexcept;

// 분리 공중 원근 fade 거리 하한(km — UE One centimeter minimum, :2370·:2372)이다.
inline constexpr double VolumetricCloudMinAerialPerspectiveFadeKm = 0.00001;

// 분리 공중 원근 fade 역수(1/km — 1 ÷ max(fade, 1 cm), UE :2370·:2372)다.
ROCKS_RENDERER_API double VolumetricCloudAerialPerspectiveFadeInverse(float fadeKm) noexcept;

// 구름 장면이 Mie·Rayleigh 분리 AP 볼륨을 원하는가다(44.5f절 VC6a2 — UE
// VolumetricCloudWantsSeparatedAtmosphereMieRayLeigh: 구름이 있고 켜졌으며 공중 원근 Mie 또는
// Rayleigh 시작 거리 > 0).
ROCKS_RENDERER_API bool
VolumetricCloudWantsSeparatedAerialPerspective(const RenderVolumetricCloudDesc& cloud,
                                               const VolumetricCloudSettings& settings) noexcept;

// 공중 원근 콜백이다(44.5f절 VC6a): tAP 표본의 translated 위치(cm — 카메라 상대)를 받아 (휘도 rgb,
// 회색 투과율)을 돌려준다(노출 전 배율 1). context는 입력의 aerialPerspectiveContext다.
using VolumetricCloudAerialPerspectiveFunction = Vec4d (*)(const Vec3d& translatedCm,
                                                           const void* context) noexcept;

// 그림자 맵 경로의 항 octave 투과율 exp(−광학 깊이 × f^octave)다(UE :1156–1164
// pow(MsExtinctionFactor, ms) — ray march 갈래의 항 2 = f³과 다르다). f는 다중 산란 소멸
// 배율(saturate 뒤)이다.
ROCKS_RENDERER_API double VolumetricCloudShadowMapOctaveTransmittance(double opticalDepth,
                                                                      double extinctionFactor,
                                                                      uint32 octave) noexcept;

// 구름 추적 CPU 참조의 매질을 뺀 입력이다(44.5b절 — 추적 PS와 같은 식). 매질은
// TraceVolumetricCloudColumn(Renderer/VolumetricCloudTrace.h)이 따로 받는다.
struct VolumetricCloudTraceInput {
    VolumetricCloudLayer layer;
    // 광선 원점(world km — 층 중심과 같은 공간, 원근은 카메라·직교는 픽셀 근평면 점)과 단위 광선
    // 방향이다.
    Vec3d cameraKm;
    Vec3d direction;
    // 깊이 버퍼 거리(cm — 원점에서, 깊이 시험은 늘 켬, 하늘은 큰 값)다.
    double depthCm = 0.0;
    // 직교 view인가와 먼 평면(cm — 카메라 기준)이다(44.5f절 VC6e — ComputeVolumetricCloudTraceRange
    // 같은 인자).
    bool orthographic = false;
    double orthoFarPlaneCm = 0.0;
    VolumetricCloudSettings settings;
    double sampleCountMax = 0.0;
    // 가까운 구름의 매질을 읽는 간격(cm — VolumetricCloudNearSampleSpacingCm)이다. 0이면 표본마다
    // 한 자리만 읽는다.
    double nearSampleSpacingCm = 0.0;
    double shadowSampleCount = 0.0;
    double shadowTracingDistanceCm = 0.0;
    double stopTracingTransmittanceThreshold = 0.0;
    // 머티리얼의 고급 출력(VolumetricAdvancedMaterialOutput) 정의다. advanced가 거짓이면 위상은
    // 등방이고 다중 산란 항이 없다. perSamplePhase면 위상을 표본마다, 아니면 광선마다 한 번
    // 읽는다. overridesAmbientOcclusion이면 먼 하늘빛에 바닥 가림 대신 매질의
    // ambientOcclusion을 곱한다. clampsMultiScattering이면 산란 배율을 [0, 1]로 자른다.
    // hasConservativeDensity면 매질이 층 밖의 점에서도 보수 밀도를 준다(밀도 0이면 그림자 행진이
    // 멈추지 않고 건너뛴다).
    bool advanced = false;
    uint32 octaveCount = 0;
    bool perSamplePhase = false;
    bool overridesAmbientOcclusion = false;
    bool clampsMultiScattering = false;
    bool hasConservativeDensity = false;
    VolumetricCloudLight lights[RenderAtmosphereLightCount];
    // 먼 sky light 휘도와 sky light 바닥 가시성(1 − 가림)이다.
    Vec3d distantSkyLuminance;
    double skyLightBottomVisibility = 1.0;
    // 첫 표본 위치 TMin + jitter·step의 jitter(0–1 — 0.5는 반사 view 값, 주 view는 파란 잡음 값)다.
    double jitter = 0.5;
    // 광원 투과율 방식과 ShadowMap의 광학 깊이 콜백·문맥이다(44.5d절 VC4b). ShadowMap인데 콜백이
    // 없으면 결과 색이 NaN이다(잘못된 입력 — 다른 방식으로 바꾸지 않는다).
    VolumetricCloudLightTransmittance lightTransmittance =
        VolumetricCloudLightTransmittance::RayMarch;
    VolumetricCloudShadowOpticalDepthFunction shadowOpticalDepth = nullptr;
    const void* shadowContext = nullptr;
    // 불투명 그림자 콜백·문맥이다(44.5d절 VC4b2). 있으면 산란 있는 표본의 광원 0 항 투과율
    // 모두에 곱한다(UE PMC.TransmittanceToLight0 *= OpaqueShadow). 없으면 곱하지 않는다.
    VolumetricCloudOpaqueShadowFunction opaqueShadow = nullptr;
    const void* opaqueShadowContext = nullptr;
    // 표본마다 대기 투과율 콜백·문맥이다(44.5f절 VC6f). 있으면 켜진 광원마다 층 안 표본의 그 값을
    // 그 광원의 모든 항 투과율에 곱한다(UE PMC.TransmittanceToLight 시작 값). 없으면 1이다.
    VolumetricCloudAtmosphereTransmittanceFunction atmosphereTransmittance = nullptr;
    const void* atmosphereTransmittanceContext = nullptr;
    // 지면 기여(44.5f절 VC6f — UE MATERIAL_VOLUMETRIC_ADVANCED_GROUND_CONTRIBUTION)와 구름 지면
    // albedo다. 산란 있는 표본의 먼 sky 휘도에 광원 raw 조도의 지면 반사를 더한다.
    bool groundContribution = false;
    Vec3d groundAlbedo;
    // 공중 원근 콜백·문맥이다(44.5f절 VC6a). 있으면 소멸 있는 표본이 하나라도 있는 광선(tAP 가중 합
    // > 0 — UE bApplyFogOnCloud)의 휘도를 L = AP.rgb × (1 − T̄) + AP.a × L로 덮는다(T̄ = 평균
    // 투과율 — 멈춤 문턱으로 0을 만들기 전 값, 출력 투과율은 바꾸지 않는다). 없으면 덮지 않는다.
    VolumetricCloudAerialPerspectiveFunction aerialPerspective = nullptr;
    const void* aerialPerspectiveContext = nullptr;
};

// 층 안 매질이 상수인 CPU 참조 입력이다(매질은 1/m·albedo·발광 휘도/m·위상·다중 산란).
struct VolumetricCloudLayerReferenceInput : VolumetricCloudTraceInput {
    Vec3d extinction;
    Vec3d albedo;
    Vec3d emissive;
    double phaseG = 0.0;
    double phaseG2 = 0.0;
    double phaseBlend = 0.0;
    double multiScatteringScattering = 1.0;
    double multiScatteringExtinction = 1.0;
    double multiScatteringPhase = 1.0;
};

// 추적 PS 출력(노출 전 배율 1)이다: color = (휘도, 회색 투과율), depthKm = (앞 깊이, 깊이 버퍼
// 거리).
struct VolumetricCloudLayerReferenceResult {
    Vec4d color{0.0, 0.0, 0.0, 1.0};
    Vec2d depthKm;
};

// 추적 PS 한 픽셀의 CPU 참조다(VolumetricCloudTrace.rsf와 같은 식 — 그림자는 lightTransmittance
// 방식, 표본 t = TMin + (i + jitter)·step).
ROCKS_RENDERER_API VolumetricCloudLayerReferenceResult
EvaluateVolumetricCloudLayerReference(const VolumetricCloudLayerReferenceInput& input) noexcept;

// CPU 참조 입력이다: 수평 무한 상수 밀도 층(곡률 없음 — 시험 기하) 하나와 광선·광원 하나.
struct VolumetricCloudSlabInput {
    // 층 바닥·꼭대기 높이(world z cm)다. 층 밖은 매질이 없다.
    double bottomCm = 0.0;
    double topCm = 0.0;
    // 매질(UE 머티리얼 출력 — albedo, 소멸 1/m, 발광 휘도/m, 위상 g·g2·blend, 다중 산란 배율·octave
    // 수)이다.
    Vec3d albedo;
    Vec3d extinction;
    Vec3d emissive;
    double phaseG = 0.0;
    double phaseG2 = 0.0;
    double phaseBlend = 0.0;
    double multiScatteringScattering = 1.0;
    double multiScatteringExtinction = 1.0;
    double multiScatteringPhase = 1.0;
    uint32 octaveCount = 0;
    // 광선(world cm·단위 방향)과 추적 구간(cm)·표본 수(step을 정하는 수 — 평가 수), 루프가 멈추는
    // 수(추적 수 — 0이면 표본 수), 투과율 멈춤 문턱이다.
    Vec3d originCm;
    Vec3d direction;
    double tMinCm = 0.0;
    double tMaxCm = 0.0;
    uint32 sampleCount = 1;
    uint32 tracedSampleCount = 0;
    double stopTracingTransmittanceThreshold = 0.0;
    // 광원 쪽 단위 벡터와 조도다.
    Vec3d toLight;
    Vec3d lightIlluminance;
};

// CPU 참조 결과다(휘도, 광선 투과율).
struct VolumetricCloudSlabResult {
    Vec3d luminance;
    Vec3d transmittance{1.0, 1.0, 1.0};
};

// 층 하나를 지나는 광선의 휘도·투과율이다(UE 추적 루프 — 표본 t = TMin + (i + 0.5)·StepT, 에너지
// 보존 적분 (S − S·T)/max(σt, 1e-6), 발광은 모든 항에 더한다). 주의: UE 주 view는 blue noise
// jitter이고 0.5는 반사 추적 값이다(Renderer 44.5a절). 광원 쪽 투과율은 표본에서 층 꼭대기까지의
// 해석 해(exp(−σt,i·거리))이고, 광원이 수평 아래면 0이다. 층 밖 표본은 건너뛴다(UE 보수 밀도 0 —
// 건너뛰기 1).
ROCKS_RENDERER_API VolumetricCloudSlabResult
EvaluateVolumetricCloudSlab(const VolumetricCloudSlabInput& input) noexcept;

} // namespace rocks::render
