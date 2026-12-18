#pragma once

#include "PlumeFunctionBench.h"

// 색 라이브러리 함수 기대값이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.17-InitializeParticle.ko.md "PU4f2d2" 식, 그래프·코드 노드 차례 — sin·cos는 probe bit).
// 색 함수 시험과 Initialize Particle 시험이 같이 쓴다.
namespace rocks::plume_cook_test {

inline constexpr usize ColorChannels = 4;
// 한 바퀴의 도(degree)다(Hue 입력·출력은 바퀴의 비율 — 그래프 리터럴 360).
inline constexpr float ColorFullTurnDegrees = 360.0f;
// Hue Shift 코드 노드의 π·180 리터럴이다(UE Custom HLSL `h*3.1415927/180`).
inline constexpr float ColorCodePi = 3.1415927f;
inline constexpr float ColorCodeHalfTurn = 180.0f;
// RGBToHSV Hue 식의 60도 구간과 G·B 구간 시작이다(UE Custom HLSL 리터럴).
inline constexpr float ColorSectorDegrees = 60.0f;
inline constexpr float ColorGreenStartDegrees = 120.0f;
inline constexpr float ColorBlueStartDegrees = 240.0f;
// HueToRGB 코드 노드의 6구간이다.
inline constexpr float ColorHueSectors = 6.0f;
// float 부호 bit를 지우는 mask다.
inline constexpr uint32 ColorSignClearMask = 0x7FFFFFFFu;
inline constexpr usize ColorRgbChannels = 3;

// Hue Shift 코드 노드의 YIQ 행렬 계수다: [출력 성분][입력 성분] = (v 계수, vscos 계수, vssin 계수).
// 부호는 ColorHueShiftSigns가 정한다(코드의 뺄셈은 뺄셈으로 계산한다).
inline constexpr float ColorHueShiftTerms[ColorRgbChannels][ColorRgbChannels][3] = {
    {{0.299f, 0.701f, 0.168f}, {0.587f, 0.587f, 0.330f}, {0.114f, 0.114f, 0.497f}},
    {{0.299f, 0.299f, 0.328f}, {0.587f, 0.413f, 0.035f}, {0.114f, 0.114f, 0.292f}},
    {{0.299f, 0.300f, 1.25f}, {0.587f, 0.588f, 1.05f}, {0.114f, 0.886f, 0.203f}},
};
// [출력 성분][입력 성분] = (vscos 항이 뺄셈인가, vssin 항이 뺄셈인가).
inline constexpr bool ColorHueShiftSigns[ColorRgbChannels][ColorRgbChannels][2] = {
    {{false, false}, {true, false}, {true, true}},
    {{true, true}, {false, false}, {true, false}},
    {{true, false}, {true, true}, {false, true}},
};

// 선형 색(R·G·B·A)이다.
struct ColorValue {
    float v[ColorChannels] = {};
};

// VM `fmod`다(7.12절: |b| ≤ 1e−8이면 0, 아니면 a − b × trunc(a ÷ b)).
inline float VmFmod(float a, float b) noexcept {
    const float magnitude = b < 0.0f ? -b : b;
    if (!(VmGuardEpsilon < magnitude)) {
        return 0.0f;
    }

    const float quotient = platform::PlatformMath::Trunc(a / b);
    const float product = b * quotient;
    return a - product;
}

// VM `abs`다(부호 bit 지우기).
inline float VmAbs(float value) noexcept {
    return platform::BitCast<float>(platform::BitCast<uint32>(value) & ColorSignClearMask);
}

// Hue Shift Linear Color 기대값이다: h = Hue × 360, s = max(Saturation, 0), v = max(Value, 0),
// 코드 노드의 YIQ 회전(식마다 왼쪽부터 — 곱·더하기 반올림은 연산마다).
inline ColorValue HueShiftOf(const ColorValue& color, float hue, float saturation, float value,
                             FunctionProbes& probes) noexcept {
    const float h = hue * ColorFullTurnDegrees;
    const float s = VmMax(saturation, 0.0f);
    const float v = VmMax(value, 0.0f);
    const float angle = VmDiv(h * ColorCodePi, ColorCodeHalfTurn);
    const float vs = v * s;
    const float vscos = vs * probes.CosineRadians(angle);
    const float vssin = vs * probes.SineRadians(angle);
    ColorValue out;
    for (usize channel = 0; channel < ColorRgbChannels; ++channel) {
        float sum = 0.0f;
        for (usize input = 0; input < ColorRgbChannels; ++input) {
            const float* term = ColorHueShiftTerms[channel][input];
            const bool* subtract = ColorHueShiftSigns[channel][input];
            const float base = term[0] * v;
            const float cosine = term[1] * vscos;
            const float sine = term[2] * vssin;
            const float first = subtract[0] ? base - cosine : base + cosine;
            const float factor = subtract[1] ? first - sine : first + sine;
            const float product = factor * color.v[input];
            sum = input == 0 ? product : sum + product;
        }

        out.v[channel] = sum;
    }

    out.v[3] = color.v[3];
    return out;
}

// RGBToHSV 2.0 기대값이다: (Hue, Saturation, Value, Alpha) — Hue는 바퀴의 비율.
inline ColorValue RgbToHsvOf(const ColorValue& color) noexcept {
    const float r = color.v[0];
    const float g = color.v[1];
    const float b = color.v[2];
    const float maximum = VmMax(VmMax(r, g), b);
    const float minimum = VmMin(VmMin(r, g), b);
    const float range = maximum - minimum;
    // 세 Hue 식은 모두 계산된다(Select가 모든 경우를 낮춘다 — Δ = 0이면 VM 나눗셈 0).
    const float fromR = VmFmod(VmDiv(g - b, range) * ColorSectorDegrees + ColorFullTurnDegrees,
                               ColorFullTurnDegrees);
    const float fromG = VmDiv(b - r, range) * ColorSectorDegrees + ColorGreenStartDegrees;
    const float fromB = VmDiv(r - g, range) * ColorSectorDegrees + ColorBlueStartDegrees;
    const float pickB = maximum == b ? fromB : 0.0f;
    const float pickG = maximum == g ? fromG : pickB;
    const float pickR = maximum == r ? fromR : pickG;
    const bool gray = range == 0.0f;
    const float hue = gray ? 0.0f : pickR;
    const float saturation = gray ? 0.0f : VmDiv(range, maximum);
    ColorValue out;
    out.v[0] = VmDiv(hue, ColorFullTurnDegrees);
    out.v[1] = saturation;
    out.v[2] = maximum;
    out.v[3] = color.v[3];
    return out;
}

// HSVToRGB 2.0 기대값이다(hsv는 Use Input이 고른 (Hue, Saturation, Value, Alpha)): HueToRGB 코드,
// ((코드 − 1) × S + 1) × V.
inline ColorValue HsvToRgbOf(const ColorValue& hsv) noexcept {
    const float scaled = hsv.v[0] * ColorHueSectors;
    const float raw[ColorRgbChannels] = {VmAbs(scaled - 3.0f) - 1.0f, 2.0f - VmAbs(scaled - 2.0f),
                                         2.0f - VmAbs(scaled - 4.0f)};
    ColorValue out;
    for (usize channel = 0; channel < ColorRgbChannels; ++channel) {
        const float saturated = VmClamp(raw[channel], 0.0f, 1.0f);
        const float centered = saturated - 1.0f;
        const float scaledBySaturation = centered * hsv.v[1];
        const float lifted = scaledBySaturation + 1.0f;
        out.v[channel] = lifted * hsv.v[2];
    }

    out.v[3] = hsv.v[3];
    return out;
}

} // namespace rocks::plume_cook_test
