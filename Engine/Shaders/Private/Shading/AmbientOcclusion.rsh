// 재질 AO 보조 함수다(Docs/Design/Renderer 30.2절 RS7a2 — UE 5.8 DeferredShadingCommon.ush AOMultiBounce,
// BasePassPixelShader.usf:1304 GBuffer AO). sky light 셰이딩과 GBuffer base pass가 쓴다.
#pragma once

// UE AOMultiBounce의 다항식 계수다(Jimenez 2016 GTAO 다중 반사 근사).
static const float3 AmbientOcclusionBounceA = float3(2.0404, -0.3324, 0.0);
static const float3 AmbientOcclusionBounceB = float3(-4.7951, 0.6417, 0.0);
static const float3 AmbientOcclusionBounceC = float3(2.7552, 0.6903, 0.0);
// UE Luminance(Common.ush — dot(·, (0.3, 0.59, 0.11)))의 가중이다(GBuffer AO 인코딩이 쓴다 — 작업 색
// 공간 Luminance와 다르다).
static const float3 AmbientOcclusionLuminanceWeights = float3(0.3, 0.59, 0.11);

// UE AOMultiBounce다: max(AO, ((AO·a + b)·AO + c)·AO), a·b·c는 색의 일차식이다.
float3 AmbientOcclusionMultiBounce(float3 color, float ao) {
    const float3 a = AmbientOcclusionBounceA.x * color + AmbientOcclusionBounceA.y;
    const float3 b = AmbientOcclusionBounceB.x * color + AmbientOcclusionBounceB.y;
    const float3 c = AmbientOcclusionBounceC.x * color + AmbientOcclusionBounceC.y;
    return max(float3(ao, ao, ao), ((ao * a + b) * ao + c) * ao);
}

// GBuffer에 저장하는 AO다(UE GBufferAO = AOMultiBounce(Luminance(SpecularColor), SpecOcclusion).g — bent
// normal이 없으면 SpecOcclusion = 재질 AO).
float GBufferAmbientOcclusion(float3 specularColor, float ao) {
    const float luminance = dot(specularColor, AmbientOcclusionLuminanceWeights);
    return AmbientOcclusionMultiBounce(float3(luminance, luminance, luminance), ao).g;
}
