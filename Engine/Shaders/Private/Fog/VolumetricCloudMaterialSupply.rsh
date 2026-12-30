// 볼륨 구름 머티리얼을 자리마다 부르는 공급 값이다(Docs/Design/Renderer 44.5절, UE VolumetricCloudMaterialPixelCommon.ush).
// 추적하는 셰이더(Fog/VolumetricCloudTrace.rsf)와 경로 추적(PathTracing/PathTracingCloud.rsf)이 같이 쓴다. MaterialContext.rsh,
// BasePass/MaterialPassSupply.rsh, VolumetricCloudConstants.rsh를 먼저 include한다. MaterialCommon.rsh는 이 파일이 include한다.
//
// 사용 예:
//   VolumetricCloudBeginInputs(svPosition, origin, direction);    // 광선마다 한 번
//   if (VolumetricCloudUpdate(translated, 0.0, 0.0) > 0.0) {      // 자리를 옮기고 보수 밀도를 받는다
//       const SurfaceAttributes surface = EvaluateMaterialSurface(VolumetricCloudInputs);
//   }
#pragma once

// 머티리얼 volume 공급 값이다(UE UpdateMaterialCloudParam — VolumetricCloudMaterialPixelCommon.ush:45–76). 고도는 cm다.
static float VolumetricCloudPassAltitude;
static float VolumetricCloudPassAltitudeInLayer;
static float VolumetricCloudPassNormAltitude;
static float VolumetricCloudPassShadowDistance;
static float4 VolumetricCloudPassConservativeDensity;
static float3 VolumetricCloudPassWorldPosition;
static float VolumetricCloudPassSkippingRadius;

#define MaterialPassCloudSampleAltitude(c) VolumetricCloudPassAltitude
#define MaterialPassCloudSampleAltitudeInLayer(c) VolumetricCloudPassAltitudeInLayer
#define MaterialPassCloudSampleNormAltitudeInLayer(c) VolumetricCloudPassNormAltitude
#define MaterialPassCloudSampleShadowSampleDistance(c) VolumetricCloudPassShadowDistance
#define MaterialPassVolumeSampleConservativeDensity(c) VolumetricCloudPassConservativeDensity
#define MaterialPassCloudEmptySpaceSkippingSphereCenterWorldPosition(c) VolumetricCloudPassWorldPosition
#define MaterialPassCloudEmptySpaceSkippingSphereRadius(c) VolumetricCloudPassSkippingRadius

#include "/Engine/Private/Material/MaterialCommon.rsh"
#include "/Engine/Private/Fog/VolumetricCloudCommon.rsh"

#if defined(MATERIAL_VOLUMETRIC_ADVANCED) && MATERIAL_VOLUMETRIC_ADVANCED
#define VOLUMETRIC_CLOUD_ADVANCED 1
#define VOLUMETRIC_CLOUD_OCTAVE_COUNT (1u + uint(MATERIAL_VOLUMETRIC_ADVANCED_MULTISCATTERING_OCTAVE_COUNT))
#else
#define VOLUMETRIC_CLOUD_ADVANCED 0
#define VOLUMETRIC_CLOUD_OCTAVE_COUNT 1u
#endif

#if defined(MATERIAL_VOLUMETRIC_ADVANCED_CONSERVATIVE_DENSITY) && MATERIAL_VOLUMETRIC_ADVANCED_CONSERVATIVE_DENSITY
#define VOLUMETRIC_CLOUD_CONSERVATIVE_DENSITY 1
#else
#define VOLUMETRIC_CLOUD_CONSERVATIVE_DENSITY 0
#endif

// 머티리얼 소멸·발광 상한(UE SampleExtinctionCoefficients·SampleEmissive — [0, 65000])이다.
static const float VolumetricCloudMaxCoefficient = 65000.0;
// 빈 공간 건너뛰기(44.5h절 VC7a)의 구 반지름 배율(UE 0.5 × 1.73 — 정육면체 대각 절반)이다.
static const float VolumetricCloudSkippingRadiusScale = 0.5 * 1.73;
static MaterialInputs VolumetricCloudInputs;

// view forward(translated world 단위 벡터)다.
float3 VolumetricCloudViewForward() {
    return normalize(float3(translatedWorldToView[0].z, translatedWorldToView[1].z, translatedWorldToView[2].z));
}

// 광선 하나의 머티리얼 입력을 시작한다(svPosition은 장면 픽셀 위치 xy·PS 보간 zw다).
void VolumetricCloudBeginInputs(float4 svPosition, float3 origin, float3 direction) {
    VolumetricCloudInputs = (MaterialInputs)0;
    MATERIAL_PASS_FILL_VIEW_FIELDS(VolumetricCloudInputs);
    [unroll] for (uint channel = 0; channel < MATERIAL_MAX_TEXCOORDS; ++channel) {
        MaterialPassTexCoords[channel] = float2(0.0, 0.0);
    }

    VolumetricCloudInputs.svPosition = svPosition;
    VolumetricCloudInputs.twoSidedSign = 1.0;
    VolumetricCloudInputs.vertexColor = float4(1.0, 1.0, 1.0, 1.0);
    VolumetricCloudInputs.vertexNormal = float3(0.0, 0.0, 1.0);
    VolumetricCloudInputs.vertexTangent = float3(1.0, 0.0, 0.0);
    VolumetricCloudInputs.tangentToWorld = float3x3(1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0);
    VolumetricCloudInputs.unMirrored = 1.0;
    VolumetricCloudInputs.pixelNormal = float3(0.0, 0.0, 1.0);
    VolumetricCloudInputs.screenPosition = mul(float4(origin + direction, 1.0), translatedWorldToClip);
}

// 표본 위치(translated world cm)의 공급 값과 머티리얼 위치 칸을 갱신하고 보수 밀도를 돌려준다(UE UpdateMaterialCloudParam).
// skippingSliceCm은 빈 공간 건너뛰기 slice 깊이다(44.5h절 VC7a — 주 행진·빈 공간 건너뛰기 표본은 cloudEmptySpaceSkipping.x,
// 그림자·지면 표본은 0 — UE SPACE_SKIPPING_SLICE_DEPTH_OFF). 머티리얼 구 반지름은 그 0.865배다.
float VolumetricCloudUpdate(float3 translated, float shadowDistance, float skippingSliceCm) {
    VolumetricCloudPassSkippingRadius = VolumetricCloudSkippingRadiusScale * skippingSliceCm;
    const float radiusKm = length(translated * VolumetricCloudCentimetersToKilometers - cloudLayerCenterKm.xyz);
    VolumetricCloudPassAltitude = (radiusKm - cloudLayerCenterKm.w) * VolumetricCloudKilometersToCentimeters;
    VolumetricCloudPassAltitudeInLayer = (radiusKm - cloudLayerRadiiKm.x) * VolumetricCloudKilometersToCentimeters;
    VolumetricCloudPassNormAltitude =
        saturate((radiusKm - cloudLayerRadiiKm.x) / (cloudLayerRadiiKm.y - cloudLayerRadiiKm.x));
    VolumetricCloudPassShadowDistance = shadowDistance;
    VolumetricCloudPassWorldPosition = (cameraPositionHigh + cameraPositionLow) + translated;
    VolumetricCloudInputs.translatedWorldPosition = translated;
    VolumetricCloudInputs.translatedWorldPositionNoShaderOffsets = translated;
    VolumetricCloudInputs.worldPosition = MaterialPassDoubleFromParts(cameraPositionHigh, cameraPositionLow + translated);
    VolumetricCloudInputs.worldPositionNoShaderOffsets = VolumetricCloudInputs.worldPosition;
    // 구름은 인스턴스가 없다 — local 위치는 world 위치다(UE와 같다).
    VolumetricCloudInputs.localPosition = VolumetricCloudPassWorldPosition;
    VolumetricCloudInputs.localPositionNoShaderOffsets = VolumetricCloudPassWorldPosition;
    VolumetricCloudInputs.primitivePosition = VolumetricCloudPassWorldPosition;
    VolumetricCloudInputs.primitivePositionNoShaderOffsets = VolumetricCloudPassWorldPosition;
    // 직교 view는 view forward다(44.5f절 VC6e — UE VolumetricCloudMaterialPixelCommon.ush:56 그대로, 원근의 카메라 쪽과 부호가 반대).
    VolumetricCloudInputs.cameraVector = cloudProjection.x > 0.0 ? VolumetricCloudViewForward() : normalize(-translated);
    VolumetricCloudInputs.reflectionVector = -VolumetricCloudInputs.cameraVector;
    // 사용자가 주지 않으면 매질이 있을 수 있다(1)이다.
    VolumetricCloudPassConservativeDensity = float4(1.0, 1.0, 1.0, 1.0);
#if VOLUMETRIC_CLOUD_CONSERVATIVE_DENSITY
    VolumetricCloudPassConservativeDensity = EvaluateMaterialCustomOutput_VolumetricAdvancedMaterialOutput6(VolumetricCloudInputs);
#endif
    return VolumetricCloudPassConservativeDensity.x;
}

// 다중 산란 배율(UE GetVolumetricAdvancedMaterialOutput3–5 — 아니면 1)이다.
float3 VolumetricCloudMultiScatteringFactors() {
    float3 factors = float3(1.0, 1.0, 1.0);
#if VOLUMETRIC_CLOUD_ADVANCED
#if defined(MATERIAL_VOLUMETRIC_ADVANCED_CLAMP_MULTISCATTERING_CONTRIBUTION) && MATERIAL_VOLUMETRIC_ADVANCED_CLAMP_MULTISCATTERING_CONTRIBUTION
    factors.x = saturate(EvaluateMaterialCustomOutput_VolumetricAdvancedMaterialOutput3(VolumetricCloudInputs).x);
#else
    factors.x = EvaluateMaterialCustomOutput_VolumetricAdvancedMaterialOutput3(VolumetricCloudInputs).x;
#endif
    factors.y = saturate(EvaluateMaterialCustomOutput_VolumetricAdvancedMaterialOutput4(VolumetricCloudInputs).x);
    factors.z = saturate(EvaluateMaterialCustomOutput_VolumetricAdvancedMaterialOutput5(VolumetricCloudInputs).x);
#endif
    return factors;
}

// 위상 함수의 g 둘과 섞는 비율이다. 고급 출력이 없으면 모두 0이라 등방이다.
float3 VolumetricCloudPhaseShape() {
    float3 shape = float3(0.0, 0.0, 0.0);
#if VOLUMETRIC_CLOUD_ADVANCED
    shape = float3(EvaluateMaterialCustomOutput_VolumetricAdvancedMaterialOutput0(VolumetricCloudInputs).x,
                   EvaluateMaterialCustomOutput_VolumetricAdvancedMaterialOutput1(VolumetricCloudInputs).x,
                   EvaluateMaterialCustomOutput_VolumetricAdvancedMaterialOutput2(VolumetricCloudInputs).x);
#endif
    return shape;
}

// 광원 하나의 위상이다(UE SamplePhaseFunction — 고급 출력이 없으면 등방).
float VolumetricCloudLightPhase(float cosTheta) {
    float phase = VolumetricCloudIsotropicPhase;
#if VOLUMETRIC_CLOUD_ADVANCED
    const float3 shape = VolumetricCloudPhaseShape();
    phase = VolumetricCloudPhase(cosTheta, shape.x, shape.y, shape.z);
#endif
    return phase;
}
