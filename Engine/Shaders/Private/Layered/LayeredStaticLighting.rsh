// 다층 저장 base pass가 closure마다 더하는 구운 확산이다(Docs/Design/Renderer 30.7.6절 RS7e5c). 셰이딩 모델 머티리얼은
// BasePass/GBufferStaticLighting.rsh를 쓴다. STATIC_LIGHTING_POLICY가 "없음"이 아니고 머티리얼이 closure를 냈을 때만
// LayeredSurfaceFromClosures.rsh 뒤에 include한다. 색은 조명 pass의 하늘 확산(LayeredSlabSky.rsh)과 같다.
//
// 사용 예:
//   const LayeredSurfaceClosures surface =
//       SummarizeLayeredClosures(closures, PlaceLayeredClosures(closures, frame));
//   const LayeredStaticLightingResult lighting =
//       LayeredStaticLighting(surface, inputs.cameraVector, saturate(closures.ambientOcclusion), source);
#pragma once

#include "/Engine/Generated/RendererShaders/MeshPassParameters.rsh"
#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Common/ViewMode.rsh"
#define SKY_LIGHTING_IRRADIANCE forwardLight_skyIrradiance
#include "/Engine/Private/BasePass/BasePassStaticLighting.rsh"
#include "/Engine/Private/Layered/LayeredFuzz.rsh"
#include "/Engine/Private/Layered/LayeredIndirectDiffuse.rsh"
#include "/Engine/Private/Shading/AmbientOcclusion.rsh"
#include "/Engine/Shared/SubsurfaceProfileLayout.h"

struct LayeredStaticLightingResult {
    // 장면 색에 더할 값이다(rgb = 확산 × preExposure, a = 화면 공간 산란으로 가는 확산의 휘도 × preExposure).
    float4 sceneColor;
    // closure마다의 앞면 조도 휘도를 무게로 평균한 값이다(GBuffer C 알파에 담는다).
    float indirectIrradiance;
};

// closure 하나가 내는 확산이다. closure의 무게까지 곱했다.
struct LayeredClosureStaticLighting {
    float3 diffuse;
    // fuzz가 받은 빛이다. 산란 확산이 아니므로 산란 휘도에 넣지 않는다.
    float3 fuzz;
    bool scatters;
    float irradiance;
};

LayeredClosureStaticLighting EvaluateLayeredClosure(LayeredSlab slab, float3 normal, bool complexPixel,
                                                    float3 scatterColor, float3 cameraVector, float materialAo,
                                                    StaticLightingSample fetched) {
    // MFP로 산란하는 closure는 한 겹이어도 해독 pass가 무게를 곱한 확산색을 base color로 둔다.
    const bool usesScatterColor = complexPixel || LayeredScatterKind(slab.state) == LayeredScatterDiffusion;
    ShadingParameters shading = LayeredClosureShading(slab, normal);
#if !CLEAR_COAT_BOTTOM_NORMAL
    shading.clearCoatBottomNormal = normal;
#endif
    ApplyViewModeShadingOverride(shading);
    LayeredClosureStaticLighting result;
    result.scatters = LayeredScattersOnScreen(slab) && (viewFlags & SubsurfaceViewScattering) != 0u;
    float3 weight = slab.weight;
    if (result.scatters) {
        // 재합성 pass가 해독 pass의 base color를 곱하므로 그 색을 뺀다(조명 pass와 같은 식).
        shading.diffuseColor = LayeredScatterDiffuseColor(slab, usesScatterColor ? scatterColor : shading.baseColor);
        weight = float3(1.0, 1.0, 1.0);
    }

    const float NoV = saturate(dot(normal, cameraVector));
    const LightmapLighting incoming = StaticIncomingLighting(fetched, SkyLightingBottomNormal(shading, normal));
    float3 diffuse = incoming.diffuse * LayeredIndirectDiffuseColor(shading, slab, NoV);
    if (shading.shadingModel == ShadingModelTwoSidedFoliage) {
        diffuse += incoming.subsurface * shading.subsurfaceColor;
    }

    const float3 occlusion = AmbientOcclusionMultiBounce(slab.diffuseAlbedo, materialAo);
    result.fuzz = float3(0.0, 0.0, 0.0);
    if (HasLayeredState(slab.state, LayeredStateFuzz)) {
        const float3 onFuzz = StaticIncomingLighting(fetched, normal).diffuse;
        diffuse *= LayeredFuzzTransmission(slab.fuzzRoughness, slab.fuzzAmount, NoV);
        result.fuzz = slab.weight * occlusion * onFuzz * slab.fuzzColor *
                      (slab.fuzzAmount * LayeredFuzzAlbedo(slab.fuzzRoughness, NoV));
    }

    result.diffuse = weight * occlusion * diffuse;
    result.irradiance = Luminance(incoming.diffuse);
    return result;
}

// 해독 pass가 GBuffer base color로 두는 산란 색이다(LayeredGBufferFromPixel.rsh — 여러 겹이거나 MFP로 산란하는 화소).
// 화면 공간 산란을 거치는 closure가 없으면 쓰지 않는다.
float3 LayeredSurfaceScatterColor(PlacedLayeredClosures placed) {
    float3 color = float3(0.0, 0.0, 0.0);
    [unroll]
    for (uint index = 0u; index < MATERIAL_LAYERED_CLOSURES; ++index) {
        const LayeredSlab slab = placed.slabs[index];
        color += LayeredScattersOnScreen(slab) ? slab.weight * slab.diffuseAlbedo : float3(0.0, 0.0, 0.0);
    }

    return saturate(color);
}

// materialAo는 머티리얼 AO(0–1)다. 텍스처는 여기서 한 번만 읽으므로 분기 밖에서 부른다.
LayeredStaticLightingResult LayeredStaticLighting(LayeredSurfaceClosures surface, float3 cameraVector, float materialAo,
                                                  StaticLightingSource source) {
    const StaticLightingSample fetched = SampleStaticLighting(source);
    float3 color = float3(0.0, 0.0, 0.0);
    float scatter = 0.0;
    float irradiance = 0.0;
    float weightSum = 0.0;
    const bool complexPixel = surface.kind == LayeredKindComplex;
    const float3 scatterColor = LayeredSurfaceScatterColor(surface.placed);
#if MATERIAL_LAYERED_CLOSURES > 1
    [loop]
#else
    [unroll]
#endif
    for (uint index = 0u; index < MATERIAL_LAYERED_CLOSURES; ++index) {
        const LayeredSlab slab = surface.placed.slabs[index];
        if (any(slab.weight > 0.0)) {
            const LayeredClosureStaticLighting closure =
                EvaluateLayeredClosure(slab, surface.placed.bases.normals[LayeredBasisIndex(slab.state)],
                                       complexPixel, scatterColor, cameraVector, materialAo, fetched);
            const float weight = Luminance(slab.weight);
            color += closure.diffuse + closure.fuzz;
            scatter += closure.scatters ? Luminance(closure.diffuse) : 0.0;
            irradiance += weight * closure.irradiance;
            weightSum += weight;
        }
    }

    LayeredStaticLightingResult result;
    result.sceneColor = float4(color, scatter) * preExposure;
    result.indirectIrradiance = irradiance / max(weightSum, LayeredEpsilon);
    return result;
}
