// Forward+ 직접광이다(Docs/Design/Renderer 24.5절 RS1d·25.3절 RS2a). 머티리얼 픽셀 문맥과 표면 속성을
// 직접광 공용 함수(Lighting/DirectLighting.rsh — Deferred 조명 pass와 같다)의 입력으로 바꾼다. 광원
// 데이터·grid는 base pass 파라미터(MeshPassParameters forwardLight — view별 사본)다.
//
// 사용 예(base pass PS):
//   const float3 direct = ForwardDirectLighting(inputs, surface);
//   sceneColor = float4((surface.emissive + direct) * preExposure, 0.0);
#pragma once

#include "/Engine/Generated/RendererShaders/MeshPassParameters.rsh"

#define DIRECT_LIGHTING_LIGHT_DATA forwardLight_lightData
#define DIRECT_LIGHTING_LIGHT_GRID forwardLight_lightGrid
#define DIRECT_LIGHTING_SHADOW_ATLAS forwardLight_shadowAtlas
#define DIRECT_LIGHTING_SHADOW_SAMPLER forwardLight_shadowAtlasSampler
#include "/Engine/Private/Lighting/DirectLighting.rsh"
#define SKY_LIGHTING_CUBE forwardLight_skyLightCube
#define SKY_LIGHTING_CUBE_SAMPLER forwardLight_skyLightCubeSampler
#define SKY_LIGHTING_IRRADIANCE forwardLight_skyIrradiance
#include "/Engine/Private/Lighting/SkyLighting.rsh"

// 머티리얼 표면의 직접광이다. 법선은 양면 부호를 적용한 픽셀 노멀, 위치는 PDO를 옮긴 셰이딩 위치
// (MeshPassApplyPixelDepthOffset 뒤에 부른다)다.
float3 ForwardDirectLighting(MaterialInputs inputs, SurfaceAttributes surface) {
    DirectLightingSurface lit;
    lit.translatedWorldPosition = inputs.translatedWorldPosition;
    lit.normal = inputs.pixelNormal;
    lit.cameraVector = inputs.cameraVector;
    lit.svPosition = inputs.svPosition;
    lit.shading = MakeShadingParameters(surface);
    return EvaluateDirectLighting(lit);
}

// 머티리얼 표면의 sky light 기여다(30.2절 RS7a2 — UE forward base pass·투명 TLM_SurfaceForwardShading).
// Unlit 등 조명을 받지 않는 모델은 0이다.
float3 ForwardSkyLight(MaterialInputs inputs, SurfaceAttributes surface) {
    const ShadingParameters shading = MakeShadingParameters(surface);
    if (shading.shadingModel != ShadingModelDefaultLit) {
        return float3(0.0, 0.0, 0.0);
    }

    return ForwardSkyLighting(inputs.pixelNormal, inputs.cameraVector, shading.diffuseColor, shading.f0,
                              surface.baseColor, saturate(surface.roughness), saturate(surface.ambientOcclusion));
}
