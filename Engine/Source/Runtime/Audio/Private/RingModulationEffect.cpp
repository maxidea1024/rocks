#include "RingModulationEffect.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

// ring modulation 효과다(Docs/Design/AudioSystem 3.72.4절 — UE RingModulation.cpp·Osc.cpp).
namespace rocks::audio {

namespace {

constexpr double PulseWidth = 0.5;

// UE FOsc의 파형이다(sine은 Bhaskara 근사, saw와 square는 PolyBLEP). triangle은 크기가 ±1이다(UE는
// ±2 — 07장).
double Wave(OscShape shape, double phase, double increment) noexcept {
    switch (shape) {
    case OscShape::Sine:
        return OscValue(shape, OscGenerator::Bhaskara, phase, increment, PulseWidth);
    case OscShape::Saw:
        // FOsc는 같은 tanh 근사로 나눠 최댓값이 1이다. SoundGraph 노드의 saw는 2.6% 크다(UE).
        return OscFastTanh(OscSawTanhSlope * (2.0 * phase - 1.0)) / OscFastTanh(OscSawTanhSlope) +
               OscPolySmoothSaw(phase, increment);
    case OscShape::Square:
    case OscShape::Triangle:
        break;
    }

    return OscValue(shape, OscGenerator::PolySmooth, phase, increment, PulseWidth);
}

} // namespace

RingModulationEffect::RingModulationEffect(uint32 sampleRate, uint32 channels,
                                           const RingModulationEffectParams& params) noexcept
    : sampleRate_(sampleRate), channels_(channels) {
    Apply(params);
}

void RingModulationEffect::SetParameters(const AudioEffectParams& params) noexcept {
    ROCKS_ASSERT(params.kind == AudioEffectKind::RingModulation);
    Apply(params.ringModulation);
}

void RingModulationEffect::Apply(const RingModulationEffectParams& params) noexcept {
    params_ = params;
    const double rate = sampleRate_;
    const double high = math::Min(MaxRingModulationOscillatorHz, rate * 0.5);
    increment_ =
        math::Clamp(static_cast<double>(params.frequency), MinRingModulationOscillatorHz, high) /
        rate;
}

void RingModulationEffect::Process(const PlanarConstView& input, const PlanarConstView* key,
                                   const PlanarView& output) noexcept {
    (void)key;
    ROCKS_ASSERT(input.channelCount == channels_ && output.channelCount == channels_ &&
                 input.frameCount == output.frameCount);
    const double wet = static_cast<double>(params_.wetLevel) * params_.depth;
    for (uint32 frame = 0; frame < output.frameCount; ++frame) {
        // frame마다 한 번 진행한다(UE는 stereo에서 채널마다 진행해 주파수가 두 배다 — 07장).
        const double gain = params_.dryLevel + wet * Wave(params_.shape, phase_, increment_);
        phase_ = OscWrap(phase_ + increment_);
        for (uint32 channel = 0; channel < channels_; ++channel) {
            output.channels[channel][frame] =
                static_cast<float>(gain * input.channels[channel][frame]);
        }
    }
}

void RingModulationEffect::Reset() noexcept {
    phase_ = 0.0;
}

} // namespace rocks::audio
