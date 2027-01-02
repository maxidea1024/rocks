#pragma once

#include <Base/Types.h>
#include <Platform/PlatformMath.h>

// 오실레이터 모양 함수다(Docs/Design/AudioSystem 3.57.36절 — UE MetasoundOscillators.h·Dsp.h 식,
// 극성·감기 결함은 고쳤다). p는 [0, 1) 위상, d는 표본당 위상 증가(f ÷ rate — 음수 가능)다. 값은
// 양극 [−1, 1]이다. SoundGraph의 오실레이터·LFO·Super Oscillator와 효과 RingModulation이 함께 쓴다.
//
// 사용 예:
//   const double value = OscValue(OscShape::Saw, OscGenerator::PolySmooth, phase, delta, 0.5);
//   phase = OscWrap(phase + delta);
namespace rocks::audio {

// 모양이다(설정·LFO Shape 값).
enum class OscShape : int32 {
    Sine = 0,
    Saw = 1,
    Square = 2,
    Triangle = 3
};

// 생성기다(Sine: Wavetable·Sinf·Bhaskara·Rotation, Saw·Square: PolySmooth·Trivial).
enum class OscGenerator : int32 {
    Wavetable = 0,
    Sinf = 1,
    Bhaskara = 2,
    Rotation = 3,
    PolySmooth = 0,
    Trivial = 1
};

inline constexpr double OscPi = 3.14159265358979323846;
inline constexpr double OscTwoPi = 2.0 * OscPi;
// 사인 표 크기(UE 4096 — Rocks는 선형 보간)다.
inline constexpr uint32 OscSineTableSize = 4096;
// PolySmooth saw의 tanh 모양 보정(1 ÷ tanh(1.5))과 기울기다(UE).
inline constexpr double OscSawTanhScale = 1.10479139;
inline constexpr double OscSawTanhSlope = 1.5;
// FastTanh가 ±1로 자르는 경계다.
inline constexpr double OscFastTanhLimit = 3.0;
// glide 대응: e = exp(GlideLogScale × Glide)(0 < Glide < 1), 1 이상은 GlideMinEase(UE
// GetLogFrequencyClamped({0, 1} → {1, 0.0001})).
inline constexpr double OscGlideLogScale = -9.2103403719761836;
inline constexpr double OscGlideMinEase = 1.0e-4;
// Phase Offset 도 범위다.
inline constexpr double OscFullTurnDegrees = 360.0;

// [0, 1)로 감는다(음수도 — UE FWrapPhase 결함을 고친 것).
inline double OscWrap(double phase) noexcept {
    return phase - platform::PlatformMath::Floor(phase);
}

// Phase Offset(도) → 위상(clamp(0, 360) ÷ 360, 감음)이다.
inline double OscPhaseFromDegrees(float degrees) noexcept {
    const double clamped = degrees < 0.0f ? 0.0 : (degrees > 360.0f ? 360.0 : degrees);
    return OscWrap(clamped / OscFullTurnDegrees);
}

// glide 계수다(0 이하는 1 — 바로).
inline double OscGlideEase(float glide) noexcept {
    if (!(glide > 0.0f)) {
        return 1.0;
    }

    return glide >= 1.0f
               ? OscGlideMinEase
               : platform::PlatformMath::Exp(OscGlideLogScale * static_cast<double>(glide));
}

// 4096 사인 표다(처음 부를 때 채운다 — 노드 init이 제어 쪽에서 먼저 부른다).
ROCKS_AUDIO_API const float* OscSineTable() noexcept;

inline double OscFastTanh(double x) noexcept {
    if (x > OscFastTanhLimit) {
        return 1.0;
    }

    if (x < -OscFastTanhLimit) {
        return -1.0;
    }

    const double square = x * x;
    return x * (27.0 + square) / (27.0 + 9.0 * square);
}

// Bhaskara 근사 sin(x), x ∈ [−π, π]이다.
inline double OscFastSin3(double x) noexcept {
    const double absolute = x < 0.0 ? -x : x;
    const double numerator = 16.0 * x * (OscPi - absolute);
    return numerator / (5.0 * OscPi * OscPi - 4.0 * absolute * (OscPi - absolute));
}

// PolyBLEP 보정(UE PolySmoothSaw)이다.
inline double OscPolySmoothSaw(double phase, double delta) noexcept {
    const double magnitude = delta < 0.0 ? -delta : delta;
    if (phase > 1.0 - magnitude) {
        const double offset = (phase - 1.0) / magnitude;
        return -offset * offset - 2.0 * offset - 1.0;
    }

    if (phase < magnitude) {
        const double offset = phase / magnitude;
        return offset * offset - 2.0 * offset + 1.0;
    }

    return 0.0;
}

inline double OscSine(OscGenerator generator, double phase) noexcept {
    switch (generator) {
    case OscGenerator::Wavetable: {
        const float* table = OscSineTable();
        const double position = phase * OscSineTableSize;
        const auto index = static_cast<uint32>(position) % OscSineTableSize;
        const double fraction = position - platform::PlatformMath::Floor(position);
        const float next = table[(index + 1) % OscSineTableSize];
        return table[index] + (next - table[index]) * fraction;
    }
    case OscGenerator::Bhaskara:
        return -OscFastSin3(OscTwoPi * phase - OscPi);
    default:
        return platform::PlatformMath::Sin(OscTwoPi * phase);
    }
}

inline double OscSaw(OscGenerator generator, double phase, double delta) noexcept {
    if (generator == OscGenerator::Trivial) {
        return 2.0 * phase - 1.0;
    }

    return OscFastTanh(OscSawTanhSlope * (2.0 * phase - 1.0)) * OscSawTanhScale +
           OscPolySmoothSaw(phase, delta);
}

// Square: 증가 위상이면 p < 1 − PW에서 −1, 그 뒤 +1(+1 비율 = PW — 두 생성기 같은 극성).
inline double OscSquare(OscGenerator generator, double phase, double delta, double width) noexcept {
    const bool rising = delta >= 0.0;
    if (generator == OscGenerator::Trivial) {
        return rising ? (phase >= 1.0 - width ? 1.0 : -1.0) : (phase > width ? 1.0 : -1.0);
    }

    const double first = (2.0 * phase - 1.0) + OscPolySmoothSaw(phase, delta);
    double shifted = rising ? phase + width : phase - width;
    shifted = shifted > 1.0 ? shifted - 1.0 : (shifted <= 0.0 ? shifted + 1.0 : shifted);
    const double second = (2.0 * shifted - 1.0) + OscPolySmoothSaw(shifted, delta);
    return first - second + (rising ? 2.0 * (width - 0.5) : 2.0 * (0.5 - width));
}

// Triangle: 0에서 올라간다(UE는 반전 — 고침).
inline double OscTriangle(double phase) noexcept {
    if (phase < 0.25) {
        return 4.0 * phase;
    }

    return phase < 0.75 ? 2.0 - 4.0 * phase : 4.0 * phase - 4.0;
}

inline double OscValue(OscShape shape, OscGenerator generator, double phase, double delta,
                       double width) noexcept {
    switch (shape) {
    case OscShape::Saw:
        return OscSaw(generator, phase, delta);
    case OscShape::Square:
        return OscSquare(generator, phase, delta, width);
    case OscShape::Triangle:
        return OscTriangle(phase);
    default:
        return OscSine(generator, phase);
    }
}

} // namespace rocks::audio
