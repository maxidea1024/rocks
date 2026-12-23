// 밝기 구간마다의 색 보정이다(Docs/Design/Renderer 51.8.3절 PP5a, UE PostProcessCombineLUTs.usf ColorCorrectAll). 색은
// 선형 AP1이고 값은 전체 보정을 곱한 뒤다(C++ CombineColorGrades).
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"

// 대비의 기준이 되는 회색이다.
static const float ColorGradeGrey = 0.18;

struct ColorGrade {
    float3 saturation;
    float3 contrast;
    float3 inverseGamma;
    float3 gain;
    float3 offset;
};

// 0의 거듭제곱은 지수와 상관없이 0이다.
float3 ColorGradePow(float3 base, float3 exponent) {
    return float3(PowPositive(base.x, exponent.x), PowPositive(base.y, exponent.y), PowPositive(base.z, exponent.z));
}

float3 ApplyColorGrade(float3 color, ColorGrade grade) {
    const float luminance = dot(color, AP1LuminanceWeights);
    float3 graded = max(lerp(float3(luminance, luminance, luminance), color, grade.saturation), 0.0);
    graded = ColorGradePow(graded / ColorGradeGrey, grade.contrast) * ColorGradeGrey;
    graded = ColorGradePow(graded, grade.inverseGamma);
    return graded * grade.gain + grade.offset;
}

float ColorGradeSmooth(float t) {
    const float clamped = saturate(t);
    return clamped * clamped * (3.0 - 2.0 * clamped);
}

// range는 (1 ÷ 어두운 구간의 끝, 밝은 구간의 시작, 1 ÷ 밝은 구간의 폭)이다.
float3 ApplyColorGrades(float3 color, ColorGrade shadows, ColorGrade midtones, ColorGrade highlights, float3 range) {
    const float luminance = dot(color, AP1LuminanceWeights);
    const float shadowWeight = 1.0 - ColorGradeSmooth(luminance * range.x);
    const float highlightWeight = ColorGradeSmooth((luminance - range.y) * range.z);
    return ApplyColorGrade(color, shadows) * shadowWeight +
           ApplyColorGrade(color, midtones) * (1.0 - shadowWeight - highlightWeight) +
           ApplyColorGrade(color, highlights) * highlightWeight;
}
