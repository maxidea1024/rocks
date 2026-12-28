// 다층 표면 화소 데이터를 GBuffer A–D 값으로 푼다(Docs/Design/LayeredSurface 8.7절). LayeredSurfaceFromAttributes.rsh
// 의 역이고, 화면 AO·SSR·산란·물·decal과 한 겹 화소의 조명이 이 값을 읽는다.
//
// 넣기 전에 LoadLayeredWord(LayeredSurfaceUnpack.rsh)를 정의한다.
//
// 사용 예(해독 pass PS):
//   const LayeredTopLayer top = UnpackLayeredTopLayer(layeredTopLayer.Load(texel));
//   const GBufferTargets targets = LayeredGBufferFromPixel(pixel, top, scatterWords);
#pragma once

#include "/Engine/Private/Deferred/GBufferEncoding.rsh"
#include "/Engine/Private/Layered/LayeredClosureSurface.rsh"
#include "/Engine/Private/Layered/LayeredStaticLightingState.rsh"
#include "/Engine/Private/Layered/LayeredSurfaceUnpack.rsh"
#include "/Engine/Private/Shading/SubsurfacePerPixel.rsh"
#include "/Engine/Private/Shading/SurfaceShading.rsh"

// MFP로 산란하는 closure(Diffusion)의 GBuffer D다. 화면 공간 산란 pass가 번호와 거리를 읽는다(11.1절).
float4 LayeredPerPixelScatterData(LayeredSlab slab) {
    const float3 distanceMm = SubsurfaceScatterDistance(slab.meanFreePath, slab.diffuseAlbedo);
    return float4(float(SubsurfacePerPixelProfileRow) / 255.0, EncodeSubsurfaceScatterDistance(distanceMm));
}

// closure 여럿을 시선 무게로 합친 근사 표면이다. AO·SSR·장면 텍스처·decal이 읽고, 조명은 closure마다 따로 한다.
// 산란하는 closure가 있으면 화면 공간 산란이 이 화소를 찾도록 SubsurfaceProfile로 두고 base color에 그 closure들의
// 무게를 곱한 확산색의 합을 둔다. 산란한 확산광에 나중에 곱하는 색이다. closure는 자기 색 ÷ 이 색을 확산색으로 쓰므로
// (LayeredScatterDiffuseColor) 여럿이어도 합이 맞다. profile과 반경은 마지막 것을 쓴다. scatterData는 MFP로 산란할
// 때의 GBuffer D이고 r이 0이면 쓰지 않는다.
SurfaceAttributes LayeredApproximateSurface(inout LayeredReader reader, LayeredPixel layered, float topRoughness,
                                            out float4 scatterData) {
    scatterData = float4(0.0, 0.0, 0.0, 0.0);
    float3 diffuse = float3(0.0, 0.0, 0.0);
    float3 f0 = float3(0.0, 0.0, 0.0);
    float3 scatterColor = float3(0.0, 0.0, 0.0);
    float3 total = float3(0.0, 0.0, 0.0);
    float profile = -1.0;
    float radius = 0.0;
    [loop]
    for (uint index = 0u; index < layered.header.closureCount; ++index) {
        const LayeredSlab slab = ReadLayeredSlab(reader, layered, topRoughness);
        diffuse += slab.weight * slab.diffuseAlbedo;
        f0 += slab.weight * slab.f0 * LayeredGlintMean(slab);
        total += slab.weight;
        if (LayeredScatterKind(slab.state) == LayeredScatterProfile) {
            scatterColor += slab.weight * slab.diffuseAlbedo;
            profile = float(slab.scatterProfile) / 255.0;
            radius = slab.scatterRadius;
        } else if (LayeredScatterKind(slab.state) == LayeredScatterDiffusion) {
            scatterColor += slab.weight * slab.diffuseAlbedo;
            scatterData = LayeredPerPixelScatterData(slab);
            profile = scatterData.r;
            radius = 1.0;
        }
    }

    // 무게 합이 1보다 크면(더하기 연산) 색이 1을 넘지 않게 나눈다.
    const float3 normalization = 1.0 / max(total, float3(1.0, 1.0, 1.0));
    SurfaceAttributes surface = DefaultSurfaceAttributes();
    surface.shadingModel = ShadingModelDefaultLit;
    surface.roughness = topRoughness;
    if (profile >= 0.0) {
        surface.shadingModel = ShadingModelSubsurfaceProfile;
        surface.subsurfaceProfile = profile;
        surface.opacity = radius;
        surface.baseColor = saturate(scatterColor);
        surface.specular = saturate(LayeredLargestComponent(f0 * normalization) / LayeredDielectricF0Limit);
    } else {
        LayeredMetallicFromSlab(diffuse * normalization, f0 * normalization, surface);
    }

    return surface;
}

// 화소 하나의 GBuffer A–D 값이다. scatterWords는 산란 데이터 두 단어로 Eye의 profile만 읽는다.
GBufferTargets LayeredGBufferFromPixel(uint2 pixel, LayeredTopLayer topLayer, uint2 scatterWords) {
    LayeredReader reader = BeginLayeredReader(pixel);
    const LayeredPixel layered = ReadLayeredHeader(reader);
    SurfaceAttributes surface = DefaultSurfaceAttributes();
    GBufferData data;
    data.staticLightingMarks = LayeredStaticLightingMarks(layered.header.flags);
    data.normal = topLayer.normal;
    data.perObjectData = EncodeGBufferPerObjectData((layered.header.flags & LayeredFlagContactShadow) != 0u,
                                                    (layered.header.flags & LayeredFlagSelfShadowOnly) != 0u);
    // 헤더의 값은 이미 부호화한 것이라 그대로 옮긴다(아래 PlainGBufferOcclusion).
    data.ambientOcclusion = layered.header.occlusionCode;
    data.indirectIrradiance = 0.0;
    data.shadingModel = ShadingModelUnlit;
    data.customData = float4(0.0, 0.0, 0.0, 0.0);
    data.metallic = 0.0;
    data.specular = 0.0;
    bool closureLighting = false;
    float4 scatterData = float4(0.0, 0.0, 0.0, 0.0);
    if (layered.header.kind == LayeredKindSimple || layered.header.kind == LayeredKindSingle) {
        float2 bottomNormalCode = float2(128.0 / 255.0, 128.0 / 255.0);
        const LayeredSlab slab = ReadLayeredSlab(reader, layered, topLayer.roughness);
        surface = LayeredSurfaceFromSlab(slab, bottomNormalCode);
        closureLighting = LayeredSlabNeedsClosureLighting(slab);
        if (LayeredScatterKind(slab.state) == LayeredScatterDiffusion) {
            surface.shadingModel = ShadingModelSubsurfaceProfile;
            surface.baseColor = saturate(slab.weight * slab.diffuseAlbedo);
            surface.metallic = 0.0;
            surface.specular = saturate(LayeredLargestComponent(slab.f0) / LayeredDielectricF0Limit);
            scatterData = LayeredPerPixelScatterData(slab);
        }

        data.customData = EncodeGBufferCustomData(surface, topLayer.normal);
#if CLEAR_COAT_BOTTOM_NORMAL
        if (surface.shadingModel == ShadingModelClearCoat) {
            // 저장한 부호가 GBuffer D의 것과 같다(z·w = y·x).
            data.customData.zw = bottomNormalCode.yx;
        }
#endif
        data.metallic = surface.metallic;
        data.specular = surface.specular;
    } else if (layered.header.kind == LayeredKindComplex) {
        surface = LayeredApproximateSurface(reader, layered, topLayer.roughness, scatterData);
        closureLighting = true;
        data.customData = EncodeGBufferCustomData(surface, topLayer.normal);
        data.metallic = surface.metallic;
        data.specular = surface.specular;
    } else if (layered.header.kind == LayeredKindHair) {
        const LayeredHair hair = ReadLayeredHair(reader);
        surface.shadingModel = ShadingModelHair;
        surface.baseColor = hair.baseColor;
        surface.roughness = hair.roughness;
        surface.customData0 = hair.backlit;
        data.customData = EncodeGBufferCustomData(surface, topLayer.normal);
        data.metallic = hair.scatter;
        data.specular = hair.specular;
    } else if (layered.header.kind == LayeredKindEye) {
        const LayeredEye eye = ReadLayeredEye(reader, layered);
        surface.shadingModel = ShadingModelEye;
        surface.baseColor = eye.diffuseAlbedo;
        surface.roughness = eye.roughness;
        surface.subsurfaceProfile = float(UnpackLayeredScatter(scatterWords).profile) / 255.0;
        surface.customData0 = eye.irisMask;
        surface.customData1 = eye.irisDistance;
#if IRIS_NORMAL
        // base pass의 IRIS_NORMAL 부호(MaterialCommon.rsh EvaluateMaterialEyeCodes)와 같은 식이다.
        const float3 caustic =
            normalize(lerp(eye.irisPlaneNormal, -topLayer.normal, eye.irisMask * eye.irisDistance));
        surface.irisCausticCode = EncodeIrisNormalDelta(caustic, topLayer.normal);
        surface.irisPlaneNormalCode = EncodeIrisNormalDelta(eye.irisNormal, topLayer.normal);
#else
        surface.irisPlaneNormalCode = EncodeOctahedral(eye.irisPlaneNormal) * 0.5 + 0.5;
#endif
        surface.specular = LayeredEyeSpecular;
        data.customData = EncodeGBufferCustomData(surface, topLayer.normal);
        data.metallic = GBufferStoredMetallic(surface);
        data.specular = GBufferStoredSpecular(surface);
    } else if (layered.header.kind == LayeredKindToon) {
        const LayeredToon toon = ReadLayeredToon(reader, layered);
        surface.shadingModel = ShadingModelToon;
        surface.baseColor = toon.baseColor;
        surface.roughness = toon.roughness;
        data.customData = UnpackRGBA8Unorm(toon.pattern);
        data.metallic = toon.metallic;
        data.specular = toon.specular;
    }

    if (scatterData.r > 0.0) {
        data.customData = scatterData;
    }

    data.shadingModel = layered.header.kind == LayeredKindNone ? ShadingModelUnlit : surface.shadingModel;
    data.baseColor = surface.baseColor;
    data.roughness = surface.roughness;
    GBufferTargets targets = EncodeGBuffer(data, PlainGBufferOcclusion());
    if (closureLighting) {
        targets.b.w = MarkGBufferLayeredPixel(targets.b.w);
    }

    return targets;
}
