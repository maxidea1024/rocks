// slab closure가 GBuffer 모델로 옮길 수 있는지 고르고, 옮긴 표면을 만든다(Docs/Design/LayeredSurface 8.7절). 해독
// pass(LayeredGBufferFromPixel.rsh)와 closure 조명(LayeredClosureLighting.rsf)이 같은 식을 쓴다.
#pragma once

#include "/Engine/Private/Layered/LayeredSubsurface.rsh"
#include "/Engine/Private/Layered/LayeredSurfaceTypes.rsh"
#include "/Engine/Private/Shading/SurfaceShading.rsh"

// 비금속 F0의 최댓값(specular 1)이다. 이보다 크면 금속이 섞인 표면이다.
static const float LayeredDielectricF0Limit = DielectricSpecularScale;
// 금속이 섞인 표면을 풀 때 가정하는 비금속 F0(specular 0.5)다.
static const float LayeredAssumedDielectricF0 = 0.5 * DielectricSpecularScale;
// Cloth 표면이 만드는 fuzz 거칠기와 다르다고 보는 차이다(저장 값이 6 bit이고 잡음이 한 칸 섞인다).
static const float LayeredFuzzRoughnessTolerance = 2.0 / 63.0;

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

// 확산 몫이 화면 공간 산란을 거치는 slab인가다. 맨 아래 closure만 이 종류를 갖는다.
bool LayeredScattersOnScreen(LayeredSlab slab) {
    const uint scatter = LayeredScatterKind(slab.state);
    return scatter == LayeredScatterProfile || scatter == LayeredScatterDiffusion;
}

bool LayeredSlabIsClearCoat(LayeredSlab slab) {
    return HasLayeredState(slab.state, LayeredStateHaze) && slab.simpleClearCoat;
}

// GBuffer 모델 하나로 옮기지 못하는 slab인가다. 참이면 closure 조명 pass가 단어에서 평가한다.
bool LayeredSlabNeedsClosureLighting(LayeredSlab slab) {
    const uint scatter = LayeredScatterKind(slab.state);
    const bool coat = LayeredSlabIsClearCoat(slab);
    const bool fuzz = HasLayeredState(slab.state, LayeredStateFuzz);
    const bool wraps = scatter == LayeredScatterWrap || scatter == LayeredScatterTwoSidedWrap;
    const bool volume = scatter == LayeredScatterSimpleVolume || scatter == LayeredScatterDiffusion;
    // profile의 둘째 lobe는 profile에서 읽으므로(LSD15) 저장한 흐린 광택을 보지 않는다.
    const bool haze = HasLayeredState(slab.state, LayeredStateHaze) && !coat && scatter != LayeredScatterProfile &&
                      slab.hazeWeight > 0.0;
    const bool otherFuzz =
        fuzz && (coat || scatter != LayeredScatterNone ||
                 abs(slab.fuzzRoughness - LayeredLegacyFuzzRoughness(slab.roughness)) > LayeredFuzzRoughnessTolerance);
    return HasLayeredState(slab.state, LayeredStateF90) || HasLayeredState(slab.state, LayeredStateAnisotropy) ||
           haze || volume || otherFuzz || (coat && (wraps || scatter == LayeredScatterProfile));
}

// 산란 종류와 clear coat가 정하는 shading model과 그 값이다. 색·F0·fuzz는 부르는 쪽이 채운다.
SurfaceAttributes LayeredClosureModel(LayeredSlab slab) {
    SurfaceAttributes surface = DefaultSurfaceAttributes();
    surface.shadingModel = ShadingModelDefaultLit;
    surface.roughness = slab.roughness;
    const uint scatter = LayeredScatterKind(slab.state);
    if (scatter == LayeredScatterProfile) {
        surface.shadingModel = ShadingModelSubsurfaceProfile;
        surface.subsurfaceProfile = float(slab.scatterProfile) / 255.0;
        surface.opacity = slab.scatterRadius;
    } else if (scatter == LayeredScatterWrap || scatter == LayeredScatterTwoSidedWrap) {
        surface.shadingModel =
            scatter == LayeredScatterTwoSidedWrap ? ShadingModelTwoSidedFoliage : ShadingModelSubsurface;
        surface.subsurfaceColor = LayeredSubsurfaceColor(slab.meanFreePath);
        surface.opacity = LayeredWrapOpacity(slab.phaseAnisotropy);
    } else if (LayeredSlabIsClearCoat(slab)) {
        surface.shadingModel = ShadingModelClearCoat;
        surface.customData0 = slab.hazeWeight;
        surface.customData1 = slab.hazeRoughness;
    }

    return surface;
}

// slab 하나를 가장 가까운 GBuffer 모델의 표면으로 바꾼다. bottomNormalCode는 ClearCoat 아래 법선 부호다.
SurfaceAttributes LayeredSurfaceFromSlab(LayeredSlab slab, out float2 bottomNormalCode) {
    SurfaceAttributes surface = LayeredClosureModel(slab);
    bottomNormalCode = slab.clearCoatBottomNormal;
    float3 f0 = slab.f0;
    if (surface.shadingModel == ShadingModelDefaultLit && HasLayeredState(slab.state, LayeredStateFuzz)) {
        surface.shadingModel = ShadingModelCloth;
        surface.subsurfaceColor = slab.fuzzColor;
        surface.customData0 = slab.fuzzAmount;
        // 묶을 때 F0에 곱한 fuzz 아래 몫을 되돌린다. fuzz가 전부면 F0는 쓰이지 않는다.
        f0 = saturate(f0 / max(1.0 - slab.fuzzAmount, 1.0 / 255.0));
    }

    LayeredMetallicFromSlab(slab.diffuseAlbedo, f0, surface);
    return surface;
}

// closure 하나의 셰이딩 값이다. 확산색과 F0는 slab의 값 그대로다. normal은 이 closure의 법선이고, 보기 모드 재정의는
// 부르는 쪽이 건다.
ShadingParameters LayeredClosureShading(LayeredSlab slab, float3 normal) {
    SurfaceAttributes surface = LayeredClosureModel(slab);
    LayeredMetallicFromSlab(slab.diffuseAlbedo, slab.f0, surface);
#if CLEAR_COAT_BOTTOM_NORMAL
    surface.clearCoatBottomNormal = DecodeClearCoatBottomNormal(slab.clearCoatBottomNormal, normal);
#endif
    ShadingParameters shading = MakeShadingParameters(surface);
    shading.diffuseColor = slab.diffuseAlbedo;
    shading.f0 = slab.f0;
    return shading;
}

// 화면 공간 산란으로 보내는 closure의 확산색이다. 재합성이 GBuffer base color를 곱하므로 그 색을 뺀다.
float3 LayeredScatterDiffuseColor(LayeredSlab slab, float3 gbufferBaseColor) {
    return saturate(slab.weight * slab.diffuseAlbedo / max(gbufferBaseColor, 1.0 / 255.0));
}
