// exposure fusion 지역 노출 공용 식이다(Docs/Design/Renderer 51.4.4절 PP1d, UE PostProcessHistogramCommon.ush
// ExposureFusionTonemap·ExposureFusionInverseTonemap·CalculateFusionLocalExposure — EXPOSURE_FUSION_USE_FILM_TONEMAP 1).
// 상수 블록에 기대지 않으므로 setup CS와 tone map이 같이 include한다. CPU 참조는 Programs/Sandbox CpuDisplayColor.h
// FilmToneMapAP1·FilmToneMapInverseSrgb다.
//
// 사용 예(tone map — luminance는 max(dot(장면 ÷ preExposure × 노출, 가중), LuminanceMin)):
//   localExposure = ExposureFusionLocalExposure(luminance, ExposureFusion.Load(int3(local, 0)).x);
#pragma once

#include "/Engine/Private/Color/FilmicToneCurve.rsh"

// UE ExposureWeight Sigma다.
static const float ExposureFusionWeightSigma = 0.2;

// UE ExposureFusionTonemap: sqrt(FilmToneMap(휘도).r)이다.
float ExposureFusionTonemap(float luminance, RocksFilmicParameters film) {
    return sqrt(RocksFilmToneMap(float3(luminance, luminance, luminance), film).r);
}

// UE ExposureFusionInverseTonemap: FilmToneMapInverse(값²).r이다.
float ExposureFusionInverseTonemap(float tonemapped) {
    const float squared = tonemapped * tonemapped;
    return RocksFilmToneMapInverse(float3(squared, squared, squared)).r;
}

// UE ExposureWeight: exp2(−(값 − 목표)² ÷ (2 × 0.2²))다.
float ExposureFusionWeight(float value, float target) {
    const float offset = value - target;
    return exp2(-offset * offset / (2.0 * ExposureFusionWeightSigma * ExposureFusionWeightSigma));
}

// UE CalculateFusionLocalExposure: 역 tone map(min(fusion, 1)) ÷ 노출 휘도다.
float ExposureFusionLocalExposure(float luminance, float fusion) {
    return ExposureFusionInverseTonemap(min(fusion, 1.0)) / luminance;
}
