// GBuffer base pass가 장면 색에 더하는 라이트맵 확산이다(Docs/Design/Renderer 30.6.5절 RS7e1). 셰이딩 값은 Deferred
// 조명 pass의 해독(Deferred/DeferredLightingCommon.rsh DecodeDeferredPixel)과 같은 규칙으로 만든다: 구운 확산과
// 실시간 확산이 같은 확산 색을 쓴다. STATIC_LIGHTING_POLICY가 라이트맵일 때만 include한다.
#pragma once

#include "/Engine/Generated/RendererShaders/MeshPassParameters.rsh"
#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Common/ViewMode.rsh"
#define SKY_LIGHTING_IRRADIANCE forwardLight_skyIrradiance
#include "/Engine/Private/StaticLighting/LightmapSample.rsh"
#include "/Engine/Shared/SubsurfaceProfileLayout.h"
#if TOON_SHADING
#define TOON_PROFILE_ATLAS forwardLight_toonProfileAtlas
#include "/Engine/Private/Shading/ToonShading.rsh"
#endif

struct GBufferStaticLightingResult {
    float4 sceneColor;
    // GBuffer C 알파에 담을 간접 조도다(StaticSurfaceLighting::irradiance).
    float indirectIrradiance;
};

// sceneColor는 장면 색에 더할 값(rgb = 확산 × preExposure)이다. a는 산란 view의 SubsurfaceProfile 화소만 확산 휘도 ×
// preExposure이고(UE FLightAccumulator 산란 휘도 — 조명 pass와 같은 규칙, 32.6.13절), 나머지는 0이다.
GBufferStaticLightingResult GBufferStaticLighting(MaterialInputs inputs, SurfaceAttributes surface,
                                                  uint instanceIndex, float2 uv) {
    ShadingParameters shading = MakeShadingParameters(surface);
    const bool scattering =
        ShadingModelUsesSubsurfaceProfile(surface.shadingModel) && (viewFlags & SubsurfaceViewScattering) != 0u;
    if (scattering) {
        // 재합성 pass가 base color를 되돌리므로 여기서는 1이다.
        shading.baseColor = float3(1.0, 1.0, 1.0);
        shading.diffuseColor = float3(1.0, 1.0, 1.0) * (1.0 - shading.metallic);
    }

    ApplyViewModeShadingOverride(shading);
#if TOON_SHADING
    ApplyToonSurface(shading, surface);
#endif
#if !CLEAR_COAT_BOTTOM_NORMAL
    shading.clearCoatBottomNormal = inputs.pixelNormal;
#endif
    const StaticSurfaceLighting lighting =
        EvaluateStaticLighting(shading, surface.baseColor, inputs.pixelNormal, inputs.cameraVector,
                              saturate(surface.ambientOcclusion), instanceIndex, uv);
    const float scatter = scattering ? Luminance(lighting.diffuse) : 0.0;
    GBufferStaticLightingResult result;
    result.sceneColor = float4(lighting.diffuse, scatter) * preExposure;
    result.indirectIrradiance = lighting.irradiance;
    return result;
}
