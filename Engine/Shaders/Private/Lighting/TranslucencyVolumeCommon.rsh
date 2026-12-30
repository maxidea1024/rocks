// 반투명 조명 볼륨 표본 도우미다(Docs/Design/Renderer 52.5절 TLV1 — UE TranslucencyVolumeCommon.ush·SHCommon.ush의
// 두 band SH 몫). 볼륨은 cascade 둘(inner 0·outer 1)의 ambient(SH L0 rgb, a = 방향 광원 기여)·directional(SH L1 단색
// 벡터) 3D 텍스처이고, 공간 값은 상수 slot TranslucencyLightingVolume(또는 같은 값의 root 상수)이다.
//
// SH 기저는 UE SHCommon.ush SHBasisFunction(0.282095, −0.488603·y, 0.488603·z, −0.488603·x — Condon–Shortley 위상)이다.
// 볼륨에 쓰는 값(TLV2 주입)과 읽는 값이 UE와 같은 기저를 쓰게 Math/SphericalHarmonics.rsh(부호 없는 기저)를 쓰지 않는다.
//
// 상수 slot을 읽는 셰이더는 생성 헤더 TranslucencyLightingVolumeConstants.rsh를 먼저 include하고
// TRANSLUCENCY_VOLUME_SLOT을 정의한다(그때만 TranslucencyVolumeSpaceFromSlot이 있다 — TLV2 주입 CS가 쓴다).
//
// 사용 예(slot을 묶은 셰이더):
//   #include "/Engine/Generated/RendererShaders/TranslucencyLightingVolumeConstants.rsh"
//   #define TRANSLUCENCY_VOLUME_SLOT 1
//   #include "/Engine/Private/Lighting/TranslucencyVolumeCommon.rsh"
//   const TranslucencyVolumeSpace space = TranslucencyVolumeSpaceFromSlot();
//   float3 innerUv, outerUv; float lerpFactor;
//   ComputeTranslucencyVolumeUvs(space, translatedPosition, float3(0, 0, 0), innerUv, outerUv, lerpFactor);
//   const float4 ambient = SampleTranslucencyVolumeAmbient(ambientInner, ambientInnerSampler, ambientOuter,
//                                                          ambientOuterSampler, innerUv, outerUv, lerpFactor);
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Math/MathConstants.rsh"

// cascade 경계로 가는 inner lerp의 기울기(UE ComputeVolumeUVs TransitionScale)다.
static const float TranslucencyVolumeTransitionScale = 6.0;
// 정규화 ambient 색 분모의 하한(UE ReconstructSHCoefficients 0.00001)이다.
static const float TranslucencyVolumeLuminanceEpsilon = 0.00001;
// UE SHCommon.ush 기저 상수(√(1/4π), √(3/4π) — UE 여섯 자리)다.
static const float TranslucencyVolumeSHBand0 = 0.282095;
static const float TranslucencyVolumeSHBand1 = 0.488603;

// cascade 둘의 (translated min, 1 ÷ Dim)·(1 ÷ 크기, voxel 크기)와 (위치 offset 반경, 0, 0, 0)이다.
struct TranslucencyVolumeSpace {
    float4 minInner;
    float4 minOuter;
    float4 invSizeInner;
    float4 invSizeOuter;
    float4 parameters;
};

#ifdef TRANSLUCENCY_VOLUME_SLOT
TranslucencyVolumeSpace TranslucencyVolumeSpaceFromSlot() {
    TranslucencyVolumeSpace space;
    space.minInner = translucencyLightingVolumeMinInner;
    space.minOuter = translucencyLightingVolumeMinOuter;
    space.invSizeInner = translucencyLightingVolumeInvSizeInner;
    space.invSizeOuter = translucencyLightingVolumeInvSizeOuter;
    space.parameters = translucencyLightingVolumeParameters;
    return space;
}
#endif

// UE ComputeVolumeUVs다: offset(voxel 단위)에 voxel 크기를 곱해 위치에 더하고, inner UV가 경계에서 0으로 가는 lerp를
// 만든다.
void ComputeTranslucencyVolumeUvs(TranslucencyVolumeSpace space, float3 translatedPosition, float3 offset,
                                  out float3 innerUv, out float3 outerUv, out float lerpFactor) {
    innerUv = (translatedPosition + offset * space.invSizeInner.w - space.minInner.xyz) * space.invSizeInner.xyz;
    outerUv = (translatedPosition + offset * space.invSizeOuter.w - space.minOuter.xyz) * space.invSizeOuter.xyz;
    const float3 factors = saturate((0.5 - abs(innerUv - 0.5)) * TranslucencyVolumeTransitionScale);
    lerpFactor = factors.x * factors.y * factors.z;
}

// UE GetAmbientLightingVectorFromTranslucentLightingVolume다(lerp(outer, inner, f)).
float4 SampleTranslucencyVolumeAmbient(Texture3D<float4> inner, SamplerState innerSampler, Texture3D<float4> outer,
                                       SamplerState outerSampler, float3 innerUv, float3 outerUv, float lerpFactor) {
    const float4 innerLighting = inner.SampleLevel(innerSampler, innerUv, 0.0);
    const float4 outerLighting = outer.SampleLevel(outerSampler, outerUv, 0.0);
    return lerp(outerLighting, innerLighting, lerpFactor);
}

// UE GetDirectionalLightingVectorFromTranslucentLightingVolume다.
float3 SampleTranslucencyVolumeDirectional(Texture3D<float4> inner, SamplerState innerSampler, Texture3D<float4> outer,
                                           SamplerState outerSampler, float3 innerUv, float3 outerUv,
                                           float lerpFactor) {
    const float3 innerVector = inner.SampleLevel(innerSampler, innerUv, 0.0).rgb;
    const float3 outerVector = outer.SampleLevel(outerSampler, outerUv, 0.0).rgb;
    return lerp(outerVector, innerVector, lerpFactor);
}

// UE SHBasisFunction(두 band)다.
float4 TranslucencyVolumeSHBasis(float3 direction) {
    return float4(TranslucencyVolumeSHBand0, -TranslucencyVolumeSHBand1 * direction.y,
                  TranslucencyVolumeSHBand1 * direction.z, -TranslucencyVolumeSHBand1 * direction.x);
}

// UE CalcDiffuseTransferSH다(max(0, cos)^exponent convolution — band 0 2π ÷ (1 + e), band 1 2π ÷ (2 + e)).
float4 TranslucencyVolumeDiffuseTransferSH(float3 normal, float exponent) {
    const float band0 = 2.0 * Pi / (1.0 + exponent);
    const float band1 = 2.0 * Pi / (2.0 + exponent);
    return TranslucencyVolumeSHBasis(normal) * float4(band0, band1, band1, band1);
}

// UE CalcDiffuseTransferSH1다(band 0만).
float TranslucencyVolumeDiffuseTransferSH1(float exponent) {
    return TranslucencyVolumeSHBand0 * (2.0 * Pi / (1.0 + exponent));
}

// UE GetVolumeLightingNonDirectional(확산색 1)다: (ambient SH L0 × 전달, a).
float4 GetTranslucencyVolumeLightingNonDirectional(float4 ambient) {
    return float4(ambient.rgb * TranslucencyVolumeDiffuseTransferSH1(1.0), ambient.a);
}

// UE ReconstructSHCoefficients·GetVolumeLightingDirectional(확산색 1)다: 채널마다 (ambient, directional × 정규화
// ambient 색)과 법선 × 방향 세기의 전달 SH의 내적을 0 아래로 자르고 a는 ambient.a다.
float4 GetTranslucencyVolumeLightingDirectional(float4 ambient, float3 directional, float3 normal,
                                                float directionalIntensity) {
    const float3 normalizedAmbient = ambient.rgb / (Luminance(ambient.rgb) + TranslucencyVolumeLuminanceEpsilon);
    const float4 transfer = TranslucencyVolumeDiffuseTransferSH(normal * directionalIntensity, 1.0);
    const float3 lighting = float3(dot(float4(ambient.r, directional * normalizedAmbient.r), transfer),
                                   dot(float4(ambient.g, directional * normalizedAmbient.g), transfer),
                                   dot(float4(ambient.b, directional * normalizedAmbient.b), transfer));
    return float4(max(float3(0.0, 0.0, 0.0), lighting), ambient.a);
}
