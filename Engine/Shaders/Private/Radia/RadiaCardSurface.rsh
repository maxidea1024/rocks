// Radia 카드에 남기는 표면이다(Docs/Design/Renderer 37.5g절 3.1). 보통 메시의 캡처(RadiaCardCapture.rsf)와 Polyte의
// 캡처(PolyteRadiaCardCapture.rsf)가 함께 쓴다. MeshPassCommon.rsh를 먼저 include한다.
//
// 위치에는 WPO를 더하지 않는다. 메시 거리장과 카드가 WPO 없는 메시에서 나온다. 마스크에 걸린 자리도 버리지 않는다.
// 거리장은 그 자리도 표면으로 보기 때문이다.
#pragma once

#include "/Engine/Private/Shading/SurfaceShading.rsh"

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

RadiaCardTexel MakeRadiaCardTexel(VertexInputVaryings varyings, bool isFrontFace) {
    const MaterialInputs inputs = MeshPassMaterialPixelInputs(varyings, isFrontFace);
    const SurfaceAttributes surface = ApplyShadingModelSurfaceRules(EvaluateMaterialSurface(inputs));
    const bool finite = all(MaterialIsFinite(inputs.pixelNormal));
    const float3 viewNormal = mul(float4(inputs.pixelNormal, 0.0), translatedWorldToView).xyz;
    RadiaCardTexel result;
    result.albedo = float4(sqrt(RadiaCardDiffuse(surface)), 1.0);
    result.normal = float4((finite ? viewNormal.xy : float2(0.0, 0.0)) * 0.5 + 0.5, 0.0, 1.0);
    result.emissive = float4(max(surface.emissive, float3(0.0, 0.0, 0.0)) * preExposure, 0.0);
    return result;
}
