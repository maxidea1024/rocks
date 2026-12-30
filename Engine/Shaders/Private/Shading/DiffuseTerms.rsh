// 확산 BRDF 항이다(Docs/Design/EngineShaders 4.4절 A04·7.5절). 결과는 BRDF 값(sr⁻¹ — cos 인자를 곱하기
// 전)이고 albedo를 곱한다. cos 인자는 호출자가 [0, 1]로 자른 값이다.
// 근거: Lambert 1760; Burley, "Physically-Based Shading at Disney", SIGGRAPH 2012 Course(Burley 확산);
// Lagarde, de Rousiers, "Moving Frostbite to Physically Based Rendering 3.0", SIGGRAPH 2014 Course 식
// 6(에너지 재정규화 — 반사 항과 더해 1을 넘지 않게); Chan, "Material Advances in Call of Duty: WWII",
// SIGGRAPH 2018 Course(roughness 의존 retro-reflection 확산 — 광택 g와 α² = 2 / (1 + 2^(18g)) 관계,
// 다항식 계수는 그 발표의 식); Barre-Brisebois, Bouchard, "Approximating Translucency for a Fast,
// Cheap and Convincing Subsurface Scattering Look", GDC 2011(wrap 조명); Portsmouth, Kutz, Hill, "EON: A
// Practical Energy-Preserving Rough Diffuse BRDF", JCGT 2025(거친 확산).
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"

// Burley 재정규화 계수다(Lagarde 2014 — roughness 1에서 1/1.51).
static const float BurleyEnergyBiasScale = 0.5;
static const float BurleyRoughEnergyFactor = 1.0 / 1.51;
// Chan 2018 광택 매개 상수다(α² = 2 / (1 + 2^(18g))).
static const float ChanGlossExponentScale = 18.0;

// Lambert: albedo / π다.
float3 DiffuseLambert(float3 albedo) {
    return albedo * InversePi;
}

// 재정규화 Burley 확산이다(Lagarde 2014): fd90 = 0.5·r + 2 LoH² r, 에너지 배율 lerp(1, 1/1.51, r).
float3 DiffuseBurley(float3 albedo, float roughness, float NoV, float NoL, float LoH) {
    const float energyBias = BurleyEnergyBiasScale * roughness;
    const float energyFactor = lerp(1.0, BurleyRoughEnergyFactor, roughness);
    const float fd90 = energyBias + 2.0 * LoH * LoH * roughness;
    const float lightScatter = 1.0 + (fd90 - 1.0) * Pow5(1.0 - NoL);
    const float viewScatter = 1.0 + (fd90 - 1.0) * Pow5(1.0 - NoV);
    return albedo * (lightScatter * viewScatter * energyFactor * InversePi);
}

// Chan 2018 확산이다. roughness가 크면 retro-reflection 항이 생기고 작으면 Burley형 가장자리 감쇠로
// 간다. 발표의 광택 g = log2(2/α² − 1) / 18(α = roughness²)로 두 응답을 섞는다.
float3 DiffuseChan(float3 albedo, float roughness, float NoV, float NoL, float VoH, float NoH) {
    const float alpha2 = max(Pow4(roughness), SmallestSafeDivisor);
    const float gloss = saturate(log2(max(2.0 / alpha2 - 1.0, 1.0)) / ChanGlossExponentScale);
    const float rough = VoH + Pow5(1.0 - VoH);
    const float smoothView = 1.0 - 0.75 * Pow5(1.0 - NoV);
    const float smoothLight = 1.0 - 0.75 * Pow5(1.0 - NoL);
    const float response = lerp(rough, smoothView * smoothLight, saturate(2.2 * gloss - 0.5));
    const float retro = ((34.5 * gloss - 59.0) * gloss + 24.5) * VoH *
                        exp2(-max(73.2 * gloss - 21.2, 8.9) * sqrt(NoH));
    return albedo * ((response + retro) * InversePi);
}

// EON의 상수다: Fujii 항의 정규화 ½ − 2/(3π)와 방향 알베도 일차 근사의 기울기다.
static const float EonShadowingScale = 0.5 - 2.0 / (3.0 * Pi);
static const float EonAlbedoSlope = 0.262048;
// 평균 알베도가 Lambert와 같아지도록 색을 되돌리는 계수다.
static const float EonAlbedoInversion = 0.189468;
// GGX 거칠기 [0, 1]에 맞는 EON 거칠기의 상한이다.
static const float EonGgxRoughnessScale = 0.4;

// 미세면마다 Lambert로 반사하는 거친 확산이다(LayeredSurface 12.1절, UE Diffuse_GGX_Rough). roughness는 GGX
// 거칠기이고 0이면 Lambert다. 백색 표면은 방향마다 받은 빛을 0.7 % 안에서 모두 되돌린다.
float3 DiffuseRough(float3 albedo, float roughness, float NoV, float NoL, float VoH) {
    const float r = roughness * EonGgxRoughnessScale;
    const float cosView = saturate(NoV);
    const float cosLight = saturate(NoL);
    const float cosHalf = saturate(VoH);
    const float3 rho = albedo * (1.0 + (EonAlbedoInversion - EonAlbedoInversion * albedo) * r);
    const float s = 2.0 * cosHalf * cosHalf - 1.0 - cosView * cosLight;
    const float shaping = max(s / max(1.0e-6, max(cosView, cosLight)), s);
    // 1 / (1 + r · EonShadowingScale)의 양 끝을 잇는 직선이다.
    const float normalization = 1.0 - r * (1.0 - 1.0 / (1.0 + EonShadowingScale));
    const float single = normalization * (1.0 + r * shaping);
    const float multiple = 1.0 - normalization * (1.0 + r * EonAlbedoSlope * (1.0 - cosView));
    return rho * ((single + rho * multiple) * InversePi);
}

// wrap 조명 cos 인자 max(0, (n·l + w) / (1 + w)) / (1 + w)다(w ∈ [0, 1] — w = 0이면 Lambert cos). 적분이
// Lambert와 같도록 1 + w로 한 번 더 나눈다.
float WrapLighting(float NoL, float wrap) {
    return saturate((NoL + wrap) / (1.0 + wrap)) / (1.0 + wrap);
}
