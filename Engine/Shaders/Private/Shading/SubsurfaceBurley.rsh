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
#include "/Engine/Private/Shading/SubsurfaceProfileShading.rsh"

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
