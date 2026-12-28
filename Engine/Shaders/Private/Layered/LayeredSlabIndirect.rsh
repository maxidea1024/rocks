// slab closure의 간접광 반응 가운데 Deferred closure 조명과 forward 조명이 함께 쓰는 것이다(Docs/Design/LayeredSurface
// 8.7·10.2절 — UE SubstrateEvaluation.ush SubstrateEvaluateForEnvLight). Lighting/SkyLighting.rsh와
// Lighting/ScreenIndirectDiffuse.rsh 뒤에 넣는다. LAYERED_SLAB_SHADING이 1인 셰이더만 넣는다.
#pragma once

#include "/Engine/Private/Layered/LayeredFuzz.rsh"
#include "/Engine/Private/Layered/LayeredOperators.rsh"
#include "/Engine/Private/Layered/LayeredSlabShading.rsh"
#include "/Engine/Private/Layered/LayeredVolumeAlbedo.rsh"

// 흐린 광택이 다 켜지는 무게다. 그 아래에서는 화면 반사를 서서히 줄인다.
static const float LayeredHazeFadeWeight = 0.1;
// 이방성 반사가 법선을 다 꺾는 거칠기의 역수다.
static const float LayeredAnisotropicStretchRate = 5.0;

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

// 흐린 광택 lobe의 몫이다. 무게가 작으면 서서히 줄인다.
float LayeredHazeShare(LayeredSlab slab) {
    const bool hazy = HasLayeredState(slab.state, LayeredStateHaze) && slab.hazeWeight > 0.0;
    return hazy ? slab.hazeWeight * saturate(slab.hazeWeight / LayeredHazeFadeWeight) : 0.0;
}

// closure 하나가 화면 간접 확산광으로 내는 빛이다(closure 무게를 곱하기 전). ao는 재질 AO다. fuzz의 몫은 sky와 같이 반사에 더한다.
LightingSplit LayeredScreenIndirect(ShadingParameters shading, float3 normal, float3 cameraVector, float ao,
                                    float4 svPosition) {
    const LayeredSlab slab = shading.slab;
    LightingSplit result = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
    if (ScreenIndirectFromRadia()) {
        const float NoV = saturate(dot(normal, cameraVector));
        float3 diffuseColor = LayeredSkyDiffuseColor(shading);
        if (shading.shadingModel == ShadingModelClearCoat) {
            diffuseColor = SkyLightingSurfaceColors(shading, shading.roughness, NoV, true).diffuse;
        }

        const float3 backfaceColor = shading.shadingModel == ShadingModelTwoSidedFoliage ? shading.subsurfaceColor
                                                                                         : float3(0.0, 0.0, 0.0);
        const bool foliage = ScreenIndirectIsFoliage(shading.shadingModel);
        result.diffuse = ShadeRadiaGather(diffuseColor, backfaceColor, foliage, ao, svPosition);
        if (HasLayeredState(slab.state, LayeredStateFuzz)) {
            result.diffuse *= LayeredFuzzTransmission(slab.fuzzRoughness, slab.fuzzAmount, NoV);
            result.specular = ShadeRadiaGather(slab.fuzzColor, float3(0.0, 0.0, 0.0), foliage, ao,
                                               svPosition) *
                              (slab.fuzzAmount * LayeredFuzzAlbedo(slab.fuzzRoughness, NoV));
        }
    } else {
        result.diffuse =
            ForwardVoxelIndirectDiffuse(shading.diffuseColor * SkyLightingDiffuseScale(shading), svPosition);
    }

    return result;
}
