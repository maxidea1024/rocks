// slab closure의 간접광 반응이다(Docs/Design/LayeredSurface 8.7절 — UE SubstrateEvaluation.ush
// SubstrateEvaluateForEnvLight). Lighting/ScreenIndirectDiffuse.rsh와 Layered/LayeredSlabShading.rsh 뒤에 넣는다. clear coat의
// 두 층은 GBuffer 모델의 식(DeferredSkyLighting)을 쓴다.
#pragma once

#include "/Engine/Private/Layered/LayeredIndirectDiffuse.rsh"
#include "/Engine/Private/Layered/LayeredSlabIndirect.rsh"

struct LayeredSkyInput {
    float3 normal;
    float3 cameraVector;
    float3 position;
    float4 svPosition;
    float viewDepth;
    float gbufferAo;
    float screenAo;
    // 화면 반사다. reflectsEveryClosure가 거짓이면 맨 위 closure만 받는다.
    float4 ssr;
    bool reflectsEveryClosure;
    // 묶은 화면 probe의 거친 반사를 구한 거칠기다. closure마다 구하지 않은 view는 GBuffer에 담긴 맨 위의 것이다.
    float screenRoughness;
};

// closure가 묶은 화면 반사를 받는가다.
bool LayeredReceivesScreenReflection(LayeredSkyInput sky, LayeredSlab slab) {
    return sky.reflectsEveryClosure || HasLayeredState(slab.state, LayeredStateTopLayer);
}

// 화면 probe로 구한 거친 반사에서 이 lobe의 몫이다. 한 거칠기로 구한 것이라, 그보다 거친 lobe는 확산 간접광 쪽으로 옮긴다
// (Docs/Design/Renderer 37.5o절 RDD126).
float3 LayeredRoughReflection(LayeredSkyInput sky, float roughness) {
    const float widest = 0.8;
    const float share = saturate((roughness - sky.screenRoughness) / max(widest - sky.screenRoughness, 1.0e-3));
    return lerp(ScreenIndirectRoughReflection(sky.svPosition), ScreenIndirectDiffuseRadiance(sky.svPosition), share);
}

// GGX lobe와 흐린 광택의 반사 합성이다. indirectIrradiance는 실행 중 하늘빛까지 더한 간접 조도다. 두 lobe를 한 반복으로 평가한다(FXC는 호출 자리마다 합성을 펼친다).
float3 LayeredSkySpecular(ShadingParameters shading, LayeredSkyInput sky, float NoV, bool skyPresent,
                           float indirectIrradiance) {
    const LayeredSlab slab = shading.slab;
    const float3 f90 = LayeredSlabF90(slab);
    const float ao = sky.gbufferAo * sky.screenAo;
    const float hazeWeight = LayeredHazeShare(slab);
    const float ssrWeight = LayeredReceivesScreenReflection(sky, slab) ? 1.0 - hazeWeight : 0.0;
    const bool fromScreen = ScreenIndirectFromRadia();
    float3 specular = float3(0.0, 0.0, 0.0);
    [loop]
    for (uint lobe = 0u; lobe < (hazeWeight > 0.0 ? 2u : 1u); ++lobe) {
        const bool haze = lobe == 1u;
        const float roughness = haze ? max(slab.hazeRoughness, MinimumGgxRoughness) : shading.roughness;
        float3 lobeNormal = sky.normal;
        if (!haze && HasLayeredState(slab.state, LayeredStateAnisotropy)) {
            lobeNormal =
                LayeredAnisotropicNormal(sky.normal, shading.tangent, sky.cameraVector, roughness, slab.anisotropy);
        }

        const float3 mirror = 2.0 * dot(sky.cameraVector, lobeNormal) * lobeNormal - sky.cameraVector;
        const float3 reflection = SkyLightingOffSpecularPeak(lobeNormal, mirror, roughness);
        float occlusion = SkyLightingSpecularOcclusion(NoV, roughness * roughness, ao);
        const float4 screen = haze ? float4(0.0, 0.0, 0.0, 0.0) : sky.ssr * ssrWeight;
        float3 environment = float3(0.0, 0.0, 0.0);
        if (fromScreen) {
            occlusion *= ScreenIndirectSpecularVisibility(reflection, roughness, sky.svPosition);
            environment = LayeredRoughReflection(sky, roughness) * ((1.0 - screen.a) * occlusion);
        } else {
            float3 skyReflection = float3(0.0, 0.0, 0.0);
            if (skyPresent) {
                skyReflection = SkyLightingReflection(reflection, roughness);
            }

            environment = ReflectionCaptureComposite(sky.position, reflection, roughness, (1.0 - screen.a) * occlusion,
                                                     indirectIrradiance, skyReflection, sky.svPosition,
                                                     sky.viewDepth);
        }

        const float3 radiance = screen.rgb / preExposure + environment;
        const float2 ab = PreintegratedGfLookup(NoV, roughness);
        specular += radiance * (shading.f0 * ab.x + f90 * ab.y) * (haze ? hazeWeight : 1.0 - hazeWeight) *
                    LayeredSpecularProfileEnvironment(slab, NoV, roughness);
    }

    return specular * LayeredGlintMean(slab);
}

// closure 하나의 sky light·반사 capture 기여다(closure 무게를 곱하기 전).
LightingSplit LayeredSkyLighting(ShadingParameters shading, LayeredSkyInput sky) {
    const LayeredSlab slab = shading.slab;
    const float NoV = saturate(dot(sky.normal, sky.cameraVector));
    const bool skyPresent = SkyLightingPresent();
    const bool skyDiffusePresent = SkyLightingSurfaceDiffusePresent(shading.hasBakedSkyDiffuse);
    const float skyVisibility = min(sky.gbufferAo, sky.screenAo);
    LightingSplit result = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
    if (shading.shadingModel == ShadingModelClearCoat) {
        const float4 ssr = LayeredReceivesScreenReflection(sky, slab) ? sky.ssr : float4(0.0, 0.0, 0.0, 0.0);
        result = DeferredSkyLightingSurface(shading, sky.normal, sky.cameraVector, shading.roughness, sky.gbufferAo,
                                            sky.screenAo, sky.position, sky.svPosition, sky.viewDepth, ssr);
        result.specular *= LayeredSpecularProfileClearCoat(slab, NoV);
    } else {
        float indirectIrradiance = shading.indirectIrradiance;
        if (skyDiffusePresent) {
            const float3 skyIrradiance = SkyLightingShDiffuse(sky.normal) * skyLightColor.rgb;
            const float3 front = skyIrradiance * LayeredIndirectDiffuseColor(shading, slab, NoV);
            result.diffuse = skyVisibility * (front + SkyLightingBackfaceDiffuse(shading, sky.normal));
            indirectIrradiance += Luminance(skyIrradiance);
        }

        result.specular = LayeredSkySpecular(shading, sky, NoV, skyPresent, indirectIrradiance);
    }

    if (HasLayeredState(slab.state, LayeredStateFuzz)) {
        const float below = LayeredFuzzTransmission(slab.fuzzRoughness, slab.fuzzAmount, NoV);
        result.diffuse *= below;
        result.specular *= below;
        // fuzz의 환경광은 방향성이 약해 확산 SH로 받는다. 산란 확산광이 아니므로 반사 몫에 더한다.
        if (skyDiffusePresent) {
            result.specular += skyVisibility * SkyLightingShDiffuse(sky.normal) * skyLightColor.rgb * slab.fuzzColor *
                               (slab.fuzzAmount * LayeredFuzzAlbedo(slab.fuzzRoughness, NoV));
        }
    }

    return result;
}
