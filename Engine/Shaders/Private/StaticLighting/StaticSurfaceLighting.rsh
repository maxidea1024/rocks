// base pass가 더하는 구운 확산이다(Docs/Design/Renderer 30.6.5절 RS7e1·30.6.10절 RS7e4 — UE BasePassPixelShader.usf
// GetPrecomputedIndirectLightingAndSkyLight·1326–1376). 라이트맵과 볼륨 정책이 같은 표면 식을 쓰고, 조도를 얻는 방법만
// 다르다. STATIC_LIGHTING_POLICY가 "없음"이 아닌 base pass PS만 include한다.
//
// 정책의 표본 파일은 StaticLightingSource와 네 함수를 정의한다: SampleStaticLighting(텍스처를 한 번 읽는다),
// StaticIrradiance(그 표본의 구운 간접광), StaticSkyLight(Stationary sky light), SampleStaticShadows(정적 그림자 채널
// 넷). include하는 쪽이 SKY_LIGHTING_IRRADIANCE
// (Lighting/SkyLightingSh.rsh)를 먼저 정의한다. 라이트맵 정책에서 LIGHTMAP_READS_SKY_OCCLUSION을 0으로 두면 하늘 가림
// 텍스처를 묶지 않고 가림 없이 더한다.
//
// 사용 예(PS — 정점 입력 뒤에 include한다. source는 BasePass/BasePassStaticLighting.rsh가 만든다):
//   const StaticSurfaceLighting lighting =
//       EvaluateStaticLighting(shading, surface.baseColor, inputs.pixelNormal, inputs.cameraVector,
//                              saturate(surface.ambientOcclusion), source);
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Shading/AmbientOcclusion.rsh"
#include "/Engine/Private/Shading/HairShading.rsh"
#include "/Engine/Private/Shading/IndirectDiffuse.rsh"
#include "/Engine/Shared/StaticLightingPolicy.h"
#if !defined(RENDER_PATH_FORWARD_PLUS)
#error "RENDER_PATH_FORWARD_PLUS must be defined by the pass that includes StaticSurfaceLighting.rsh"
#endif
#if STATIC_LIGHTING_POLICY == STATIC_LIGHTING_POLICY_LIGHTMAP
#include "/Engine/Private/StaticLighting/LightmapSample.rsh"
#elif STATIC_LIGHTING_POLICY == STATIC_LIGHTING_POLICY_VOLUME
#include "/Engine/Private/StaticLighting/VolumeLightmapSample.rsh"
#else
#error "StaticSurfaceLighting.rsh needs a static lighting policy"
#endif

// 1이면 정적 조명 정책의 화소는 동적 확산 GI를 읽지 않고 구운 간접광을 늘 유지한다(30.6.5절). GLES 형식 Forward+의
// 텍스처 16장 가운데 머티리얼 몫을 한 장 지킨다. GBuffer pass는 동적 GI를 조명 pass가 더하므로 여기서 유지하면 두 번이다.
#if defined(ROCKS_BACKEND_GLES) && RENDER_PATH_FORWARD_PLUS
#define STATIC_LIGHTING_IGNORES_DYNAMIC_GI 1
#else
#define STATIC_LIGHTING_IGNORES_DYNAMIC_GI 0
#endif

// 구운 간접광의 배율이다. 동적 GI가 확산 간접광을 맡은 view에서는 0이다.
float3 StaticLightingIndirectScale() {
#if STATIC_LIGHTING_IGNORES_DYNAMIC_GI
    return indirectLightingColorScale.rgb;
#else
    return precomputedIndirectLightingColorScale.rgb;
#endif
}

struct StaticSurfaceLighting {
    // 확산 휘도다(preExposure 전).
    float3 diffuse;
    // 확산 색과 AO를 곱하기 전, 앞면이 받은 조도 ÷ π다. 물 부피가 받는다(30.7.5절 RS7e5b).
    float3 frontIrradiance;
    // 확산 색과 AO를 곱하기 전, 앞면이 받은 빛의 휘도다(뒷면 몫 제외). 반사 capture와 섞는 데 쓴다(30.6.8절 RS7e3 —
    // UE OutIndirectIrradiance).
    float irradiance;
};

// direction 쪽과 반대쪽 면이 받는 조도 ÷ π다. 구운 값에만 간접광 배율을 곱하고, 그 뒤에 실행 중의 하늘빛을 더한다(UE
// GetPrecomputedIndirectLightingAndSkyLight).
LightmapLighting StaticIncomingLighting(StaticLightingSample fetched, float3 direction) {
    LightmapLighting lighting = StaticIrradiance(fetched, direction);
    const LightmapLighting sky = StaticSkyLight(fetched, direction);
    lighting.diffuse = lighting.diffuse * StaticLightingIndirectScale() + sky.diffuse;
    lighting.subsurface = lighting.subsurface * StaticLightingIndirectScale() + sky.subsurface;
    return lighting;
}

// 구운 조명이 주는 빛이다. shading의 색은 pass가 고른 값 그대로 쓴다: 산란 view의
// SubsurfaceProfile은 확산 색 1, 보기 모드 재정의도 pass가 건다. materialAo는 표면의 AO(0–1)이고, 다중 반사 색은
// 표면의 원래 base color(surfaceBaseColor)로 정한다(UE GBuffer.BaseColor — 산란 view에서도 1로 바꾸지 않는다).
// Unlit은 0이다.
StaticSurfaceLighting EvaluateStaticLighting(ShadingParameters shading, float3 surfaceBaseColor, float3 normal,
                                             float3 cameraVector, float materialAo, StaticLightingSource source) {
    // Hair는 확산 색과 조회 방향이 따로다(UE EvaluateEnvHair).
    float3 direction = SkyLightingBottomNormal(shading, normal);
    float3 diffuseColor = SkyLightingIndirectDiffuseColor(shading, shading.diffuseColor);
    if (shading.shadingModel == ShadingModelHair) {
        diffuseColor = HairEnvDiffuseColor(shading, cameraVector, normal, direction);
    }

    // 라이트맵 표본은 화소 미분을 쓰므로 분기 밖에서 읽는다.
    const LightmapLighting lighting = StaticIncomingLighting(SampleStaticLighting(source), direction);
    float3 diffuse = lighting.diffuse * diffuseColor;
    // 뒷면 조도는 TwoSidedFoliage만 쓴다(UE bEvaluateBackface — Subsurface는 확산 색에 더했다).
    if (shading.shadingModel == ShadingModelTwoSidedFoliage) {
        diffuse += lighting.subsurface * shading.subsurfaceColor;
    }

    const bool lit = shading.shadingModel != ShadingModelUnlit && shading.supported;
    StaticSurfaceLighting result;
    result.diffuse = lit ? diffuse * AmbientOcclusionMultiBounce(surfaceBaseColor, materialAo) : float3(0.0, 0.0, 0.0);
    result.frontIrradiance = lit ? lighting.diffuse : float3(0.0, 0.0, 0.0);
    result.irradiance = Luminance(result.frontIrradiance);
    return result;
}
