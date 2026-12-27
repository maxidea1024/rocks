// Radia 카드에 남기는 표면이다(Docs/Design/Renderer 37.5g절 3.1). 보통 메시의 캡처(RadiaCardCapture.rsf)와 Polyte의
// 캡처(PolyteRadiaCardCapture.rsf)가 함께 쓴다. MeshPassCommon.rsh를 먼저 include하고, 그 앞에서
// MATERIAL_PASS_LAYERED_SURFACE를 1로 정의한다. closure를 낸 머티리얼은 closure의 무게 합을 남긴다(LayeredSurface 14.5절).
//
// 위치에는 WPO를 더하지 않는다. 메시 거리장과 카드가 WPO 없는 메시에서 나온다. 마스크에 걸린 자리도 버리지 않는다.
// 거리장은 그 자리도 표면으로 보기 때문이다.
#pragma once

#include "/Engine/Private/Shading/SurfaceShading.rsh"
#if defined(MATERIAL_LAYERED_CLOSURES)
#include "/Engine/Private/Layered/LayeredClosurePlacement.rsh"
#include "/Engine/Private/Layered/LayeredClosureSurface.rsh"
#endif

// 반사를 확산으로 합치는 배율이다(UE EnvBRDFApproxFullyRough).
static const float RadiaRoughSpecularScale = 0.45;

// 대상 셋의 값이다.
struct RadiaCardTexel {
    float4 albedo;
    float4 normal;
    float4 emissive;
};

VertexInputVaryings RadiaCardVertex(VertexInputAttributes input, uint instanceId) {
    const VertexInputIntermediates intermediates = VertexInputGetIntermediates(input, instanceId);
    // 보간하는 머티리얼 값(UV 등)만 쓴다.
    const MaterialVertexInputs inputs = VertexInputGetMaterialVertexInputs(input, intermediates);
    MaterialVertexResult result = (MaterialVertexResult)0;
    EvaluateMaterialVertex(inputs, result);
    const float3 translated = intermediates.translatedWorldPosition;
    // 카드는 화면 카메라와 상관없이 찍으므로 그리기 거리로 버리지 않는다(Renderer 55.5절).
    return VertexInputGetVaryings(input, intermediates, result, translated,
                                  MeshPassClipPosition(VertexInputGetRasterPosition(intermediates, translated)));
}

// 카드에 남기는 확산 색이다. 반사는 방향과 상관없는 값으로 더하고, 뒤에서 온 빛이 비치는 모델은 그 색도 더한다.
float3 RadiaCardDiffuse(SurfaceAttributes surface) {
    const ShadingParameters shading = MakeShadingParameters(surface);
    const bool transmits = surface.shadingModel == ShadingModelSubsurface ||
                           surface.shadingModel == ShadingModelTwoSidedFoliage ||
                           surface.shadingModel == ShadingModelCloth;
    const float3 subsurface = surface.subsurfaceColor * (transmits ? 1.0 : 0.0);
    return saturate(shading.diffuseColor + shading.f0 * RadiaRoughSpecularScale + subsurface);
}

// 카드에 남기는 표면의 값이다. 법선은 단위 길이가 아니어도 된다.
struct RadiaCardShade {
    float3 diffuse;
    float3 normal;
    float3 emissive;
};

#if defined(MATERIAL_LAYERED_CLOSURES)
// slab 하나의 확산 색이다(RadiaCardDiffuse와 같은 식).
float3 RadiaCardSlabDiffuse(LayeredSlab slab) {
    const SurfaceAttributes model = LayeredClosureModel(slab);
    const bool transmits =
        model.shadingModel == ShadingModelSubsurface || model.shadingModel == ShadingModelTwoSidedFoliage;
    float3 color = slab.diffuseAlbedo + slab.f0 * (RadiaRoughSpecularScale * LayeredGlintMean(slab)) +
                   model.subsurfaceColor * (transmits ? 1.0 : 0.0);
    if (HasLayeredState(slab.state, LayeredStateFuzz)) {
        color += slab.fuzzColor * slab.fuzzAmount;
    }

    return color;
}

// closure의 무게 합이다. 보는 각도에 따른 투과가 없도록 픽셀 법선에서 본 것으로 무게를 정한다(UE LumenCardBasePass.ush).
RadiaCardShade ShadeRadiaCard(MaterialInputs inputs) {
    LayeredMaterialClosures closures = (LayeredMaterialClosures)0;
    closures.ambientOcclusion = 1.0;
    EvaluateMaterialLayeredClosures(inputs, closures);
    LayeredClosureFrame frame;
    frame.cameraVector = inputs.pixelNormal;
#if MATERIAL_TANGENT_SPACE_NORMAL
    frame.normalSign = inputs.twoSidedSign;
#else
    frame.normalSign = 1.0;
#endif
    frame.mirror = false;
    const PlacedLayeredClosures placed = PlaceLayeredClosures(closures, frame);
    RadiaCardShade shade;
    shade.diffuse = float3(0.0, 0.0, 0.0);
    shade.normal = float3(0.0, 0.0, 0.0);
    shade.emissive = float3(0.0, 0.0, 0.0);
    [unroll]
    for (uint index = 0u; index < MATERIAL_LAYERED_CLOSURES; ++index) {
        const LayeredSlab slab = placed.slabs[index];
        shade.diffuse += slab.weight * RadiaCardSlabDiffuse(slab);
        shade.normal += placed.bases.normals[LayeredClosureBasis(index)] * Luminance(slab.weight);
        shade.emissive += slab.weight * max(closures.items[index].emissive, 0.0);
    }

    // 무게가 없는 표면(다 비치는 막)은 픽셀 법선이다.
    if (dot(shade.normal, shade.normal) < 1.0e-8) {
        shade.normal = inputs.pixelNormal;
    }

    return shade;
}
#else
RadiaCardShade ShadeRadiaCard(MaterialInputs inputs) {
    const SurfaceAttributes surface = ApplyShadingModelSurfaceRules(EvaluateMaterialSurface(inputs));
    RadiaCardShade shade;
    shade.diffuse = RadiaCardDiffuse(surface);
    shade.normal = inputs.pixelNormal;
    shade.emissive = max(surface.emissive, float3(0.0, 0.0, 0.0));
    return shade;
}
#endif

RadiaCardTexel MakeRadiaCardTexel(VertexInputVaryings varyings, bool isFrontFace) {
    const MaterialInputs inputs = MeshPassMaterialPixelInputs(varyings, isFrontFace);
    const RadiaCardShade shade = ShadeRadiaCard(inputs);
    const bool finite = all(MaterialIsFinite(shade.normal));
    const float3 viewNormal = normalize(mul(float4(shade.normal, 0.0), translatedWorldToView).xyz);
    RadiaCardTexel result;
    result.albedo = float4(sqrt(saturate(shade.diffuse)), 1.0);
    result.normal = float4((finite ? viewNormal.xy : float2(0.0, 0.0)) * 0.5 + 0.5, 0.0, 1.0);
    result.emissive = float4(shade.emissive * preExposure, 0.0);
    return result;
}
