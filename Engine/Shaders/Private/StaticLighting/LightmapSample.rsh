// base pass의 라이트맵 확산이다(Docs/Design/Renderer 30.6.5절 RS7e1 — UE LightmapCommon.ush, BasePassPixelShader.usf
// GetPrecomputedIndirectLightingAndSkyLight·1326–1376). STATIC_LIGHTING_POLICY가 라이트맵인 base pass PS만 include한다.
// 계수 atlas와 샘플러는 그리기마다 묶는다(RendererMaterialDraw.h의 이름과 같아야 한다).
//
// 계수 atlas는 위 절반이 계수 0(색), 아래 절반이 계수 1(방향)이다. 샘플러는 trilinear·clamp다.
//
// HQ 라이트맵의 Stationary sky light는 여기서 확산을 더한다(30.6.9절 RS7e2d). include하는 쪽이
// SKY_LIGHTING_IRRADIANCE(Lighting/SkyLightingSh.rsh)를 먼저 정의한다. LIGHTMAP_READS_SKY_OCCLUSION을 0으로 두면 하늘
// 가림 텍스처를 묶지 않고 가림 없이 더한다.
//
// 사용 예(PS — 정점 입력 뒤에 include한다):
//   const StaticSurfaceLighting lighting =
//       EvaluateStaticLighting(shading, surface.baseColor, inputs.pixelNormal, inputs.cameraVector,
//                              saturate(surface.ambientOcclusion), VertexInputGetInstanceIndex(varyings),
//                              VertexInputGetLightmapUv(varyings));
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Lighting/SkyLightingCube.rsh"
#include "/Engine/Private/Lighting/SkyLightingSh.rsh"
#include "/Engine/Private/Scene/GpuSceneRead.rsh"
#include "/Engine/Private/Shading/AmbientOcclusion.rsh"
#include "/Engine/Private/Shading/HairShading.rsh"
#include "/Engine/Private/Shading/IndirectDiffuse.rsh"
#include "/Engine/Private/StaticLighting/LightmapDecode.rsh"

#ifndef LIGHTMAP_READS_SKY_OCCLUSION
#define LIGHTMAP_READS_SKY_OCCLUSION 1
#endif

Texture2D<float4> StaticLightingCoefficients;
SamplerState StaticLightingCoefficientsSampler;
// 정적 그림자 거리다(채널 넷). atlas에 없으면 계수 텍스처가 묶인다(인스턴스의 채널 bit가 0이라 값을 버린다).
Texture2D<float4> StaticLightingShadow;
SamplerState StaticLightingShadowSampler;
#if LIGHTMAP_READS_SKY_OCCLUSION
// 하늘 가림이다(rgb bent normal, a 가림의 제곱근). atlas에 없으면 계수 텍스처가 묶인다(라이트맵 행의 bit로 버린다).
Texture2D<float4> StaticLightingSkyOcclusion;
SamplerState StaticLightingSkyOcclusionSampler;
#endif

// atlas 세로에서 계수 하나가 차지하는 비율이다(계수 둘을 위아래로 쌓는다).
static const float LightmapCoefficientHeight = 0.5;

// 인스턴스의 라이트맵을 atlas 좌표 uv에서 읽어 worldNormal 쪽과 반대쪽의 조도 ÷ π로 푼다.
LightmapLighting SampleLightmap(uint instanceIndex, float2 uv, float3 worldNormal) {
    const GpuSceneLightmap lightmap = LoadGpuSceneLightmap(instanceIndex);
    const float2 colorUv = uv * float2(1.0, LightmapCoefficientHeight);
    LightmapCoefficients coefficients;
    coefficients.color = StaticLightingCoefficients.Sample(StaticLightingCoefficientsSampler, colorUv);
    coefficients.direction = StaticLightingCoefficients.Sample(StaticLightingCoefficientsSampler,
                                                               colorUv + float2(0.0, LightmapCoefficientHeight));
    coefficients.scale[0] = lightmap.scale[0];
    coefficients.scale[1] = lightmap.scale[1];
    coefficients.add[0] = lightmap.add[0];
    coefficients.add[1] = lightmap.add[1];
    LightmapLighting lighting;
    if (lightmap.highQuality) {
        lighting = DecodeLightmapHighQuality(coefficients, worldNormal);
    } else {
        lighting = DecodeLightmapLowQuality(coefficients, worldNormal);
    }

    return lighting;
}

// 인스턴스의 정적 그림자 채널 넷이다(1 = 빛, UE GetPrecomputedShadowMasks). 라이트맵만 있고 채널이 없으면 0이다: 굽기가
// 그 광원에 완전히 가려졌다고 본 표면이다.
float4 SampleStaticShadows(uint instanceIndex, float2 uv) {
    const GpuSceneLightmap lightmap = LoadGpuSceneLightmap(instanceIndex);
    return DecodeStaticShadowChannels(StaticLightingShadow.Sample(StaticLightingShadowSampler, uv),
                                      lightmap.invUniformPenumbraSize, lightmap.shadowChannelBits);
}

// 라이트맵 화소가 받는 Stationary sky light의 조도 ÷ π다(UE BasePassPixelShader.usf GetSkyLighting). 가림이 적으면
// 표면 법선으로, 많으면 bent normal로 조회하고 그만큼 lambert 항을 곱한다. 뒷면은 가림만 곱한다.
LightmapLighting SampleOccludedSkyLight(uint instanceIndex, float2 uv, float3 worldNormal) {
    float3 lookup = worldNormal;
    float visibility = 1.0;
    float geometryTerm = 1.0;
#if LIGHTMAP_READS_SKY_OCCLUSION
    // 표본은 화소 미분을 쓰므로 분기 밖에서 읽는다.
    const float4 occlusion =
        DecodeSkyOcclusionTexel(StaticLightingSkyOcclusion.Sample(StaticLightingSkyOcclusionSampler, uv));
    if (SkyLightingAppliesOcclusion() && LoadGpuSceneLightmap(instanceIndex).hasSkyOcclusion) {
        // 양자화와 압축으로 길이가 1이 아니다. 길이 0은 표면 법선 쪽 값이 되도록 나눗셈만 막는다.
        const float3 bentNormal = occlusion.xyz / max(length(occlusion.xyz), 0.0001);
        visibility = occlusion.w;
        const float normalWeight = 1.0 - (1.0 - visibility) * (1.0 - visibility);
        lookup = lerp(bentNormal, worldNormal, normalWeight);
        geometryTerm = lerp(saturate(dot(bentNormal, worldNormal)), 1.0, normalWeight);
    }
#endif

    LightmapLighting lighting;
    lighting.diffuse = float3(0.0, 0.0, 0.0);
    lighting.subsurface = float3(0.0, 0.0, 0.0);
    if (SkyLightingOccludedInLightmap()) {
        lighting.diffuse = SkyLightingShDiffuse(lookup) * skyLightColor.rgb * (visibility * geometryTerm);
        lighting.subsurface = SkyLightingShDiffuse(-worldNormal) * skyLightColor.rgb * visibility;
    }

    return lighting;
}

struct StaticSurfaceLighting {
    // 확산 휘도다(preExposure 전).
    float3 diffuse;
    // 확산 색과 AO를 곱하기 전, 앞면이 받은 빛의 휘도다(뒷면 몫 제외). 반사 capture와 섞는 데 쓴다(30.6.8절 RS7e3 —
    // UE OutIndirectIrradiance).
    float irradiance;
};

// 라이트맵이 주는 빛이다. 라이트맵 값에만 간접광 배율을 곱하고, 그 뒤에 sky 확산을 더한다(UE
// GetPrecomputedIndirectLightingAndSkyLight). shading의 색은 pass가 고른 값 그대로 쓴다: 산란 view의
// SubsurfaceProfile은 확산 색 1, 보기 모드 재정의도 pass가 건다. materialAo는 표면의 AO(0–1)이고, 다중 반사 색은
// 표면의 원래 base color(surfaceBaseColor)로 정한다(UE GBuffer.BaseColor — 산란 view에서도 1로 바꾸지 않는다).
// Unlit은 0이다.
StaticSurfaceLighting EvaluateStaticLighting(ShadingParameters shading, float3 surfaceBaseColor, float3 normal,
                                             float3 cameraVector, float materialAo, uint instanceIndex,
                                             float2 uv) {
    // Hair는 확산 색과 조회 방향이 따로다(UE EvaluateEnvHair).
    float3 direction = SkyLightingBottomNormal(shading, normal);
    float3 diffuseColor = SkyLightingIndirectDiffuseColor(shading, shading.diffuseColor);
    if (shading.shadingModel == ShadingModelHair) {
        diffuseColor = HairEnvDiffuseColor(shading, cameraVector, normal, direction);
    }

    // 표본은 화소 미분을 쓰므로 분기 밖에서 읽는다.
    LightmapLighting lighting = SampleLightmap(instanceIndex, uv, direction);
    const LightmapLighting sky = SampleOccludedSkyLight(instanceIndex, uv, direction);
    lighting.diffuse = lighting.diffuse * precomputedIndirectLightingColorScale.rgb + sky.diffuse;
    lighting.subsurface = lighting.subsurface * precomputedIndirectLightingColorScale.rgb + sky.subsurface;
    float3 diffuse = lighting.diffuse * diffuseColor;
    // 뒷면 조도는 TwoSidedFoliage만 쓴다(UE bEvaluateBackface — Subsurface는 확산 색에 더했다).
    if (shading.shadingModel == ShadingModelTwoSidedFoliage) {
        diffuse += lighting.subsurface * shading.subsurfaceColor;
    }

    const bool lit = shading.shadingModel != ShadingModelUnlit && shading.supported;
    StaticSurfaceLighting result;
    result.diffuse = lit ? diffuse * AmbientOcclusionMultiBounce(surfaceBaseColor, materialAo) : float3(0.0, 0.0, 0.0);
    result.irradiance = lit ? Luminance(lighting.diffuse) : 0.0;
    return result;
}
