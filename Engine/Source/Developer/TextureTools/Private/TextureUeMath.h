#pragma once

#include <Base/Types.h>
#include <DeterministicMath/DeterministicMath.h>

#include <math.h>

// UE FMath::Pow(float)(= C powf)와 같은 특수값 규칙의 결정적 Pow다(Docs/Design/AssetSystem 12.18
// TP2b 착수 세부). 텍스처 보정(TextureBuildAdjust.cpp)과 golden probe 기준 판
// (Tools/TextureProcessingProbe/ProbeShim.h)이 이 헤더 하나를 같이 쓴다 — 그래서 TextureTools 타입
// 없이 Base 타입·DeterministicMath·<math.h>만 쓴다.
namespace rocks::texture_build_detail {

// UE FMath::Min·Max·Clamp·Lerp(float)다(GenericPlatformMath.h 944–970: Min = A < B ? A : B, Max = B
// < A ? A : B, UnrealMathUtility.h 592·1123: Clamp = Max(Min(X, Hi), Lo), Lerp = A + Alpha · (B −
// A) — 부호 있는 0·NaN도 UE와 같은 값, 12.18 TP2b 착수 세부).
inline float UeMinFloat(float a, float b) noexcept {
    return a < b ? a : b;
}

inline float UeMaxFloat(float a, float b) noexcept {
    return b < a ? a : b;
}

inline float UeClampFloat(float value, float low, float high) noexcept {
    return UeMaxFloat(UeMinFloat(value, high), low);
}

inline float UeLerpFloat(float a, float b, float alpha) noexcept {
    return a + alpha * (b - a);
}

// DeterministicMath Pow가 C powf(C99 부록 F)와 다른 입력만 따로 처리하고, 나머지는 float 인자를
// double로 넓혀 DeterministicMath Pow로 계산한 뒤 float로 반올림한다(12.18 TP-D3).
// - 밑 < 0이고 지수가 정수: |밑|^지수에 홀수 지수의 부호를 붙인다.
// - 지수 ±Inf: 밑 −1은 1, 그 밖 음수 밑은 |밑|로 계산한다.
// - 밑 −0·홀수 지수: −0(지수 > 0)·−Inf(지수 < 0).
// - 밑 −Inf: 지수 < 0이면 0, > 0이면 Inf에 홀수 지수의 부호를 붙인다.
// 음수 밑·정수 아닌 유한 지수와 NaN 입력은 DeterministicMath의 고정 NaN이다(Pow(x, ±0) = 1과
// Pow(1, y) = 1은 NaN이어도 성립 — powf와 같다).
//
// 사용 예:
//   const float value = UePow(-2.0f, 3.0f); // -8
inline float UePow(float base, float exponent) noexcept {
    // 2^23 이상인 float는 모두 정수이고, 2^24 이상은 모두 짝수다.
    constexpr float AllIntegers = 8388608.0f;
    constexpr float AllEven = 16777216.0f;
    const auto finish = [](float b, float e) noexcept {
        return static_cast<float>(
            deterministic::Pow(static_cast<double>(b), static_cast<double>(e)));
    };
    if (isnan(base) || isnan(exponent) || exponent == 0.0f) {
        return finish(base, exponent);
    }

    if (isinf(exponent)) {
        if (base == -1.0f) {
            return 1.0f;
        }

        return finish(base < 0.0f ? -base : base, exponent);
    }

    const float magnitude = fabsf(exponent);
    const bool integer =
        magnitude >= AllIntegers || static_cast<float>(static_cast<int64>(exponent)) == exponent;
    const bool odd = integer && magnitude < AllEven && (static_cast<int64>(exponent) & 1) != 0;
    if (base == 0.0f) {
        if (signbit(base) && odd) {
            return exponent < 0.0f ? -HUGE_VALF : -0.0f;
        }

        return finish(base, exponent);
    }

    if (isinf(base) && base < 0.0f) {
        const float result = exponent < 0.0f ? 0.0f : HUGE_VALF;
        return odd ? -result : result;
    }

    if (base < 0.0f) {
        if (!integer) {
            return finish(base, exponent);
        }

        const float result = finish(-base, exponent);
        return odd ? -result : result;
    }

    return finish(base, exponent);
}

// UE sinf·cosf·FMath::Cos(float)·FMath::Log2(float)의 결정적 판이다(12.18 TP6 — Angular 필터).
// float 인자를 double로 넓혀 DeterministicMath로 계산하고 float로 반올림한다(TP-D3). Log2는 UE
// UnrealMathUtility.h 729식대로 자연로그(float) × 1.44269502f다.
//
// 사용 예:
//   const float sine = UeSinFloat(0.5f);
inline float UeSinFloat(float x) noexcept {
    return static_cast<float>(deterministic::Sin(static_cast<double>(x)));
}

inline float UeCosFloat(float x) noexcept {
    return static_cast<float>(deterministic::Cos(static_cast<double>(x)));
}

inline float UeLog2Float(float x) noexcept {
    constexpr double Ln2 = 0.69314718055994530942;
    constexpr float LogToLog2 = 1.44269502f;
    const float natural = static_cast<float>(deterministic::Log2(static_cast<double>(x)) * Ln2);
    return natural * LogToLog2;
}

} // namespace rocks::texture_build_detail
