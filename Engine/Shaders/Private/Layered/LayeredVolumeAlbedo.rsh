// 두께 1 m 등방 산란 slab의 방향 알베도 근사다(Docs/Design/LayeredSurface 8.7절 — UE ParticipatingMediaCommon.ush
// IsotropicMediumSlab*DirectionalAlbedoALU). 단일·다중 산란을 합친 값이고 시선·광원 각과 무관하다.
#pragma once

#include "/Engine/Private/Math/ScalarMath.rsh"

// 맞춘 범위는 색 0.1–1, 평균 자유 경로(MFP) 0.01–20 m다. 그 밖은 0으로 줄인다.
static const float LayeredVolumeMinimumMfp = 0.01;
static const float LayeredVolumeFitDarkColor = 0.1;
static const float LayeredVolumeFadeStartMfp = 20.0;
static const float LayeredVolumeFadeEndMfp = 1000.0;

float3 LayeredVolumeAlbedoRange(float3 dark, float3 white, float3 albedo, float3 mfp) {
    const float3 blend = (albedo - LayeredVolumeFitDarkColor) / (1.0 - LayeredVolumeFitDarkColor);
    const float3 colorFade = saturate(albedo / LayeredVolumeFitDarkColor);
    const float3 mfpFade = saturate(1.0 - (mfp - LayeredVolumeFadeStartMfp) /
                                              (LayeredVolumeFadeEndMfp - LayeredVolumeFadeStartMfp));
    return max(lerp(dark, white, blend), float3(0.0, 0.0, 0.0)) * colorFade * mfpFade;
}

// 방향광·점광원 하나의 BRDF 값(1/sr — 부르는 쪽이 cos을 곱한다)이다. meanFreePath는 미터다.
float3 LayeredVolumePunctualAlbedo(float3 albedo, float3 meanFreePath) {
    const float3 mfp = max(meanFreePath, LayeredVolumeMinimumMfp);
    const float3 white = 0.0855674 / (0.237742 + mfp + (0.0310849 - mfp) / (1.95492 * mfp + 2.07238));
    // 1.17902^(−4.33046 / mfp)다.
    const float3 falloff = exp(log(1.17902) * -4.33046 / mfp);
    const float3 dark = 0.0167964 / (0.541037 * (falloff * (mfp - 0.294969)) + 0.797592);
    return LayeredVolumeAlbedoRange(dark, white, albedo, mfp);
}

// 균일한 환경광의 반사율이다. meanFreePath는 미터다.
float3 LayeredVolumeEnvironmentAlbedo(float3 albedo, float3 meanFreePath) {
    const float3 mfp = max(meanFreePath, LayeredVolumeMinimumMfp);
    const float3 white = 0.00231881 + 0.51379 / (exp(log(mfp) * 1.03577) + 0.510465);
    const float3 dark = 0.189167 / (1.55597 + mfp + exp(log(0.182843) * (0.0666775 + mfp)));
    return LayeredVolumeAlbedoRange(dark, white, albedo, mfp);
}
