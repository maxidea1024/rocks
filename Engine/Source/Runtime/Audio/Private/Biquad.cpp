#include <Audio/Biquad.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// biquad다(Docs/Design/AudioSystem 3.47.2절 — UE FBiquadFilter, Filter.cpp 64–67·280–452).
namespace rocks::audio {

namespace {

// UE CalculateBiquadCoefficients의 ln 2다.
constexpr float NaturalLog2 = 0.69314718055994530942f;
// UE UE_SQRT_2다.
constexpr float SquareRootTwo = 1.41421356237309504880f;
// shelf·PEQ 이득의 dB → 진폭 지수 분모다(A = 10^(dB/40)).
constexpr float ShelfAmplitudeDivisor = 40.0f;
constexpr float Ten = 10.0f;
// UE IsNearlyEqual 기본 허용치(UE_KINDA_SMALL_NUMBER가 아니라 SMALL_NUMBER — FMath::IsNearlyEqual
// 기본은 UE_SMALL_NUMBER)다.
constexpr float NearlyEqualTolerance = 1.0e-8f;

bool IsNearlyEqual(float left, float right) noexcept {
    return math::Abs(left - right) <= NearlyEqualTolerance;
}

BiquadCoefficients Silence() noexcept {
    BiquadCoefficients silence;
    silence.b0 = 0.0f;
    return silence;
}

} // namespace

float BandwidthFromQ(float q) noexcept {
    const double inverse = 1.0 / (q > MinBandwidthQ ? q : MinBandwidthQ);
    return static_cast<float>(
        2.0 * platform::PlatformMath::Log2(
                  0.5 * (inverse + platform::PlatformMath::Sqrt(inverse * inverse + 4.0))));
}

BiquadCoefficients ComputeBiquad(BiquadType type, uint32 sampleRate, float frequency,
                                 float bandwidthOctaves, float gainDb) noexcept {
    if (sampleRate == 0 || !math::IsFinite(frequency) || !math::IsFinite(bandwidthOctaves) ||
        !math::IsFinite(gainDb)) {
        return Silence();
    }

    const float rate = static_cast<float>(sampleRate);
    const float clamped =
        math::Clamp(frequency, MinBiquadFrequency, MaxBiquadNyquistRatio * (rate / 2.0f));
    const float omega = 2.0f * math::Pi<float> * clamped / rate;
    const float sn = platform::PlatformMath::Sin(omega);
    const float cs = platform::PlatformMath::Cos(omega);
    const float alpha =
        sn * platform::PlatformMath::Sinh(0.5f * NaturalLog2 * bandwidthOctaves * omega / sn);
    // UE 이름: n0..n2 = 분자(UE a0..a2), d0..d2 = 분모(UE b0..b2).
    float n0 = 0.0f;
    float n1 = 0.0f;
    float n2 = 0.0f;
    float d0 = 1.0f;
    float d1 = 0.0f;
    float d2 = 0.0f;
    switch (type) {
    case BiquadType::Lowpass:
        n0 = (1.0f - cs) / 2.0f;
        n1 = (1.0f - cs);
        n2 = (1.0f - cs) / 2.0f;
        d0 = 1.0f + alpha;
        d1 = -2.0f * cs;
        d2 = 1.0f - alpha;
        break;
    case BiquadType::Highpass:
        n0 = (1.0f + cs) / 2.0f;
        n1 = -(1.0f + cs);
        n2 = (1.0f + cs) / 2.0f;
        d0 = 1.0f + alpha;
        d1 = -2.0f * cs;
        d2 = 1.0f - alpha;
        break;
    case BiquadType::Bandpass:
        n0 = alpha;
        n1 = 0.0f;
        n2 = -alpha;
        d0 = 1.0f + alpha;
        d1 = -2.0f * cs;
        d2 = 1.0f - alpha;
        break;
    case BiquadType::Notch:
        n0 = 1.0f;
        n1 = -2.0f * cs;
        n2 = 1.0f;
        d0 = 1.0f + alpha;
        d1 = -2.0f * cs;
        d2 = 1.0f - alpha;
        break;
    case BiquadType::ParametricEq: {
        const float amp = platform::PlatformMath::Pow(Ten, gainDb / ShelfAmplitudeDivisor);
        n0 = 1.0f + (alpha * amp);
        n1 = -2.0f * cs;
        n2 = 1.0f - (alpha * amp);
        d0 = 1.0f + (alpha / amp);
        d1 = -2.0f * cs;
        d2 = 1.0f - (alpha / amp);
        break;
    }
    case BiquadType::HighShelf: {
        const float amp = platform::PlatformMath::Pow(Ten, gainDb / ShelfAmplitudeDivisor);
        const float betaSn = sn * platform::PlatformMath::Sqrt(2.0f * amp);
        n0 = amp * ((amp + 1) + (amp - 1) * cs + betaSn);
        n1 = -2 * amp * ((amp - 1) + (amp + 1) * cs);
        n2 = amp * ((amp + 1) + (amp - 1) * cs - betaSn);
        d0 = (amp + 1) - (amp - 1) * cs + betaSn;
        d1 = 2 * ((amp - 1) - (amp + 1) * cs);
        d2 = (amp + 1) - (amp - 1) * cs - betaSn;
        break;
    }
    case BiquadType::LowShelf: {
        const float amp = platform::PlatformMath::Pow(Ten, gainDb / ShelfAmplitudeDivisor);
        const float betaSn = sn * platform::PlatformMath::Sqrt(2.0f * amp);
        n0 = amp * ((amp + 1) - (amp - 1) * cs + betaSn);
        n1 = 2 * amp * ((amp - 1) - (amp + 1) * cs);
        n2 = amp * ((amp + 1) - (amp - 1) * cs - betaSn);
        d0 = (amp + 1) + (amp - 1) * cs + betaSn;
        d1 = -2 * ((amp - 1) + (amp + 1) * cs);
        d2 = (amp + 1) + (amp - 1) * cs - betaSn;
        break;
    }
    case BiquadType::AllPass:
        n0 = 1.0f - alpha;
        n1 = -2.0f * cs;
        n2 = 1.0f + alpha;
        d0 = 1.0f + alpha;
        d1 = -2.0f * cs;
        d2 = 1.0f - alpha;
        break;
    case BiquadType::ButterworthLowpass: {
        const float lambda = 1.f / platform::PlatformMath::Tan(math::Pi<float> * clamped / rate);
        const float oneOverQ = 2.f * alpha / sn;
        const float lambdaScaled = SquareRootTwo * lambda * oneOverQ;
        const float lambdaSquared = lambda * lambda;
        n0 = 1.f / (1.f + lambdaScaled + lambdaSquared);
        n1 = 2.f * n0;
        n2 = n0;
        d0 = 1.f;
        d1 = n1 * (1.f - lambdaSquared);
        d2 = n0 * (1.f - lambdaScaled + lambdaSquared);
        break;
    }
    case BiquadType::ButterworthHighpass: {
        const float lambda = platform::PlatformMath::Tan(math::Pi<float> * clamped / rate);
        const float oneOverQ = 2.f * alpha / sn;
        const float lambdaScaled = SquareRootTwo * lambda * oneOverQ;
        const float lambdaSquared = lambda * lambda;
        n0 = 1.f / (1.f + lambdaScaled + lambdaSquared);
        n1 = -2.f * n0;
        n2 = n0;
        d0 = 1.f;
        d1 = -n1 * (lambdaSquared - 1.f);
        d2 = n0 * (1.f - lambdaScaled + lambdaSquared);
        break;
    }
    }

    // 무한 계수가 상태에 들어가면 되돌릴 수 없어 무음 계수로 둔다(UE).
    if (!math::IsFinite(d0)) {
        return Silence();
    }

    BiquadCoefficients coefficients;
    coefficients.b0 = n0 / d0;
    coefficients.b1 = n1 / d0;
    coefficients.b2 = n2 / d0;
    coefficients.a1 = d1 / d0;
    coefficients.a2 = d2 / d0;
    return coefficients;
}

Biquad::Biquad(uint32 channels) noexcept : channelCount_(channels) {
    ROCKS_ASSERT(channels >= 1 && channels <= MaxOutputChannels);
}

void Biquad::SetParameters(BiquadType type, uint32 sampleRate, float frequency,
                           float bandwidthOctaves, float gainDb) noexcept {
    if (hasParameters_ && type == type_ && sampleRate == sampleRate_ &&
        IsNearlyEqual(frequency, frequency_) && IsNearlyEqual(bandwidthOctaves, bandwidth_) &&
        IsNearlyEqual(gainDb, gainDb_)) {
        return;
    }

    hasParameters_ = true;
    type_ = type;
    sampleRate_ = sampleRate;
    frequency_ = frequency;
    bandwidth_ = bandwidthOctaves;
    gainDb_ = gainDb;
    coefficients_ = ComputeBiquad(type, sampleRate, frequency, bandwidthOctaves, gainDb);
}

void Biquad::SetCoefficients(const BiquadCoefficients& coefficients) noexcept {
    coefficients_ = coefficients;
    hasParameters_ = false;
}

void Biquad::Process(const PlanarView& view) noexcept {
    ROCKS_ASSERT(view.channelCount <= channelCount_);
    const BiquadCoefficients c = coefficients_;
    for (uint32 channel = 0; channel < view.channelCount; ++channel) {
        float* samples = view.channels[channel];
        State state = states_[channel];
        for (uint32 frame = 0; frame < view.frameCount; ++frame) {
            const float input = samples[frame];
            const float output = c.b0 * input + c.b1 * state.x1 + c.b2 * state.x2 -
                                 c.a1 * state.y1 - c.a2 * state.y2;
            state.y2 = state.y1;
            state.y1 = output;
            state.x2 = state.x1;
            state.x1 = input;
            samples[frame] = output;
        }

        // 비유한 상태 하나가 필터를 영구히 막지 않게 되돌린다.
        if (!math::IsFinite(state.y1) || !math::IsFinite(state.y2) || !math::IsFinite(state.x1) ||
            !math::IsFinite(state.x2)) {
            state = State{};
        }

        states_[channel] = state;
    }
}

void Biquad::Reset() noexcept {
    for (State& state : states_) {
        state = State{};
    }
}

} // namespace rocks::audio
