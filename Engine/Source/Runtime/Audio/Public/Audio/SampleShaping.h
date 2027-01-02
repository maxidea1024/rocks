#pragma once

#include <Audio/OscillatorShapes.h>
#include <Base/Types.h>
#include <Platform/PlatformMath.h>

// 표본 값을 바꾸는 왜곡의 식이다(Docs/Design/AudioSystem 3.57.40·3.72.4절 — UE FBitCrusher·
// FWaveShaper·FFoldbackDistortion). SoundGraph 노드와 소리 효과가 함께 쓴다. 할당하지 않는다.
//
// 사용 예:
//   const BitCrushSettings crush = MakeBitCrush(8000.0f, 8.0f, 48000.0f);
//   BitCrushState state;
//   out[frame] = StepBitCrush(crush, state, in[frame]);
namespace rocks::audio {

// --- bit crusher ---

inline constexpr float BitCrushMinSampleRate = 1.0f;
inline constexpr float BitCrushBase = 2.0f;
inline constexpr float BitCrushRound = 0.5f;

struct BitCrushSettings {
    // 표본마다의 위상 증가(낮춘 rate ÷ rate)와 양자화 간격이다.
    float delta = 1.0f;
    float step = 1.0f;
    float reciprocal = 1.0f;
};

struct BitCrushState {
    // 처음 1이라 첫 표본에서 바로 잡는다(UE).
    float phase = 1.0f;
    float held = 0.0f;
};

// crushRate는 [BitCrushMinSampleRate, rate]로 자른다. bits는 호출자가 범위를 본다.
inline BitCrushSettings MakeBitCrush(float crushRate, float bits, float rate) noexcept {
    const float clamped = crushRate < BitCrushMinSampleRate ? BitCrushMinSampleRate
                                                            : (crushRate > rate ? rate : crushRate);
    BitCrushSettings settings;
    settings.delta = clamped / rate;
    settings.step = 1.0f / static_cast<float>(platform::PlatformMath::Pow(BitCrushBase, bits));
    settings.reciprocal = 1.0f / settings.step;
    return settings;
}

inline float StepBitCrush(const BitCrushSettings& settings, BitCrushState& state,
                          float input) noexcept {
    state.phase += settings.delta;
    if (state.phase >= 1.0f) {
        state.phase -= 1.0f;
        state.held = settings.step * static_cast<float>(platform::PlatformMath::Floor(
                                         input * settings.reciprocal + BitCrushRound));
    }

    return state.held;
}

// --- wave shaper ---

enum class WaveShaperType : int32 {
    Sine = 0,
    InverseTangent = 1,
    HyperbolicTangent = 2,
    Cubic = 3,
    HardClip = 4
};

inline constexpr double ShaperHalfPi = OscPi * 0.5;
inline constexpr double ShaperCubicDivisor = 3.0;
inline constexpr double ShaperCubicLimit = 2.0 / 3.0;

// 입력에 곱하는 양과, 그 양에서 1을 1로 맞추는 배율이다.
struct WaveShaperSettings {
    double amount = 1.0;
    double inverseAtan = 1.0;
    double inverseTanh = 1.0;
};

// amount는 1보다 작게 못 줄인다(UE max(A, 1)).
inline WaveShaperSettings MakeWaveShaper(float amount) noexcept {
    WaveShaperSettings settings;
    settings.amount = amount > 1.0f ? amount : 1.0;
    settings.inverseAtan = 1.0 / platform::PlatformMath::Atan(settings.amount);
    settings.inverseTanh = 1.0 / OscFastTanh(settings.amount);
    return settings;
}

// shaped는 (입력 + bias) × amount다.
inline double ShapeSample(WaveShaperType type, const WaveShaperSettings& settings,
                          double shaped) noexcept {
    const double sign = shaped < 0.0 ? -1.0 : 1.0;
    const double magnitude = shaped < 0.0 ? -shaped : shaped;
    switch (type) {
    case WaveShaperType::Sine:
        return magnitude > ShaperHalfPi ? sign : OscFastSin3(shaped);
    case WaveShaperType::InverseTangent:
        return platform::PlatformMath::Atan(shaped) * settings.inverseAtan;
    case WaveShaperType::HyperbolicTangent:
        return OscFastTanh(shaped) * settings.inverseTanh;
    case WaveShaperType::Cubic:
        return magnitude > 1.0 ? sign * ShaperCubicLimit
                               : shaped - shaped * shaped * shaped / ShaperCubicDivisor;
    case WaveShaperType::HardClip:
        return magnitude > 1.0 ? sign : shaped;
    }

    return shaped;
}

// --- foldback ---

// threshold(0보다 큼)를 넘은 값을 되접는다. 결과는 [−threshold, threshold] 안이다.
inline double FoldSample(double value, double threshold) noexcept {
    if (value <= threshold && value >= -threshold) {
        return value;
    }

    const double wrapped = platform::PlatformMath::Abs(
        platform::PlatformMath::Fmod(value - threshold, 4.0 * threshold));
    return platform::PlatformMath::Abs(wrapped - 2.0 * threshold) - threshold;
}

} // namespace rocks::audio
