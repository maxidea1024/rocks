// base pass의 라이트맵 확산이다(Docs/Design/Renderer 30.6.5절 RS7e1 — UE LightmapCommon.ush, BasePassPixelShader.usf
// GetPrecomputedIndirectLightingAndSkyLight·1326–1376). STATIC_LIGHTING_POLICY가 라이트맵인 base pass PS만 include한다.
// 계수 atlas와 샘플러는 그리기마다 묶는다(RendererMaterialDraw.h의 이름과 같아야 한다).
//
// 계수 atlas는 위 절반이 계수 0(색), 아래 절반이 계수 1(방향)이다. 샘플러는 trilinear·clamp다.
//
// 사용 예(PS — 정점 입력 뒤에 include한다):
//   const float3 diffuse = StaticLightingDiffuse(shading, inputs.pixelNormal, inputs.cameraVector,
//                                                saturate(surface.ambientOcclusion),
//                                                VertexInputGetInstanceIndex(varyings), VertexInputGetLightmapUv(varyings));
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Private/Scene/GpuSceneRead.rsh"
#include "/Engine/Private/Shading/AmbientOcclusion.rsh"
#include "/Engine/Private/Shading/HairShading.rsh"
#include "/Engine/Private/Shading/IndirectDiffuse.rsh"
#include "/Engine/Private/StaticLighting/LightmapDecode.rsh"

// 1이면 이 pass는 동적 확산 GI를 읽지 않으므로 구운 간접광을 늘 유지한다(30.6.5절). pass 원문이 정한다.
#ifndef STATIC_LIGHTING_IGNORES_DYNAMIC_GI
#define STATIC_LIGHTING_IGNORES_DYNAMIC_GI 0
#endif

Texture2D<float4> StaticLightingCoefficients;
SamplerState StaticLightingCoefficientsSampler;

// atlas 세로에서 계수 하나가 차지하는 비율이다(계수 둘을 위아래로 쌓는다).
static const float LightmapCoefficientHeight = 0.5;

// 라이트맵 텍스처에서 읽은 값이다. 법선과 관계없으므로 화소마다 한 번만 읽고, 법선이 여럿인 표면은 이 값을 법선마다 푼다.
struct StaticLightingSample {
    LightmapCoefficients coefficients;
    bool highQuality;
};

// 인스턴스의 라이트맵을 atlas 좌표 uv에서 읽는다. 표본은 화소 미분을 쓰므로 분기 밖에서 부른다.
StaticLightingSample SampleStaticLighting(uint instanceIndex, float2 uv) {
    const GpuSceneLightmap lightmap = LoadGpuSceneLightmap(instanceIndex);
    const float2 colorUv = uv * float2(1.0, LightmapCoefficientHeight);
    StaticLightingSample fetched;
    fetched.coefficients.color = StaticLightingCoefficients.Sample(StaticLightingCoefficientsSampler, colorUv);
    fetched.coefficients.direction = StaticLightingCoefficients.Sample(
        StaticLightingCoefficientsSampler, colorUv + float2(0.0, LightmapCoefficientHeight));
    fetched.coefficients.scale[0] = lightmap.scale[0];
    fetched.coefficients.scale[1] = lightmap.scale[1];
    fetched.coefficients.add[0] = lightmap.add[0];
    fetched.coefficients.add[1] = lightmap.add[1];
    fetched.highQuality = lightmap.highQuality;
    return fetched;
}

// worldNormal 쪽과 반대쪽이 받는 구운 조도 ÷ π다.
LightmapLighting StaticIrradiance(StaticLightingSample fetched, float3 worldNormal) {
    LightmapLighting lighting;
    if (fetched.highQuality) {
        lighting = DecodeLightmapHighQuality(fetched.coefficients, worldNormal);
    } else {
        lighting = DecodeLightmapLowQuality(fetched.coefficients, worldNormal);
    }

    return lighting;
}

// 구운 간접광의 배율이다. 동적 GI가 확산 간접광을 맡은 view에서는 0이다.
float3 StaticLightingIndirectScale() {
#if STATIC_LIGHTING_IGNORES_DYNAMIC_GI
    return indirectLightingColorScale.rgb;
#else
    return precomputedIndirectLightingColorScale.rgb;
#endif
}

// 라이트맵이 주는 확산 휘도다(preExposure 전). shading의 색은 pass가 고른 값 그대로 쓴다: 산란 view의
// SubsurfaceProfile은 확산 색 1, 보기 모드 재정의도 pass가 건다. materialAo는 표면의 AO(0–1)이고, 다중 반사 색은
// 표면의 원래 base color(surfaceBaseColor)로 정한다(UE GBuffer.BaseColor — 산란 view에서도 1로 바꾸지 않는다).
// Unlit은 0이다.
float3 StaticLightingDiffuse(ShadingParameters shading, float3 surfaceBaseColor, float3 normal, float3 cameraVector,
                             float materialAo, uint instanceIndex, float2 uv) {
    // Hair는 확산 색과 조회 방향이 따로다(UE EvaluateEnvHair).
    float3 direction = SkyLightingBottomNormal(shading, normal);
    float3 diffuseColor = SkyLightingIndirectDiffuseColor(shading, shading.diffuseColor);
    if (shading.shadingModel == ShadingModelHair) {
        diffuseColor = HairEnvDiffuseColor(shading, cameraVector, normal, direction);
    }

    const LightmapLighting lighting = StaticIrradiance(SampleStaticLighting(instanceIndex, uv), direction);
    float3 diffuse = lighting.diffuse * diffuseColor;
    // 뒷면 조도는 TwoSidedFoliage만 쓴다(UE bEvaluateBackface — Subsurface는 확산 색에 더했다).
    if (shading.shadingModel == ShadingModelTwoSidedFoliage) {
        diffuse += lighting.subsurface * shading.subsurfaceColor;
    }

    const bool lit = shading.shadingModel != ShadingModelUnlit && shading.supported;
    return lit ? diffuse * StaticLightingIndirectScale() *
                     AmbientOcclusionMultiBounce(surfaceBaseColor, materialAo)
               : float3(0.0, 0.0, 0.0);
}
