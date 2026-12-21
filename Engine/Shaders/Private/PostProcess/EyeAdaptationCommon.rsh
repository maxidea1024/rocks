// 노출 적응 한 걸음이다(Docs/Design/Renderer 29.3절 RS6a·51.4.2절 PP1b2, UE PostProcessEyeAdaptation.usf
// EyeAdaptationCommon·PostProcessHistogramCommon.ush ComputeEyeAdaptation). histogram 노출(EyeAdaptation.rsf)과 Basic
// 노출(BasicEyeAdaptation.rsf)이 함께 쓴다. CPU 참조는 Renderer/PostExposure.h EyeAdaptationStep이다.
//
// 사용 예:
//   const float4 exposure = EyeAdaptationAdapt(average, previousScale, constants.luminance, constants.speed,
//                                              constants.control);
#pragma once

// UE kMiddleGrey와 하한(max(0.0001, …))이다.
static const float EyeAdaptationMiddleGrey = 0.18;
static const float EyeAdaptationMinValue = 0.0001;

// average는 평균 장면 휘도, previousScale은 직전 노출 배율(없으면 0 — 1로 본다)이다. luminance =
// (최소 평균, 최대 평균, 보정, 프레임 시간), speed = (올림 속도, 내림 속도, 올림 M, 내림 M), control =
// (지수 전환 거리, 바로 목표, 수동, 이력 있음)이다. 결과는 (노출 배율, 목표 배율, 평균, 보정)이다.
float4 EyeAdaptationAdapt(float average, float previousScale, float4 luminance, float4 speed, float4 control) {
    const float minAverage = luminance.x;
    const float maxAverage = luminance.y;
    const float compensation = luminance.z;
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
