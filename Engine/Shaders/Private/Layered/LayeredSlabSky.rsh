// slab closure의 간접광 반응이다(Docs/Design/LayeredSurface 8.7절 — UE SubstrateEvaluation.ush
// SubstrateEvaluateForEnvLight). Lighting/ScreenIndirectDiffuse.rsh와 Layered/LayeredSlabShading.rsh 뒤에 넣는다. clear coat의
// 두 층은 GBuffer 모델의 식(DeferredSkyLighting)을 쓴다.
#pragma once

#include "/Engine/Private/Layered/LayeredFuzz.rsh"
#include "/Engine/Private/Layered/LayeredOperators.rsh"
#include "/Engine/Private/Layered/LayeredVolumeAlbedo.rsh"

// 흐린 광택이 다 켜지는 무게다. 그 아래에서는 화면 반사를 서서히 줄인다.
static const float LayeredHazeFadeWeight = 0.1;
// 이방성 반사가 법선을 다 꺾는 거칠기의 역수다.
static const float LayeredAnisotropicStretchRate = 5.0;

struct LayeredSkyInput {
    float3 normal;
    float3 cameraVector;
    float3 position;
    float4 svPosition;
    float viewDepth;
    float gbufferAo;
    float screenAo;
    // 화면 반사다(맨 위 closure만 받는다).
    float4 ssr;
    // GBuffer에 담긴 맨 위의 거칠기다. 화면 probe의 거친 반사는 이 거칠기로 구한 것이다.
    float screenRoughness;
};

// 이방성 lobe가 늘어나는 방향으로 법선을 꺾는다. 반사 방향만 이 법선을 쓴다(UE ModifyGGXAnisotropicNormalRoughness).
float3 LayeredAnisotropicNormal(float3 N, float3 tangent, float3 V, float roughness, float anisotropy) {
    const float3 bitangent = normalize(cross(N, tangent));
    const float3 axis = anisotropy >= 0.0 ? bitangent : tangent;
    const float3 bent = cross(cross(axis, V), axis);
    return normalize(lerp(N, bent, abs(anisotropy) * saturate(LayeredAnisotropicStretchRate * roughness)));
}

// sky 확산에 곱하는 색이다. 뒷면(양면 wrap)은 SkyLightingBackfaceDiffuse가 더한다.
float3 LayeredSkyDiffuseColor(ShadingParameters shading) {
    const LayeredSlab slab = shading.slab;
    float3 color = shading.diffuseColor;
    if (LayeredScatterKind(slab.state) == LayeredScatterSimpleVolume) {
        // 표는 반구 전체의 응답이고 SH 확산은 cos 가중이라 2를 곱한다. 부피가 확산 표면보다 밝아지지 않게 자른다.
        const float3 meanFreePath = slab.meanFreePath * LayeredCentimeterToMeter;
        float3 volume = 2.0 * LayeredVolumeEnvironmentAlbedo(shading.diffuseColor, meanFreePath);
        const float largest = max(volume.r, max(volume.g, volume.b));
        const float limit = max(color.r, max(color.g, color.b));
        volume *= limit < largest ? limit / max(largest, 1.0e-6) : 1.0;
        color = lerp(color, volume, LayeredVolumeBlend(meanFreePath));
    }

    return SkyLightingIndirectDiffuseColor(shading, color);
}

// 화면 probe로 구한 거친 반사에서 이 lobe의 몫이다. 픽셀마다 하나뿐이라, 맨 위보다 거친 lobe는 확산 간접광 쪽으로 옮긴다
// (Docs/Design/Renderer 37.5o절 RDD126).
float3 LayeredRoughReflection(LayeredSkyInput sky, float roughness) {
    const float widest = 0.8;
    const float share = saturate((roughness - sky.screenRoughness) / max(widest - sky.screenRoughness, 1.0e-3));
    return lerp(ScreenIndirectRoughReflection(sky.svPosition), ScreenIndirectDiffuseRadiance(sky.svPosition), share);
}

// GGX lobe와 흐린 광택의 반사 합성이다. 두 lobe를 한 반복으로 평가한다(FXC는 호출 자리마다 합성을 펼친다).
float3 LayeredSkySpecular(ShadingParameters shading, LayeredSkyInput sky, float NoV, bool skyPresent) {
    const LayeredSlab slab = shading.slab;
    const float3 f90 = LayeredSlabF90(slab);
    const float ao = sky.gbufferAo * sky.screenAo;
    const bool hazy = HasLayeredState(slab.state, LayeredStateHaze) && slab.hazeWeight > 0.0;
    const float hazeWeight = hazy ? slab.hazeWeight * saturate(slab.hazeWeight / LayeredHazeFadeWeight) : 0.0;
    const float ssrWeight = HasLayeredState(slab.state, LayeredStateTopLayer) ? 1.0 - hazeWeight : 0.0;
    const bool fromScreen = ScreenIndirectFromRadia();
    float3 specular = float3(0.0, 0.0, 0.0);
    [loop]
    for (uint lobe = 0u; lobe < (hazy ? 2u : 1u); ++lobe) {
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
                                                     skyReflection, sky.svPosition, sky.viewDepth);
        }

        const float3 radiance = screen.rgb / preExposure + environment;
        const float2 ab = PreintegratedGfLookup(NoV, roughness);
        specular += radiance * (shading.f0 * ab.x + f90 * ab.y) * (haze ? hazeWeight : 1.0 - hazeWeight);
    }

    return specular;
}

// closure 하나의 sky light·반사 capture 기여다(closure 무게를 곱하기 전).
LightingSplit LayeredSkyLighting(ShadingParameters shading, LayeredSkyInput sky) {
    const LayeredSlab slab = shading.slab;
    const float NoV = saturate(dot(sky.normal, sky.cameraVector));
    const bool skyPresent = SkyLightingPresent();
    const bool skyDiffusePresent = SkyLightingSurfaceDiffusePresent(shading.staticLighting);
    const float skyVisibility = min(sky.gbufferAo, sky.screenAo);
    LightingSplit result = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
    if (shading.shadingModel == ShadingModelClearCoat) {
        const float4 ssr = HasLayeredState(slab.state, LayeredStateTopLayer) ? sky.ssr : float4(0.0, 0.0, 0.0, 0.0);
        result = DeferredSkyLightingSurface(shading, sky.normal, sky.cameraVector, shading.roughness, sky.gbufferAo,
                                            sky.screenAo, sky.position, sky.svPosition, sky.viewDepth, ssr);
    } else {
        if (skyDiffusePresent) {
            const float3 front = SkyLightingShDiffuse(sky.normal) * skyLightColor.rgb * LayeredSkyDiffuseColor(shading);
            result.diffuse = skyVisibility * (front + SkyLightingBackfaceDiffuse(shading, sky.normal));
        }

        result.specular = LayeredSkySpecular(shading, sky, NoV, skyPresent);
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

// closure 하나가 화면 간접 확산광으로 내는 빛이다(closure 무게를 곱하기 전). fuzz의 몫은 sky와 같이 반사에 더한다.
LightingSplit LayeredScreenIndirect(ShadingParameters shading, LayeredSkyInput sky) {
    const LayeredSlab slab = shading.slab;
    LightingSplit result = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
    if (ScreenIndirectFromRadia()) {
        const float NoV = saturate(dot(sky.normal, sky.cameraVector));
        float3 diffuseColor = LayeredSkyDiffuseColor(shading);
        if (shading.shadingModel == ShadingModelClearCoat) {
            diffuseColor = SkyLightingSurfaceColors(shading, shading.roughness, NoV, true).diffuse;
        }

        const float3 backfaceColor = shading.shadingModel == ShadingModelTwoSidedFoliage ? shading.subsurfaceColor
                                                                                         : float3(0.0, 0.0, 0.0);
        const bool foliage = ScreenIndirectIsFoliage(shading.shadingModel);
        result.diffuse = ShadeRadiaGather(diffuseColor, backfaceColor, foliage, sky.gbufferAo, sky.svPosition);
        if (HasLayeredState(slab.state, LayeredStateFuzz)) {
            result.diffuse *= LayeredFuzzTransmission(slab.fuzzRoughness, slab.fuzzAmount, NoV);
            result.specular = ShadeRadiaGather(slab.fuzzColor, float3(0.0, 0.0, 0.0), foliage, sky.gbufferAo,
                                               sky.svPosition) *
                              (slab.fuzzAmount * LayeredFuzzAlbedo(slab.fuzzRoughness, NoV));
        }
    } else {
        result.diffuse =
            ForwardVoxelIndirectDiffuse(shading.diffuseColor * SkyLightingDiffuseScale(shading), sky.svPosition);
    }

    return result;
}
