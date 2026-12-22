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
#include "/Engine/Private/Layered/LayeredSurfaceUnpack.rsh"
#include "/Engine/Private/Layered/LayeredSubsurface.rsh"
#include "/Engine/Private/Shading/SurfaceShading.rsh"

// 비금속 F0의 최댓값(specular 1)이다. 이보다 크면 금속이 섞인 표면이다.
static const float LayeredDielectricF0Limit = DielectricSpecularScale;
// 금속이 섞인 표면을 풀 때 가정하는 비금속 F0(specular 0.5)다.
static const float LayeredAssumedDielectricF0 = 0.5 * DielectricSpecularScale;
// GBuffer B의 shading model 칸(4 bit) 위 bit다. 켜진 화소는 closure를 따로 평가하는 pass가 조명한다.
static const uint GBufferLayeredPixelBit = 0x10u;

float LayeredLargestComponent(float3 color) {
    return max(color.r, max(color.g, color.b));
}

// 확산색과 F0를 base color·metallic·specular로 바꾼다. MakeShadingParameters가 같은 확산색과 F0를 되찾는다. 비금속은
// 그대로 풀리고, 금속이 섞이면 가장 밝은 성분으로 metallic을 푼다(d = 0.04일 때
// d·m² + (D + F − 2d)·m + (d − F) = 0의 양의 근).
void LayeredMetallicFromSlab(float3 diffuse, float3 f0, inout SurfaceAttributes surface) {
    const float largestF0 = LayeredLargestComponent(f0);
    surface.baseColor = diffuse;
    surface.metallic = 0.0;
    surface.specular = saturate(largestF0 / LayeredDielectricF0Limit);
    if (largestF0 > LayeredDielectricF0Limit) {
        const float dielectric = LayeredAssumedDielectricF0;
        const float b = LayeredLargestComponent(diffuse) + largestF0 - 2.0 * dielectric;
        const float discriminant = max(b * b - 4.0 * dielectric * (dielectric - largestF0), 0.0);
        const float metallic = saturate((sqrt(discriminant) - b) / (2.0 * dielectric));
        const float3 fromDiffuse = diffuse / max(1.0 - metallic, 1.0e-4);
        const float3 fromF0 = saturate((f0 - dielectric * (1.0 - metallic)) / max(metallic, 1.0e-4));
        surface.metallic = metallic;
        surface.specular = 0.5;
        surface.baseColor = saturate(lerp(fromDiffuse, fromF0, metallic * metallic));
    }
}

// slab 하나를 가장 가까운 shading model의 표면으로 바꾼다. bottomNormalCode는 ClearCoat 아래 법선 부호다.
SurfaceAttributes LayeredSurfaceFromSlab(LayeredSlab slab, out float2 bottomNormalCode) {
    SurfaceAttributes surface = DefaultSurfaceAttributes();
    bottomNormalCode = slab.clearCoatBottomNormal;
    surface.shadingModel = ShadingModelDefaultLit;
    surface.roughness = slab.roughness;
    const uint scatter = LayeredScatterKind(slab.state);
    float3 f0 = slab.f0;
    if (scatter == LayeredScatterProfile) {
        surface.shadingModel = ShadingModelSubsurfaceProfile;
        surface.subsurfaceProfile = float(slab.scatterProfile) / 255.0;
        surface.opacity = slab.scatterRadius;
    } else if (scatter == LayeredScatterWrap || scatter == LayeredScatterTwoSidedWrap) {
        surface.shadingModel =
            scatter == LayeredScatterTwoSidedWrap ? ShadingModelTwoSidedFoliage : ShadingModelSubsurface;
        surface.subsurfaceColor = LayeredSubsurfaceColor(slab.meanFreePath);
        surface.opacity = LayeredWrapOpacity(slab.phaseAnisotropy);
    } else if (HasLayeredState(slab.state, LayeredStateHaze) && slab.simpleClearCoat) {
        surface.shadingModel = ShadingModelClearCoat;
        surface.customData0 = slab.hazeWeight;
        surface.customData1 = slab.hazeRoughness;
    } else if (HasLayeredState(slab.state, LayeredStateFuzz)) {
        surface.shadingModel = ShadingModelCloth;
        surface.subsurfaceColor = slab.fuzzColor;
        surface.customData0 = slab.fuzzAmount;
        // 묶을 때 F0에 곱한 fuzz 아래 몫을 되돌린다. fuzz가 전부면 F0는 쓰이지 않는다.
        f0 = saturate(f0 / max(1.0 - slab.fuzzAmount, 1.0 / 255.0));
    }

    LayeredMetallicFromSlab(slab.diffuseAlbedo, f0, surface);
    return surface;
}

// 화소 하나의 GBuffer A–D 값이다. scatterWords는 산란 데이터 두 단어로 Eye의 profile만 읽는다.
GBufferTargets LayeredGBufferFromPixel(uint2 pixel, LayeredTopLayer topLayer, uint2 scatterWords) {
    LayeredReader reader = BeginLayeredReader(pixel);
    const LayeredPixel layered = ReadLayeredHeader(reader);
    SurfaceAttributes surface = DefaultSurfaceAttributes();
    GBufferData data;
    data.normal = topLayer.normal;
    data.perObjectData = (layered.header.flags & LayeredFlagContactShadow) != 0u ? 1.0 / 3.0 : 0.0;
    data.ambientOcclusion = layered.header.ambientOcclusion;
    data.shadingModel = ShadingModelUnlit;
    data.customData = float4(0.0, 0.0, 0.0, 0.0);
    data.metallic = 0.0;
    data.specular = 0.0;
    if (layered.header.kind == LayeredKindSimple || layered.header.kind == LayeredKindSingle) {
        float2 bottomNormalCode = float2(128.0 / 255.0, 128.0 / 255.0);
        const LayeredSlab slab = ReadLayeredSlab(reader, layered, topLayer.roughness);
        surface = LayeredSurfaceFromSlab(slab, bottomNormalCode);
        data.customData = EncodeGBufferCustomData(surface, topLayer.normal);
#if CLEAR_COAT_BOTTOM_NORMAL
        if (surface.shadingModel == ShadingModelClearCoat) {
            // 저장한 부호가 GBuffer D의 것과 같다(z·w = y·x).
            data.customData.zw = bottomNormalCode.yx;
        }
#endif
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
    }

    data.shadingModel = layered.header.kind == LayeredKindNone ? ShadingModelUnlit : surface.shadingModel;
    data.baseColor = surface.baseColor;
    data.roughness = surface.roughness;
    return EncodeGBuffer(data);
}
