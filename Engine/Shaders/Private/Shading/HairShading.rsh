// 고전 Hair shading model(메시·카드)의 BSDF다(Docs/Design/Renderer 32.11절 RS9c — UE HairBsdf.ush HairShading의
// 근사 갈래(HAIR_REFERENCE 0), HairShadingCommon.ush InitHairTransmittanceData 기본값, HairStrandsEnvironmentLightingCommon.ush
// EvaluateEnvHair). N은 hair tangent(GBuffer 법선 — 뿌리 쪽)다. 투과 자료는 기본값 고정(legacy 흡수, separable R,
// backlit 끔, BSDF 값 자름, 다중 산란 Global 1·Local 0·Opaque 1)이다 — 가닥·복합 투과는 범위 밖이다.
//
// 사용 예(직접광 — 투과 몫):
//   terms.transmission = area.falloff * HairShading(shading, area.specularL, V, N, transmissionShadow, 1.0, 0.0);
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Shading/SurfaceShading.rsh"

// UE Hair_F의 굴절률·Hair_g 폭 하한·HairShading 상수(HairBsdf.ush:10–23·277–406)다.
static const float HairIndexOfRefraction = 1.55;
static const float HairMinGaussianWidth = 0.01;
static const float HairMinRoughness = 1.0 / 255.0;
static const float HairShift = 0.035;
static const float HairCosPhiEpsilon = 1e-4;
static const float HairRefractedScaleA = 1.19;
static const float HairRefractedScaleB = 0.36;
static const float HairTransmissionNpScale = -3.65;
static const float HairTransmissionNpBias = -3.98;
static const float HairTrtNpScale = 17.0;
static const float HairTrtNpBias = -16.78;
static const float HairTrtExponent = 0.8;
static const float HairTransmissionHScale = 0.6;
static const float HairTransmissionHCosPhi = 0.8;
// KajiyaKay 다중 산란 근사(HairBsdf.ush:26–44)의 wrap·Kajiya 섞음·휘도 하한이다.
static const float HairKajiyaWrap = 1.0;
static const float HairKajiyaBlend = 0.33;
static const float HairKajiyaMinLuminance = 0.0001;
// EvaluateEnvHair(HairStrandsEnvironmentLightingCommon.ush:72–92)의 면적·배율이다.
static const float HairEnvironmentArea = 0.2;
// UE acosFast(FastMathThirdParty.ush:108–114 — Eberly 1차 다항식)의 기울기다(머티리얼 MaterialAcosFast와 같은 상수).
static const float HairAcosFastSlope = -0.156583;

float HairAcosFast(float inX) {
    const float x = abs(inX);
    float result = HairAcosFastSlope * x + 0.5 * Pi;
    result *= sqrt(1.0 - x);
    return inX >= 0.0 ? result : Pi - result;
}

float HairAsinFast(float x) {
    return 0.5 * Pi - HairAcosFast(x);
}

// UE Hair_g(bClampBSDFValue 참)다.
float HairGaussian(float width, float theta) {
    return exp(-0.5 * Pow2(theta) / (width * width)) / (sqrt(2.0 * Pi) * max(width, HairMinGaussianWidth));
}

// UE Hair_F다.
float HairFresnel(float cosTheta) {
    const float f0 = Pow2((1.0 - HairIndexOfRefraction) / (1.0 + HairIndexOfRefraction));
    return f0 + (1.0 - f0) * Pow5(1.0 - cosTheta);
}

// UE KajiyaKayDiffuseAttenuation이다(metallic = Scatter).
float3 HairKajiyaKayDiffuse(ShadingParameters shading, float3 L, float3 V, float3 N, float shadow) {
    const float kajiya = 1.0 - abs(dot(N, L));
    const float3 fakeNormal = normalize(V - N * dot(V, N));
    const float NoL = saturate((dot(fakeNormal, L) + HairKajiyaWrap) / Pow2(1.0 + HairKajiyaWrap));
    const float scatter = (1.0 / Pi) * lerp(NoL, kajiya, HairKajiyaBlend) * shading.metallic;
    const float luminance = Luminance(shading.baseColor);
    const float3 baseOverLuminance = abs(shading.baseColor / max(luminance, HairKajiyaMinLuminance));
    const float3 tint = shadow < 1.0 ? pow(baseOverLuminance, 1.0 - shadow) : float3(1.0, 1.0, 1.0);
    return sqrt(abs(shading.baseColor)) * scatter * tint;
}

// UE HairShading(근사 갈래 — 투과 자료 기본값, Random 쓰지 않음)다. shadow는 SSS 그림자(TransmissionShadow), backlit은 입력
// Backlit(직접광 HAIR_BSDF_BACKLIT 1, sky 0 — 투과 자료가 backlit을 끄므로 D.z는 쓰지 않는다), area는 lobe 폭 더함이다.
float3 HairShading(ShadingParameters shading, float3 L, float3 V, float3 N, float shadow, float backlit, float area) {
    const float roughness = clamp(shading.roughness, HairMinRoughness, 1.0);
    const float VoL = dot(V, L);
    const float sinThetaL = clamp(dot(N, L), -1.0, 1.0);
    const float sinThetaV = clamp(dot(N, V), -1.0, 1.0);
    const float cosThetaD = cos(0.5 * abs(HairAsinFast(sinThetaV) - HairAsinFast(sinThetaL)));
    const float3 Lp = L - sinThetaL * N;
    const float3 Vp = V - sinThetaV * N;
    const float cosPhi = dot(Lp, Vp) * rsqrt(dot(Lp, Lp) * dot(Vp, Vp) + HairCosPhiEpsilon);
    const float cosHalfPhi = sqrt(saturate(0.5 + 0.5 * cosPhi));
    const float refracted = HairRefractedScaleA / cosThetaD + HairRefractedScaleB * cosThetaD;
    const float alpha[3] = {-HairShift * 2.0, HairShift, HairShift * 4.0};
    const float roughness2 = Pow2(roughness);
    const float width[3] = {area + roughness2, area + roughness2 / 2.0, area + roughness2 * 2.0};

    // R(separable R — 폭 × √2 cos(φ/2))다.
    const float sa = sin(alpha[0]);
    const float ca = cos(alpha[0]);
    const float shiftR = 2.0 * sa * (ca * cosHalfPhi * sqrt(1.0 - sinThetaV * sinThetaV) + sa * sinThetaV);
    const float mpR = HairGaussian(width[0] * sqrt(2.0) * cosHalfPhi, sinThetaL + sinThetaV - shiftR);
    const float npR = 0.25 * cosHalfPhi;
    const float fpR = HairFresnel(sqrt(saturate(0.5 + 0.5 * VoL)));
    float3 S = mpR * npR * fpR * (shading.specular * 2.0) * lerp(1.0, backlit, saturate(-VoL));

    // TT(legacy 흡수)다.
    const float mpTt = HairGaussian(width[1], sinThetaL + sinThetaV - alpha[1]);
    const float a = 1.0 / refracted;
    const float h = cosHalfPhi * (1.0 + a * (HairTransmissionHScale - HairTransmissionHCosPhi * cosPhi));
    const float fTt = HairFresnel(cosThetaD * sqrt(saturate(1.0 - h * h)));
    const float fpTt = Pow2(1.0 - fTt);
    const float3 tpTt = pow(abs(shading.baseColor), 0.5 * sqrt(1.0 - Pow2(h * a)) / cosThetaD);
    const float npTt = exp(HairTransmissionNpScale * cosPhi + HairTransmissionNpBias);
    S += mpTt * npTt * fpTt * tpTt * backlit;

    // TRT다.
    const float mpTrt = HairGaussian(width[2], sinThetaL + sinThetaV - alpha[2]);
    const float fTrt = HairFresnel(cosThetaD * 0.5);
    const float fpTrt = Pow2(1.0 - fTrt) * fTrt;
    const float3 tpTrt = pow(abs(shading.baseColor), HairTrtExponent / cosThetaD);
    const float npTrt = exp(HairTrtNpScale * cosPhi + HairTrtNpBias);
    S += mpTrt * npTrt * fpTrt * tpTrt;

    // 다중 산란(Global 1·Local 0·Opaque 1 — S 그대로)과 KajiyaKay다.
    S += HairKajiyaKayDiffuse(shading, L, V, N, shadow);
    return max(S, float3(0.0, 0.0, 0.0));
}

// UE EvaluateEnvHair다: 가상 반사 방향 L = normalize(V − N(V·N))의 BSDF로 sky 확산 색을 정한다(Shadow 1, Backlit 0, Area 0.2,
// 2π 배, 1로 자름). lookupDirection은 SH 조회 방향(L)이다.
float3 HairEnvDiffuseColor(ShadingParameters shading, float3 V, float3 N, out float3 lookupDirection) {
    lookupDirection = normalize(V - N * dot(V, N));
    return min(float3(1.0, 1.0, 1.0), 2.0 * Pi * HairShading(shading, lookupDirection, V, N, 1.0, 0.0, HairEnvironmentArea));
}
