// 빛을 지나게 하는 머티리얼이 광선에 하는 일이다(Docs/Design/RayScene 10.13.2절의 표와 10.14.1절, UE
// PathTracingMaterialHitShader.usf). 굴절하지 않는 반투명은 래스터의 반투명 pass(BasePass/TranslucentPass.rsf)와 같은 합성을
// 따른다.
//
// include하기 전에 RayTracing/RayMaterialCommon.rsh와 Shading/SurfaceShading.rsh를 include해야 한다. 여러 겹 머티리얼은
// Layered/LayeredClosurePlacement.rsh도 include하고, 고른 closure 하나로 LayeredRayMaterialTransparency를 쓴다(12.4절).
//
// 사용 예:
//   const RayMaterialTransparency look = EvaluateRayMaterialTransparency(inputs, attributes);
//   surface.emissive *= look.emission;
//   StoreRaySurfaceTransparency(output, firstByte, slot, look.behind);
#pragma once

#include "/Engine/Private/Distortion/DistortionCommon.rsh"
#include "/Engine/Private/RayTracing/RaySurfaceTransparency.rsh"

#define RAY_MATERIAL_TRANSLUCENT (!MATERIAL_BLEND_OPAQUE && !MATERIAL_BLEND_MASKED)

// 볼륨 조명을 받는 반투명이다(13.11절): 불투명한 표면처럼 비추는 방식(SurfacePerPixelLighting)만 빼고 모두다. 모델을 보지 않고
// 확산만 하며, 유리가 되지 않는다. 번역이 조명을 받는 반투명에만 TRANSLUCENCY_LIGHTING_MODE를 정의한다.
#define RAY_MATERIAL_VOLUME_LIT 0
#if RAY_MATERIAL_TRANSLUCENT && defined(TRANSLUCENCY_LIGHTING_MODE)
#if TRANSLUCENCY_LIGHTING_MODE <= 4
#undef RAY_MATERIAL_VOLUME_LIT
#define RAY_MATERIAL_VOLUME_LIT 1
#endif
#endif

// 위상 g의 한계다. 1이면 산란한 방향이 하나뿐이다.
static const float RayWaterPhaseLimit = 0.99;
// AbsorptionMedium의 투과색을 재는 두께(cm)다.
static const float RayAbsorptionDepth = 100.0;
// 이보다 짧은 평균 자유 경로(cm)는 여기서 멈춘다.
static const float RayMinimumMeanFreePath = 1.0e-4;

struct RayMaterialTransparency {
    RaySurfaceTransparency behind;
    // 자체발광에 곱하는 비율이다.
    float emission;
};

RayMaterialTransparency OpaqueRayMaterial() {
    RayMaterialTransparency result;
    result.behind = OpaqueRaySurface();
    result.emission = 1.0;
    return result;
}

#if RAY_MATERIAL_TRANSLUCENT
#if defined(MATERIAL_LAYERED_CLOSURES)
// slab의 굴절률이다. 굴절률로 꺾이는 방식이 아니면 0이다.
float LayeredRayMaterialIor(MaterialInputs inputs, LayeredSlab slab) {
    float ior = 0.0;
#if defined(MATERIAL_REFRACTION_DEPTH_BIAS)
#if MATERIAL_REFRACTION_INDEX_OF_REFRACTION
    ior = max(EvaluateMaterialRefractionInput(inputs).x, 0.0);
#elif MATERIAL_REFRACTION_INDEX_OF_REFRACTION_FROM_F0
    SurfaceAttributes metal = DefaultSurfaceAttributes();
    metal.baseColor = slab.f0;
    metal.metallic = 1.0;
    ior = DistortionIorFromF0(metal);
#endif
#endif
    return ior;
}

// closure의 무게가 이미 coverage를 담고 있다. root는 표면 전체의 것이고 slab은 광선이 고른 closure다. 굴절률로 꺾이고 평균
// 자유 경로가 있는 slab은 속이 찬 유리다. 경로가 1 cm보다 짧은 만큼 유리가 아니라 보통 표면으로 되비춘다.
RayMaterialTransparency LayeredRayMaterialTransparency(MaterialInputs inputs, LayeredNode root, LayeredSlab slab) {
    RayMaterialTransparency result = OpaqueRayMaterial();
#if MATERIAL_BLEND_ADDITIVE
    result.behind.color = float3(1.0, 1.0, 1.0);
#elif MATERIAL_BLEND_ALPHA_COMPOSITE
    result.behind.color = (1.0 - saturate(EvaluateMaterialOpacity(inputs))).xxx;
#else
    result.behind.color = lerp(float3(1.0, 1.0, 1.0), saturate(root.throughput), saturate(root.coverage));
#if MATERIAL_BLEND_MODULATE
    result.behind.coverage = 0.0;
    result.emission = 0.0;
#elif !RAY_MATERIAL_VOLUME_LIT
    const float ior = LayeredRayMaterialIor(inputs, slab);
    const float longest = max(slab.meanFreePath.x, max(slab.meanFreePath.y, slab.meanFreePath.z));
    if (ior > 0.0 && longest > 0.0) {
        result.behind.kind = RaySurfaceKindSolid;
        result.behind.color = 1.0 / max(slab.meanFreePath, RayMinimumMeanFreePath);
        result.behind.coverage = 1.0 - saturate(longest);
        result.behind.ior = ior;
        result.behind.detail = 1.0 - saturate(root.coverage);
    }
#endif
#endif
    return result;
}
#endif

// 굴절률이다. 굴절률로 꺾이는 방식이 아니면 0이다.
float RayMaterialIor(MaterialInputs inputs, SurfaceAttributes attributes) {
    float ior = 0.0;
#if defined(MATERIAL_REFRACTION_DEPTH_BIAS)
#if MATERIAL_REFRACTION_INDEX_OF_REFRACTION
    ior = max(EvaluateMaterialRefractionInput(inputs).x, 0.0);
#elif MATERIAL_REFRACTION_INDEX_OF_REFRACTION_FROM_F0
    ior = DistortionIorFromF0(attributes);
#endif
#endif
    return ior;
}

// AbsorptionMedium 출력의 소멸 계수(1/cm)다. 출력이 없으면 맑은 유리다.
float3 RayMaterialExtinction(MaterialInputs inputs) {
    float3 extinction = float3(0.0, 0.0, 0.0);
#if defined(MATERIAL_HAS_CUSTOM_OUTPUT_ABSORPTIONMEDIUMMATERIALOUTPUT0)
    const float3 color = EvaluateMaterialCustomOutput_AbsorptionMediumMaterialOutput0(inputs).xyz;
    extinction = -log(clamp(color, 1.0e-8, 1.0)) / RayAbsorptionDepth;
#endif
    return extinction;
}

// 표면 하나인 머티리얼이다.
RayMaterialTransparency EvaluateRayMaterialTransparency(MaterialInputs inputs, SurfaceAttributes attributes) {
    const float opacity = saturate(EvaluateMaterialOpacity(inputs));
    RayMaterialTransparency result = OpaqueRayMaterial();
    result.behind.coverage = opacity;
    result.behind.color = (1.0 - opacity).xxx;
    result.emission = opacity;
#if defined(MATERIAL_HAS_TRANSMITTANCE)
    result.behind.color = lerp(float3(1.0, 1.0, 1.0), saturate(EvaluateMaterialTransmittance(inputs)), opacity);
#endif
#if MATERIAL_BLEND_ADDITIVE
    result.behind.color = float3(1.0, 1.0, 1.0);
#elif MATERIAL_BLEND_ALPHA_COMPOSITE
    result.behind.coverage = 1.0;
    result.behind.color = (1.0 - opacity).xxx;
    result.emission = 1.0;
#elif MATERIAL_BLEND_MODULATE
#if !defined(MATERIAL_HAS_TRANSMITTANCE)
    result.behind.color = max(attributes.emissive, 0.0);
#endif
    result.behind.coverage = 0.0;
    result.emission = 0.0;
#elif MATERIAL_BLEND_ALPHA_HOLDOUT
    // 가리기만 하고 빛을 내지 않는다(13.12절).
    result.emission = 0.0;
#elif !RAY_MATERIAL_VOLUME_LIT
    const float ior = RayMaterialIor(inputs, attributes);
    if (attributes.shadingModel == ShadingModelThinTranslucent) {
        float3 color;
        float surfaceCoverage;
        EvaluateMaterialThinTranslucent(inputs, color, surfaceCoverage);
        result.behind.kind = RaySurfaceKindThin;
        result.behind.color = saturate(color);
        result.behind.ior = ior;
        result.behind.detail = saturate(surfaceCoverage);
        result.emission = opacity * result.behind.detail;
    }
#if MATERIAL_BLEND_TRANSLUCENT
    if (attributes.shadingModel == ShadingModelDefaultLit && ior > 0.0) {
        result.behind.kind = RaySurfaceKindSolid;
        result.behind.color = RayMaterialExtinction(inputs);
        result.behind.ior = ior;
    }
#endif
#endif
    return result;
}
#else
// 불투명한 블렌드에서 빛을 지나게 하는 것은 물뿐이다.
RayMaterialTransparency EvaluateRayMaterialTransparency(MaterialInputs inputs, SurfaceAttributes attributes) {
    RayMaterialTransparency result = OpaqueRayMaterial();
    if (attributes.shadingModel == ShadingModelSingleLayerWater) {
        float3 scattering;
        float3 absorption;
        float phaseG;
        float3 colorScale;
        EvaluateMaterialSingleLayerWater(inputs, scattering, absorption, phaseG, colorScale);
        scattering = max(scattering, 0.0);
        const float3 extinction = scattering + max(absorption, 0.0);
        result.behind.kind = RaySurfaceKindWater;
        result.behind.color = extinction;
        result.behind.coverage = 0.0;
        result.behind.albedo = scattering / max(extinction, 1.0e-20);
        // 물의 표면은 금속이 아니다.
        const float root = sqrt(clamp(0.08 * attributes.specular, 0.0, 0.99));
        result.behind.ior = 2.0 / (1.0 - root) - 1.0;
        result.behind.detail = clamp(phaseG, -RayWaterPhaseLimit, RayWaterPhaseLimit);
    }

    return result;
}
#endif
