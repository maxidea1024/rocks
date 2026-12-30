// 지역 노출 공용 식이다(Docs/Design/Renderer 51.4.3절 PP1c, UE PostProcessHistogramCommon.ush
// CalculateLogLocalExposure). 상수 블록 LocalExposure(LocalExposureConstants — root constant가 아니라 멤버가 전역
// 이름이다: localExposureContrast (highlight 대비, shadow 대비, detail, blurred blend), localExposureMiddle (middle grey
// 보정, grid UV scale x·y, 방식 — 0 끔·1 Bilateral·2 Fusion, UE LOCAL_EXPOSURE_MODE), localExposureThreshold (highlight·shadow threshold, highlight·shadow 역 범위),
// localExposureGrid (타일 x·y, blurred 폭·높이))를 읽는다. CPU 참조는 Renderer/PostLocalExposure.h다.
//
// 사용 예(평균 지역 노출 — 밑 = 휘도, detail 0):
//   const float middle = LocalExposureLogMiddleGrey(exposure.w);
//   const float logLocal = CalculateLogLocalExposure(base, base, middle, localExposureContrast.x,
//                                                    localExposureContrast.y, 0.0);
#pragma once

#include "/Engine/Generated/RendererShaders/LocalExposureConstants.rsh"

// UE kMiddleGrey다.
static const float LocalExposureMiddleGrey = 0.18;

// 방식 값이다(51.4.4절 PP1d — UE LOCAL_EXPOSURE_MODE_BILATERAL·FUSION).
static const float LocalExposureModeBilateral = 1.0;
static const float LocalExposureModeFusion = 2.0;

// Bilateral 지역 노출이 켜져 있는가다(grid·blurred·평균 지역 노출·bloom setup).
bool LocalExposureEnabled() {
    return abs(localExposureMiddle.w - LocalExposureModeBilateral) < 0.5;
}

// Fusion 지역 노출인가다(51.4.4절 PP1d — tone map만 읽는다).
bool LocalExposureFusionEnabled() {
    return abs(localExposureMiddle.w - LocalExposureModeFusion) < 0.5;
}

// log2(0.18 × 노출 보정 × 지역 노출 middle grey 보정)다(UE MiddleGreyLumValue).
float LocalExposureLogMiddleGrey(float compensation) {
    return log2(LocalExposureMiddleGrey * compensation * localExposureMiddle.x);
}

// 지역 노출 log 배율이다(UE CalculateLogLocalExposure). threshold는 51.4.3절 역 범위 규칙이다: t = saturate((|밑 −
// middle| − threshold) × 역 범위), T = t²(3 − 2t) — 역 범위 0(세기 ≥ 1)이면 T = 0(UE IEEE 1 ÷ 0과 같은 값).
float CalculateLogLocalExposure(float logLuminance, float baseLogLuminance, float logMiddleGrey, float highlightContrast,
                                float shadowContrast, float detailStrength) {
    const float detail = logLuminance - baseLogLuminance;
    float centered = baseLogLuminance - logMiddleGrey;
    const bool highlight = centered > 0.0;
    const float contrast = highlight ? highlightContrast : shadowContrast;
    const float threshold = highlight ? localExposureThreshold.x : localExposureThreshold.y;
    const float rangeInverse = highlight ? localExposureThreshold.z : localExposureThreshold.w;
    const float limited = highlight ? max(0.0, centered - threshold) : min(0.0, centered + threshold);
    const float t = saturate((abs(centered) - threshold) * rangeInverse);
    const float ramp = t * t * (3.0 - 2.0 * t);
    const float offset = (centered - limited) * (1.0 - ramp);
    centered -= offset;
    return logMiddleGrey + offset + centered * contrast + detail * detailStrength - logLuminance;
}
