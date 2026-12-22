// 셰이딩 모델 머티리얼의 표면을 다층 표면 화소 데이터로 바꾼다(Docs/Design/LayeredSurface 8.6절 — UE
// SubstrateLegacyConversion.ush). 모델마다 slab 하나나 Eye·Hair closure 하나다.
//
// 표면은 ApplyShadingModelSurfaceRules를 거친 값이다. 배열 길이 ROCKS_LAYERED_SURFACE_WORDS는 include 전에
// 정한다(Cloth가 있으면 4, 아니면 3).
//
// 사용 예(base pass PS):
//   LayeredSurfaceFrame frame;
//   frame.normal = inputs.pixelNormal;
//   ...
//   const LayeredPixelData data = LayeredPixelFromSurface(surface, frame);
//   word0 = data.words.values[0];
#pragma once

#include "/Engine/Private/Layered/LayeredSurfacePack.rsh"
#include "/Engine/Private/Shading/ClearCoatBottomNormal.rsh"
#include "/Engine/Private/Shading/SurfaceShading.rsh"

// 부피 계산 두께(cm)와 색 0·1에서 MFP가 형식 밖으로 나가지 않게 막는 값이다(최댓값은 10 bit float의 상한).
static const float LayeredSubsurfaceThicknessCm = 100.0;
static const float LayeredSubsurfaceMinimumColor = 1.0e-12;
static const float LayeredMaximumMeanFreePathCm = 64512.0;
// 기존 모델의 fuzz 거칠기 = 0.5 + 0.5 × 거칠기다(fuzz 반응이 달라 좁힌 범위 — UE CreateLegacySlab).
static const float LayeredLegacyFuzzRoughnessBias = 0.5;

// 표면 말고 pass가 주는 값이다.
struct LayeredSurfaceFrame {
    // world 픽셀 법선(양면 부호를 적용한 값)이다.
    float3 normal;
    // Eye 홍채 법선과 홍채 평면 법선(world)이다. 다른 모델은 읽지 않는다.
    float3 irisNormal;
    float3 irisPlaneNormal;
    // LayeredFlag* 표지(산란 표지는 이 파일이 더한다)와 AO다.
    uint flags;
    float ambientOcclusion;
    // 색을 7:7:6 bit로 줄일 때 더하는 [0, 1) 화면 노이즈다.
    float noise;
};

struct LayeredPixelData {
    LayeredWords words;
    uint topLayer;
    // 산란 데이터다. 전용 배치는 단어에서 되돌리므로 0이다.
    uint2 scatter;
};

// 두께 1 m를 지난 빛의 색 → MFP(cm)다. LayeredSubsurfaceColor가 역이다.
float3 LayeredSubsurfaceMeanFreePath(float3 color) {
    const float3 extinction = -log(clamp(color, LayeredSubsurfaceMinimumColor, 1.0));
    return LayeredSubsurfaceThicknessCm /
           max(extinction, LayeredSubsurfaceThicknessCm / LayeredMaximumMeanFreePathCm);
}

float3 LayeredSubsurfaceColor(float3 meanFreePath) {
    return exp(-LayeredSubsurfaceThicknessCm / max(meanFreePath, 1.0e-6));
}

// slab 모델의 slab이다. Unlit·Hair·Eye는 부르지 않는다.
LayeredSlab LayeredSlabFromSurface(SurfaceAttributes surface, float3 normal) {
    const ShadingParameters shading = MakeShadingParameters(surface);
    LayeredSlab slab = DefaultLayeredSlab();
    slab.diffuseAlbedo = shading.diffuseColor;
    slab.f0 = shading.f0;
    slab.roughness = saturate(surface.roughness);
    if (surface.shadingModel == ShadingModelSubsurface || surface.shadingModel == ShadingModelTwoSidedFoliage) {
        const bool twoSided = surface.shadingModel == ShadingModelTwoSidedFoliage;
        const uint scatter = twoSided ? LayeredScatterTwoSidedWrap : LayeredScatterWrap;
        slab.state = WithLayeredScatterKind(slab.state, scatter) | LayeredStateMeanFreePath;
        slab.meanFreePath = LayeredSubsurfaceMeanFreePath(surface.subsurfaceColor);
        slab.phaseAnisotropy = 1.0 - saturate(surface.opacity);
        slab.thickness = LayeredSubsurfaceThicknessCm;
    } else if (surface.shadingModel == ShadingModelSubsurfaceProfile) {
        slab.state = WithLayeredScatterKind(slab.state, LayeredScatterProfile) | LayeredStateMeanFreePath;
        slab.scatterProfile = uint(saturate(surface.subsurfaceProfile) * 255.0 + 0.5);
        slab.scatterRadius = saturate(surface.opacity);
    } else if (surface.shadingModel == ShadingModelClearCoat) {
        bool coated = surface.customData0 > 0.0;
#if CLEAR_COAT_BOTTOM_NORMAL
        coated = coated || any(surface.clearCoatBottomNormal != normal);
        slab.clearCoatBottomNormal = EncodeClearCoatBottomNormal(surface.clearCoatBottomNormal, normal);
#endif
        slab.state |= coated ? LayeredStateHaze : 0u;
        slab.simpleClearCoat = coated;
        slab.hazeWeight = surface.customData0;
        slab.hazeRoughness = surface.customData1;
    } else if (surface.shadingModel == ShadingModelCloth) {
        slab.f0 *= 1.0 - surface.customData0;
        slab.state |= surface.customData0 > 0.0 ? LayeredStateFuzz : 0u;
        slab.fuzzColor = surface.subsurfaceColor;
        slab.fuzzAmount = surface.customData0;
        slab.fuzzRoughness = LayeredLegacyFuzzRoughnessBias + (1.0 - LayeredLegacyFuzzRoughnessBias) * slab.roughness;
    }

    return slab;
}

LayeredPixelData LayeredPixelFromSurface(SurfaceAttributes surface, LayeredSurfaceFrame frame) {
    LayeredPixelData data;
    data.words = BeginLayeredWords();
    data.topLayer = 0u;
    data.scatter = uint2(0u, 0u);
    LayeredHeader header;
    header.kind = LayeredKindNone;
    header.flags = frame.flags;
    header.ambientOcclusion = frame.ambientOcclusion;
    header.closureCount = 1u;
    header.basisCount = 0u;
    header.basisTypes = 0u;
    header.complexPath = LayeredComplexPathSlab;
    LayeredTopLayer topLayer;
    topLayer.kind = LayeredTopSurface;
    topLayer.normal = frame.normal;
    topLayer.roughness = saturate(surface.roughness);
    if (surface.shadingModel == ShadingModelHair) {
        LayeredHair hair;
        hair.baseColor = surface.baseColor;
        hair.roughness = saturate(surface.roughness);
        hair.scatter = surface.metallic;
        hair.specular = surface.specular;
        hair.backlit = surface.customData0;
        hair.complexTransmittance = 0.0;
        header.kind = LayeredKindHair;
        PackLayeredHair(data.words, header, hair);
    } else if (surface.shadingModel == ShadingModelEye) {
        LayeredEye eye;
        eye.diffuseAlbedo = surface.baseColor;
        eye.roughness = saturate(surface.roughness);
        eye.irisMask = surface.customData0;
        eye.irisDistance = surface.customData1;
        eye.irisNormal = frame.irisNormal;
        eye.irisPlaneNormal = frame.irisPlaneNormal;
        header.kind = LayeredKindEye;
        header.flags |= LayeredFlagSubsurface;
        PackLayeredEye(data.words, header, eye);
        LayeredScatter scatter;
        scatter.kind = LayeredScatterProfile;
        scatter.baseColor = surface.baseColor;
        scatter.meanFreePath = float3(0.0, 0.0, 0.0);
        scatter.wrapOpacity = 0.0;
        scatter.radius = 1.0;
        scatter.profile = uint(saturate(surface.subsurfaceProfile) * 255.0 + 0.5);
        data.scatter = PackLayeredScatter(scatter);
    } else if (surface.shadingModel != ShadingModelUnlit) {
        const LayeredSlab slab = LayeredSlabFromSurface(surface, frame.normal);
        const bool scatters = LayeredScatterKind(slab.state) != LayeredScatterNone;
        header.flags |= scatters ? LayeredFlagSubsurface : 0u;
        header.kind = ChooseLayeredSlabKind(slab, 1u);
        // clear coat면 위층 거칠기가 보이는 만큼 섞는다. 아래층 거칠기는 전용 단어에 따로 있다.
        topLayer.roughness = slab.simpleClearCoat ? lerp(slab.roughness, slab.hazeRoughness, slab.hazeWeight)
                                                  : slab.roughness;
        if (header.kind == LayeredKindSimple) {
            PackLayeredSimple(data.words, header, slab, frame.noise);
        } else {
            PackLayeredSingle(data.words, header, slab, frame.noise);
        }
    } else {
        topLayer.kind = LayeredTopNone;
    }

    data.topLayer = topLayer.kind == LayeredTopNone ? 0u : PackLayeredTopLayer(topLayer);
    return data;
}
