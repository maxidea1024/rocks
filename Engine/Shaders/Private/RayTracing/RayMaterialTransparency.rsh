// 반투명 머티리얼이 광선에 하는 일이다(Docs/Design/RayScene 10.13.2절의 표, UE PathTracingMaterialHitShader.usf). 래스터의
// 반투명 pass(BasePass/TranslucentPass.rsf)와 같은 합성을 따른다.
//
// include하기 전에 RayTracing/RayMaterialCommon.rsh와 Shading/SurfaceShading.rsh를 include해야 한다. 여러 겹 머티리얼은
// Layered/LayeredClosurePlacement.rsh도 include하고 LayeredRayMaterialTransparency를 쓴다.
//
// 사용 예:
//   const RayMaterialTransparency look = EvaluateRayMaterialTransparency(inputs, attributes, shading.f0);
//   surface.emissive *= look.emission;      // 뒤의 빛에는 look.transparency를 곱한다
#pragma once

#include "/Engine/Private/Shading/MicrofacetTerms.rsh"
#include "/Engine/Private/Shading/ThinTranslucentTransmittance.rsh"

#define RAY_MATERIAL_TRANSLUCENT (!MATERIAL_BLEND_OPAQUE && !MATERIAL_BLEND_MASKED)

struct RayMaterialTransparency {
    // BRDF와 자체발광에 곱하는 비율이다.
    float coverage;
    float emission;
    // 뒤의 빛에 곱하는 색이다.
    float3 transparency;
};

RayMaterialTransparency OpaqueRayMaterial() {
    RayMaterialTransparency result;
    result.coverage = 1.0;
    result.emission = 1.0;
    result.transparency = float3(0.0, 0.0, 0.0);
    return result;
}

#if RAY_MATERIAL_TRANSLUCENT
#if defined(MATERIAL_LAYERED_CLOSURES)
// closure의 무게가 이미 coverage를 담고 있다. root는 표면 전체의 것이다.
RayMaterialTransparency LayeredRayMaterialTransparency(MaterialInputs inputs, LayeredNode root) {
    RayMaterialTransparency result = OpaqueRayMaterial();
#if MATERIAL_BLEND_ADDITIVE
    result.transparency = float3(1.0, 1.0, 1.0);
#elif MATERIAL_BLEND_ALPHA_COMPOSITE
    result.transparency = (1.0 - saturate(EvaluateMaterialOpacity(inputs))).xxx;
#else
    result.transparency = lerp(float3(1.0, 1.0, 1.0), saturate(root.throughput), saturate(root.coverage));
#if MATERIAL_BLEND_MODULATE
    result.coverage = 0.0;
    result.emission = 0.0;
#endif
#endif
    return result;
}
#endif

// 표면 하나인 머티리얼이다. f0은 얇은 유리만 읽는다.
RayMaterialTransparency EvaluateRayMaterialTransparency(MaterialInputs inputs, SurfaceAttributes attributes,
                                                        float3 f0) {
    const float opacity = saturate(EvaluateMaterialOpacity(inputs));
    RayMaterialTransparency result;
    result.coverage = opacity;
    result.emission = opacity;
    result.transparency = (1.0 - opacity).xxx;
#if defined(MATERIAL_HAS_TRANSMITTANCE)
    result.transparency = lerp(float3(1.0, 1.0, 1.0), saturate(EvaluateMaterialTransmittance(inputs)), opacity);
#endif
#if MATERIAL_BLEND_ADDITIVE
    result.transparency = float3(1.0, 1.0, 1.0);
#elif MATERIAL_BLEND_ALPHA_COMPOSITE
    result.coverage = 1.0;
    result.emission = 1.0;
    result.transparency = (1.0 - opacity).xxx;
#elif MATERIAL_BLEND_MODULATE
#if !defined(MATERIAL_HAS_TRANSMITTANCE)
    result.transparency = max(attributes.emissive, 0.0);
#endif
    result.coverage = 0.0;
    result.emission = 0.0;
#else
    if (attributes.shadingModel == ShadingModelThinTranslucent) {
        float3 color;
        float surfaceCoverage;
        EvaluateMaterialThinTranslucent(inputs, color, surfaceCoverage);
        surfaceCoverage = saturate(surfaceCoverage);
        const float NoV = saturate(abs(dot(inputs.pixelNormal, inputs.cameraVector)) + 1.0e-5);
        const float3 behind =
            ThinTranslucentTransmittance(saturate(color), NoV, FresnelSchlick(f0, 1.0, NoV), opacity);
        result.coverage = opacity * surfaceCoverage;
        result.emission = result.coverage;
        result.transparency = lerp(float3(1.0, 1.0, 1.0), behind, surfaceCoverage);
    }
#endif
    return result;
}
#endif
