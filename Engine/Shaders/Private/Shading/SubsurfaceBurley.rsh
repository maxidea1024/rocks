// Burley 산란 입력과 중심 표본 CDF다(Docs/Design/Renderer 32.8.3절 RS9b3a — UE PostProcessSubsurfaceCommon.ush
// GetBurleyParameters(GBuffer 판)·CalculateBurleyScale·CalculateCenterSampleRadiusInMM·CalculateCenterSampleCdf,
// BurleyNormalizedSSSCommon.ush GetSearchLightDiffuseScalingFactor·GetCDF — LIGHT_PERPENDICULAR_DIFFUSE_SURFACE 1).
// CPU 짝은 Renderer/SubsurfaceTiles.h다.
//
// include하기 전에 atlas 이름을 정의한다(SubsurfaceProfileShading.rsh와 같다):
//   #define SUBSURFACE_PROFILE_ATLAS subsurfaceProfileAtlas
//   #include "/Engine/Private/Shading/SubsurfaceBurley.rsh"
#pragma once

#include "/Engine/Shared/SubsurfaceTileLayout.h"
#include "/Engine/Private/Shading/SubsurfacePerPixel.rsh"
#include "/Engine/Private/Shading/SubsurfaceProfileShading.rsh"
#include "/Engine/Private/Math/MathConstants.rsh"
#include "/Engine/Shared/SubsurfaceBurleyLayout.h"
#include "/Engine/Shared/SubsurfaceProfileLayout.h"

struct SubsurfaceBurleyParameters {
    float4 surfaceAlbedo;
    // 표본용 DMFP(mm, opacity를 곱했다)다.
    float4 diffuseMeanFreePath;
    // world unit scale(mm)이다.
    float worldUnitScale;
    float surfaceOpacity;
};

// profile 행과 GBuffer D opacity의 Burley 입력이다(UE GetBurleyParameters).
SubsurfaceBurleyParameters SubsurfaceBurleyParametersOf(uint row, float opacity) {
    SubsurfaceBurleyParameters parameters;
    parameters.surfaceAlbedo = SubsurfaceProfileTexel(SubsurfaceSurfaceAlbedoColumn, row);
    parameters.surfaceOpacity = opacity;
    parameters.diffuseMeanFreePath = SubsurfaceProfileTexel(SubsurfaceDiffuseMeanFreePathColumn, row) *
                                     ((1.0 / SubsurfaceDiffuseMeanFreePathEncode) * opacity);
    parameters.worldUnitScale = SubsurfaceProfileTexel(SubsurfaceTintScaleColumn, row).a /
                                SubsurfaceWorldUnitScaleEncode * SubsurfaceBurleyCmToMm;
    return parameters;
}

// GBuffer D 한 texel의 Burley 입력이다. 화소별 산란이면 g·b·a의 거리를, 아니면 r의 atlas 행과 a의 opacity를 쓴다.
// scatters는 산란 모델의 texel인가다(아니면 opacity 0 — 산란하지 않는다).
SubsurfaceBurleyParameters SubsurfaceBurleyTexelParameters(float4 customData, bool scatters) {
    SubsurfaceBurleyParameters parameters =
        SubsurfaceBurleyParametersOf(SubsurfaceProfileRow(customData.r), scatters ? customData.a : 0.0);
    if (SubsurfaceIsPerPixel(uint(customData.r * 255.0 + 0.5))) {
        const float opacity = scatters ? 1.0 : 0.0;
        parameters.surfaceAlbedo = SubsurfacePerPixelReferenceAlbedo;
        parameters.diffuseMeanFreePath =
            SubsurfacePerPixelDiffuseMeanFreePath(DecodeSubsurfaceScatterDistance(customData.gba)) * opacity;
        parameters.worldUnitScale = 1.0;
        parameters.surfaceOpacity = opacity;
    }

    return parameters;
}

// UE GetSearchLightDiffuseScalingFactor다.
float SubsurfaceSearchLightScalingFactor(float albedo) {
    const float value = albedo - 0.33;
    return 3.5 + 100.0 * value * value * value * value;
}

// UE GetCDF(D, X, 0)다.
float SubsurfaceBurleyCdf(float d, float x) {
    return 1.0 - 0.25 * exp(-x / d) - 0.75 * exp(-x / (3.0 * d));
}

// 중심 표본 CDF다(산란 텍스처의 viewport 크기·extent·역수, 선형 깊이 > 0, sssScaleX).
float SubsurfaceCenterSampleCdf(SubsurfaceBurleyParameters parameters, float depth, float sssScaleX,
                                float2 viewportSize, float2 extent, float2 extentInverse) {
    float2 burleyScale = parameters.worldUnitScale;
    burleyScale *= sssScaleX / depth;
    burleyScale *= SubsurfaceKernelSize / SubsurfaceBurleyCmToMm;
    burleyScale *= viewportSize.x * extentInverse.x;
    burleyScale.y *= extent.x * extentInverse.y;
    const float radius = 0.5 * (extentInverse.x / burleyScale.x + extentInverse.y / burleyScale.y);
    const float d = parameters.diffuseMeanFreePath.a / SubsurfaceSearchLightScalingFactor(parameters.surfaceAlbedo.a);
    return SubsurfaceBurleyCdf(d, radius);
}

// 효과 있는 산란인가다(UE IsEffectiveSSS — 깊이 ≤ 0이면 아니다).
bool IsEffectiveSubsurface(SubsurfaceBurleyParameters parameters, float depth, float sssScaleX, float2 viewportSize,
                           float2 extent, float2 extentInverse, float threshold) {
    if (!(depth > 0.0)) {
        return false;
    }

    return SubsurfaceCenterSampleCdf(parameters, depth, sssScaleX, viewportSize, extent, extentInverse) < threshold;
}

// ---- Burley AFIS(Docs/Design/Renderer 32.9절 RS9b4 — UE SubsurfaceBurleyNormalized.ush·BurleyNormalizedSSSCommon.ush,
// MonteCarlo.ush R2Sequence, RandomPCG.ush Rand3DPCG16). CPU 짝은 Renderer/SubsurfaceBurley.h이고 연산 순서가 같다. ----

// profile 번호(GBuffer D r 반올림 — 자르지 않은 값)의 atlas 행이다(atlas 밖이면 행 0 — SubsurfaceProfileRow와 같은 보호).
uint SubsurfaceBurleyRow(uint number) {
    uint width = 0u;
    uint height = 0u;
    SUBSURFACE_PROFILE_ATLAS.GetDimensions(width, height);
    return number < height ? number : 0u;
}

// profile 번호의 구현이 Burley인가다(UE GetSubsurfaceProfileUseBurley). 화소별 산란은 늘 Burley다.
bool SubsurfaceProfileUsesBurley(uint number) {
    const float type = SubsurfaceProfileTexel(SubsurfaceBoundaryColorBleedColumn, SubsurfaceBurleyRow(number)).a;
    return SubsurfaceIsPerPixel(number) || abs(type - float(SubsurfaceTypeBurley)) < SubsurfaceBurleyTypeTolerance;
}

// profile 번호의 경계 색이다. 화소별 산란은 흰색이다.
float3 SubsurfaceBoundaryColorBleed(uint number) {
    const float3 color = SubsurfaceProfileTexel(SubsurfaceBoundaryColorBleedColumn, SubsurfaceBurleyRow(number)).rgb;
    return SubsurfaceIsPerPixel(number) ? float3(1.0, 1.0, 1.0) : color;
}

// UE R2Sequence다(float 식 — 번호가 2^15를 넘으면 2^-8 단위로 양자화된다, UE와 같은 근사 한계).
float2 SubsurfaceBurleyR2(uint index) {
    const float2 a = float2(SubsurfaceBurleyR2StepX, SubsurfaceBurleyR2StepY);
    return frac(a * float(index));
}

// UE Rand3DPCG16(p)의 x다(LCG 뒤 Feistel MAD 여섯 단계, 위 16 bit).
uint SubsurfaceBurleyPcg16(int3 p) {
    uint3 v = uint3(p);
    v = v * SubsurfaceBurleyPcgMultiplier + SubsurfaceBurleyPcgIncrement;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    return v.x >> SubsurfaceBurleyPcgShift;
}

// 표본 반경(mm — UE RadiusRootFindByApproximation 뒤 max(·, 1e-5))이다. d = DMFP ÷ S다.
float SubsurfaceBurleyRadius(float d, float random) {
    const float root = d * (SubsurfaceBurleyRadiusSlope * random - SubsurfaceBurleyRadiusOffset) * log(1.0 - random);
    return max(root, SubsurfaceBurleyMinRadius);
}

// 표본 Pdf다(UE GetPdf → GetCDFDeriv1(d, 반경), 아래 한계 1e-5).
float SubsurfaceBurleyPdf(float radius, float d) {
    const float pdf = 0.25 / d * (exp(-radius / d) + exp(-radius / (3.0 * d)));
    return max(pdf, SubsurfaceBurleyMinPdf);
}

// UE GetSearchLightDiffuseScalingFactor3D다.
float3 SubsurfaceSearchLightScalingFactor3(float3 albedo) {
    const float3 value = albedo - 0.33;
    return 3.5 + 100.0 * value * value * value * value;
}

// UE GetDiffuseReflectProfileWithDiffuseMeanFreePath다(rR(r), 아래 한계 1e-12).
float3 SubsurfaceBurleyDiffuseProfile(float3 meanFreePath, float3 scaling, float radius) {
    const float3 d = 1.0 / scaling;
    const float3 r = radius / meanFreePath;
    const float inverse8Pi = 1.0 / (8.0 * Pi);
    const float3 negative = -r / d;
    return max((exp(negative) + exp(negative / 3.0)) / (d * meanFreePath) * inverse8Pi, SubsurfaceBurleyMinProfile);
}

// UE CalculateBurleyScale이다(산란 텍스처 viewport 폭·extent·역수).
float2 SubsurfaceBurleyScale(float worldUnitScale, float depth, float sssScaleX, float viewportSizeX, float2 extent,
                             float2 extentInverse) {
    float2 burleyScale = worldUnitScale;
    burleyScale *= sssScaleX / depth;
    burleyScale *= SubsurfaceKernelSize / SubsurfaceBurleyCmToMm;
    burleyScale *= viewportSizeX * extentInverse.x;
    burleyScale.y *= extent.x * extentInverse.y;
    return burleyScale;
}

// 표본 수다(UE GetNumOfSamplesBasedOnQuality — HalfRes는 실제 분포 분산 식, 정수로 자름 — 뒤 override).
uint SubsurfaceBurleySampleCount(float4 history, bool halfRes, uint numSamplesOverride) {
    if (numSamplesOverride > 0u) {
        return numSamplesOverride;
    }

    const float minimum = float(SubsurfaceBurleyMinSamples);
    const float maximum = float(SubsurfaceBurleyMaxSamples);
    float count = 0.0;
    if (halfRes) {
        const float estimated = history.g * (2.0 / SubsurfaceBurleyExponentialWeight - 1.0);
        count = clamp(history.b * estimated / SubsurfaceBurleyVarianceLevel - estimated, minimum, maximum);
    } else {
        count = clamp(history.b / SubsurfaceBurleyVarianceLevel, minimum, maximum);
    }

    return uint(count);
}
