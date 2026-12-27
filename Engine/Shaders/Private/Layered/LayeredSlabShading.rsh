// slab closure의 직접광 반응이다(Docs/Design/LayeredSurface 8.7절 — UE SubstrateEvaluation.ush
// SubstrateEvaluateBSDFCommon). Lighting/DirectLighting.rsh가 LAYERED_SLAB_SHADING일 때 자기 문맥 함수 뒤에서 넣는다.
// ShadingParameters::slab이 F90·이방성·흐린 광택·얇은 부피·fuzz·위층 투과를 준다. clear coat·wrap·산란 profile의 식은
// GBuffer 모델의 것을 그대로 쓴다.
#pragma once

#include "/Engine/Private/Common/HenyeyGreenstein.rsh"
#include "/Engine/Private/Layered/LayeredFuzz.rsh"
#include "/Engine/Private/Layered/LayeredGlint.rsh"
#include "/Engine/Private/Layered/LayeredOperators.rsh"
#include "/Engine/Private/Layered/LayeredSpecularProfile.rsh"
#include "/Engine/Private/Layered/LayeredVolumeAlbedo.rsh"
#include "/Engine/Private/Shading/SubsurfacePerPixel.rsh"

// F0가 2 %보다 작으면 F90을 줄인다(UE F0RGBToMicroOcclusion).
static const float LayeredF90OcclusionScale = 50.0;
// 이방성 축마다의 α 하한이다.
static const float LayeredMinimumAxisAlpha = 0.001;
// 위층의 굴절률과 투과 색 하한, 광원 cos 하한이다.
static const float LayeredAboveInverseIor = 1.0 / 1.5;
static const float LayeredMinimumAboveTransmittance = 1.0e-4;
static const float LayeredMinimumAboveNoL = 1.0e-3;
// 구 광원이 글린트가 보는 lobe를 넓히는 비율이다(ForwardEnergyNormalization과 같다).
static const float LayeredGlintSphereWidening = 0.25;

float3 LayeredSlabF90(LayeredSlab slab) {
    const float largest = max(slab.f0.r, max(slab.f0.g, slab.f0.b));
    return slab.f90 * saturate(LayeredF90OcclusionScale * largest);
}

float3 LayeredFresnel(float3 f0, float3 f90, float VoH) {
    const float fc = Pow5(1.0 - VoH);
    return f90 * fc + (1.0 - fc) * f0;
}

// 이방성 축 둘의 α다.
float2 LayeredAxisAlpha(float roughness, float anisotropy) {
    const float alpha = Pow2(roughness);
    return max(float2(alpha * (1.0 + anisotropy), alpha * (1.0 - anisotropy)), LayeredMinimumAxisAlpha);
}

// 이방성 GGX의 분포다. halfVector는 축 둘과 법선의 성분으로 잰다.
float LayeredAnisotropicDistribution(float2 alpha, float3 halfVector) {
    const float a2 = alpha.x * alpha.y;
    const float3 scaledHalf = float3(alpha.y * halfVector.x, alpha.x * halfVector.y, a2 * saturate(halfVector.z));
    return InversePi * a2 * Pow2(a2 / max(dot(scaledHalf, scaledHalf), 1.0e-12));
}

// 이방성 GGX의 D·V다. 구 광원의 넓이는 넣지 않는다(UE와 같다).
float LayeredAnisotropicGgx(float roughness, float anisotropy, float3 N, float3 tangent, float3 V, float3 L,
                            float NoL) {
    const float3 X = normalize(tangent - N * dot(N, tangent));
    const float3 Y = cross(N, X);
    const float3 H = normalize(V + L);
    const float2 alpha = LayeredAxisAlpha(roughness, anisotropy);
    const float distribution = LayeredAnisotropicDistribution(alpha, float3(dot(X, H), dot(Y, H), dot(N, H)));
    const float NoV = saturate(abs(dot(N, V)) + 1.0e-5);
    const float visibilityV = NoL * length(float3(alpha.x * dot(X, V), alpha.y * dot(Y, V), NoV));
    const float visibilityL = NoV * length(float3(alpha.x * dot(X, L), alpha.y * dot(Y, L), NoL));
    return distribution * 0.5 / max(visibilityV + visibilityL, 1.0e-6);
}

// GGX lobe에 곱하는 글린트 비율이다(12.2절). alpha는 lobe의 α, L은 광원의 대표 방향이다. 글린트가 없으면 1이다.
float LayeredGlintFactor(LayeredSlab slab, float alpha, float sphereSinAlpha, float3 N, float3 V, float3 L) {
    float factor = 1.0;
#if LAYERED_SURFACE_GLINT
    [branch]
    if (HasLayeredState(slab.state, LayeredStateGlint)) {
        const float3 H = normalize(V + L);
        float3 tangent = float3(1.0, 0.0, 0.0);
        float3 bitangent = float3(0.0, 1.0, 0.0);
        BuildOrthonormalBasis(N, tangent, bitangent);
        const float width = saturate(alpha + LayeredGlintSphereWidening * sphereSinAlpha);
        const float a2 = Pow2(width);
        const float NoH = saturate(dot(N, H));
        // D(h) ÷ D(n)이다.
        const float lobeRatio = Pow2(a2 / max(1.0 - NoH * NoH * (1.0 - a2), 1.0e-12));
        factor = LayeredGlintRatio(slab.glintDensity, slab.glintUv, slab.glintUvDx, slab.glintUvDy,
                                   float2(dot(tangent, H), dot(bitangent, H)), width, lobeRatio);
    }
#endif
    return factor;
}

// GGX lobe 하나다(× 조도). 구 광원 각은 area를 만든 거칠기 몫을 이 lobe의 것으로 바꾼다.
float3 LayeredGgxLobe(ShadingParameters shading, float roughness, float3 N, float3 V, ForwardAreaLight area) {
    const LayeredSlab slab = shading.slab;
    const float3 f90 = LayeredSlabF90(slab);
    float alpha = Pow2(roughness);
    float sphereSinAlpha = 0.0;
    float3 lobe = float3(0.0, 0.0, 0.0);
    if (area.isRect) {
        // 사각형 적분은 등방만 있다(UE와 같다).
        lobe = RectGgxApproxLtcF90(max(roughness, RectLightMinRoughness), slab.f0, f90, N, V, area.rect);
    } else {
        ForwardAreaLight lobeArea = area;
        const float compensation = 1.0 - Pow2(shading.roughness);
        lobeArea.sphereSinAlpha =
            compensation > 0.0 ? saturate(area.sphereSinAlpha * (1.0 - Pow2(roughness)) / compensation) : 0.0;
        ForwardBxDFContext context = InitForwardBxDFContext(N, V, area.specularL);
        const float weight = area.falloff * area.NoL;
        if (HasLayeredState(slab.state, LayeredStateAnisotropy)) {
            lobe = weight * LayeredFresnel(slab.f0, f90, context.VoH) *
                   LayeredAnisotropicGgx(roughness, slab.anisotropy, N, shading.tangent, V, area.specularL, area.NoL);
            // 두 축의 기하 평균이다.
            alpha *= sqrt(saturate(1.0 - Pow2(slab.anisotropy)));
        } else {
            ForwardSphereMaxNoH(context, lobeArea.sphereSinAlpha, true);
            context.NoV = saturate(abs(context.NoV) + 1.0e-5);
            float a2 = Pow4(roughness);
            const float energy = ForwardEnergyNormalization(a2, context.VoH, lobeArea);
            const float distribution = ForwardDistributionGgx(a2, context.NoH) * energy;
            const float visibility = ForwardVisibilitySmithJointApprox(a2, context.NoV, area.NoL);
            lobe = (weight * distribution * visibility) * LayeredFresnel(slab.f0, f90, context.VoH);
            sphereSinAlpha = lobeArea.sphereSinAlpha;
        }
    }

    return lobe * LayeredGlintFactor(slab, max(alpha, LayeredMinimumAxisAlpha), sphereSinAlpha, N, V, area.specularL);
}

// 바닥 lobe다: 확산(또는 얇은 부피)과 GGX, 흐린 광택이다. ForwardDefaultLitBxDF가 부른다.
void LayeredSlabBxDF(ShadingParameters shading, float3 N, float3 V, ForwardAreaLight area, out float3 diffuse,
                     out float3 specular) {
    diffuse = float3(0.0, 0.0, 0.0);
    specular = float3(0.0, 0.0, 0.0);
    if (area.NoL > 0.0) {
        const LayeredSlab slab = shading.slab;
        const float weight = area.falloff * area.NoL;
        diffuse = ForwardDiffuse(shading.diffuseColor, shading.roughness, InitForwardBxDFContext(N, V, area.specularL),
                                 area);
        if (LayeredScatterKind(slab.state) == LayeredScatterSimpleVolume) {
            // 등방으로 잰 알베도에 위상 함수의 방향성만 곱한다.
            const float3 meanFreePath = slab.meanFreePath * LayeredCentimeterToMeter;
            const float phase = HenyeyGreensteinPhase(slab.phaseAnisotropy, dot(V, area.specularL)) * (4.0 * Pi);
            diffuse = lerp(diffuse, phase * LayeredVolumePunctualAlbedo(shading.diffuseColor, meanFreePath),
                           LayeredVolumeBlend(meanFreePath));
        }

        diffuse *= weight;
        const bool haze =
            HasLayeredState(slab.state, LayeredStateHaze) && !slab.simpleClearCoat && slab.hazeWeight > 0.0;
        const float hazeWeight = haze ? slab.hazeWeight : 0.0;
        // 두 lobe를 한 호출 자리에서 평가한다(FXC는 호출마다 사각형 적분을 펼친다).
        [loop]
        for (uint lobeIndex = 0u; lobeIndex < (haze ? 2u : 1u); ++lobeIndex) {
            const bool second = lobeIndex == 1u;
            const float roughness = second ? max(slab.hazeRoughness, MinimumGgxRoughness) : shading.roughness;
            specular += LayeredGgxLobe(shading, roughness, N, V, area) * (second ? hazeWeight : 1.0 - hazeWeight);
        }
    }
}

// MFP로 산란하는 slab의 투과 값이다(11.1절 — UE GetSubstrateSubsurfaceTransmissionProfileParams).
SubsurfaceTransmissionParams LayeredScatterTransmissionParams(LayeredSlab slab) {
    const float reflectance = sqrt(saturate(slab.f0.g));
    SubsurfaceTransmissionParams params;
    params.extinctionScale = SubsurfacePerPixelExtinction(slab.meanFreePath);
    params.normalScale = SubsurfacePerPixelNormalScale;
    params.scatteringDistribution = slab.phaseAnisotropy;
    params.oneOverIor = (1.0 - reflectance) / (1.0 + reflectance);
    return params;
}

// 물체 뒤에서 들어온 빛이다(광원 색과 그림자를 곱하기 전). encodedOpticalDepth는 그림자 지도에서 구한 광학 깊이의
// 부호다.
float3 LayeredScatterTransmission(ShadingParameters shading, SubsurfaceTransmissionParams params, float3 N, float3 V,
                                  ForwardAreaLight area, float encodedOpticalDepth) {
    const LayeredSlab slab = shading.slab;
    const float opticalDepth = (1.0 - encodedOpticalDepth) * SubsurfaceMaxTransmissionProfileDistance;
    const float3 transmittance =
        SubsurfacePerPixelTransmittance(slab.meanFreePath, slab.diffuseAlbedo, opticalDepth);
    const float3 refractedV = refract(V, -N, params.oneOverIor);
    const float phase = HenyeyGreensteinPhase(params.scatteringDistribution, dot(area.diffuseL, refractedV));
    return shading.diffuseColor * transmittance * (area.falloff * phase);
}

// 광원 쪽으로 위층을 지나는 빛의 비율이다. 시선 쪽 비율은 closure 무게(slab.weight)에 들어 있다. 법선 방향 투과 T를
// 경로 길이 1 ÷ cos만큼 거듭제곱하고, 위층이 덮은 만큼만 적용한다.
float3 LayeredTransmittanceTowardLight(LayeredSlab slab, float3 N, float3 L) {
    float3 transmittance = float3(1.0, 1.0, 1.0);
    if (HasLayeredState(slab.state, LayeredStateTransmittanceAbove)) {
        const float eta = lerp(1.0, LayeredAboveInverseIor, slab.coverageAbove);
        const float NoL = saturate(dot(N, L));
        const float refractedNoL = sqrt(saturate(1.0 - eta * eta * (1.0 - NoL * NoL)));
        const float3 above = max(slab.transmittanceAbove, LayeredMinimumAboveTransmittance);
        const float3 alongLight = exp(log(above) / max(refractedNoL, LayeredMinimumAboveNoL));
        transmittance = lerp(float3(1.0, 1.0, 1.0), alongLight, slab.coverageAbove);
    }

    return transmittance;
}

// specular profile, fuzz 층, 위층 투과를 결과에 얹는다. 산란 종류와 무관하게 마지막에 한 번 부른다.
void ApplyLayeredSlabCover(ShadingParameters shading, float3 N, float3 V, ForwardAreaLight area,
                           inout float3 diffuse, inout float3 specular, inout float3 transmission) {
    const LayeredSlab slab = shading.slab;
#if LAYERED_SURFACE_SPECULAR_PROFILE
    specular *= LayeredSpecularProfileLight(slab, N, V, area.specularL);
#endif
    if (HasLayeredState(slab.state, LayeredStateFuzz)) {
        const float NoV = saturate(abs(dot(N, V)) + 1.0e-5);
        const float below = LayeredFuzzTransmission(slab.fuzzRoughness, slab.fuzzAmount, NoV);
        diffuse *= below;
        specular *= below;
        transmission *= below;
        const float NoH = saturate(dot(N, normalize(V + area.diffuseL)));
        const float lobe = LayeredFuzzLobe(slab.fuzzRoughness, NoH, NoV, area.NoL);
        specular += (area.falloff * area.NoL * slab.fuzzAmount * lobe) * slab.fuzzColor * area.falloffColor;
    }

    const float3 above = LayeredTransmittanceTowardLight(slab, N, area.diffuseL);
    diffuse *= above;
    specular *= above;
    transmission *= above;
}
