// 노출 적응 한 걸음이다(Docs/Design/Renderer 29.3절 RS6a·51.4.2절 PP1b2, UE PostProcessEyeAdaptation.usf
// EyeAdaptationCommon·PostProcessHistogramCommon.ush ComputeEyeAdaptation). histogram 노출(EyeAdaptation.rsf)과 Basic
// 노출(BasicEyeAdaptation.rsf)이 함께 쓴다. CPU 참조는 Renderer/PostExposure.h EyeAdaptationStep이다.
//
// 노출 보정 커브 배율(EyeAdaptationCurveFactor)과 미터링 mask 가중(ExposureMeterMaskWeight — histogram·Basic, 51.4.2절
// PP1b3)도 여기 있다.
//
// 사용 예:
//   const float curve = EyeAdaptationCurveFactor(CurveLut, average, constants.curve);
//   const float4 exposure = EyeAdaptationAdapt(average, previousScale, constants.luminance, constants.speed,
//                                              constants.control, curve);
#pragma once

#include "/Engine/Private/PostProcess/PostCommon.rsh"

// UE kMiddleGrey와 하한(max(0.0001, …))이다.
static const float EyeAdaptationMiddleGrey = 0.18;
static const float EyeAdaptationMinValue = 0.0001;
// 노출 보정 커브 배율이다(UE EyeAdaptationCommon :175–177 — LUT bilinear·clamp를 Load 둘로, 51.4.6절 PP1f2).
// curve = (texel 배율, texel 치우침, 1 ÷ LuminanceMax, 미터링 mask 있음)이고 lut은 R16Float n × 1(값 2^커브)이다.
// LUT를 쓰지 않으면 렌더러가 흰 1 × 1 LUT와 배율·치우침 0을 묶어 1이다(UE WhiteDummy).
float EyeAdaptationCurveFactor(Texture2D<float4> lut, float average, float4 curve) {
    uint width = 0;
    uint height = 0;
    lut.GetDimensions(width, height);
    const float ev = log2(average / EyeAdaptationMiddleGrey * curve.z);
    const float last = float(max(width, 1u) - 1u);
    const float position = clamp(ev * curve.x + curve.y, 0.0, last);
    const uint index0 = (uint)position;
    const uint index1 = min(index0 + 1, max(width, 1u) - 1u);
    return lerp(lut.Load(int3(int(index0), 0, 0)).x, lut.Load(int3(int(index1), 0, 0)).x, position - float(index0));
}

// 미터링 mask 가중이다(UE AdaptationWeightTexture — mip 0 x 채널을 화면 UV로 bilinear·clamp, px = u × 폭 − 0.5).
float ExposureMeterMaskWeight(Texture2D<float4> mask, float2 uv) {
    uint width = 0;
    uint height = 0;
    mask.GetDimensions(width, height);
    return PostLoadBilinear(mask, float2(float(width), float(height)), uv).x;
}

// average는 평균 장면 휘도, previousScale은 직전 노출 배율(없으면 0 — 1로 본다)이다. luminance =
// (최소 평균, 최대 평균, 보정, 프레임 시간), speed = (올림 속도, 내림 속도, 올림 M, 내림 M), control =
// (지수 전환 거리, 바로 목표, 수동, 이력 있음)이고 curveFactor는 보정 커브 배율(없으면 1 — UE
// MiddleGreyExposureCompensation = 설정 보정 × 커브)이다. 결과는 (노출 배율, 목표 배율, 평균, 보정)이다.
float4 EyeAdaptationAdapt(float average, float previousScale, float4 luminance, float4 speed, float4 control,
                          float curveFactor) {
    const float minAverage = luminance.x;
    const float maxAverage = luminance.y;
    const float compensation = luminance.z * curveFactor;
    const float target = clamp(average, minAverage, maxAverage) / EyeAdaptationMiddleGrey;
    const float old = compensation / (previousScale != 0.0 ? previousScale : 1.0);
    const float logTarget = log2(target);
    const float logOld = log2(old);
    const float logDiff = logTarget - logOld;
    const float adaptSpeed = logDiff > 0.0 ? speed.x : speed.y;
    const float m = logDiff > 0.0 ? speed.z : speed.w;
    const float frameTime = luminance.w;
    const float exponential = logOld + (logTarget - logOld) * (1.0 - exp2(-frameTime * adaptSpeed)) * m;
    const float offset = frameTime * adaptSpeed;
    const float linearStep = logOld < logTarget ? min(logTarget, logOld + offset) : max(logTarget, logOld - offset);
    const float adapted = abs(logDiff) > control.x ? linearStep : exponential;
    const float estimated = control.y != 0.0 ? target : exp2(adapted);
    const float smoothed = clamp(estimated, minAverage / EyeAdaptationMiddleGrey, maxAverage / EyeAdaptationMiddleGrey);
    return float4(compensation / max(EyeAdaptationMinValue, smoothed), compensation / max(EyeAdaptationMinValue, target),
                  average, compensation);
}
