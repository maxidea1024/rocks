#include "StereoDelayEffect.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// stereo delay 효과다(Docs/Design/AudioSystem 3.72.4절 — UE DelayStereo.cpp).
namespace rocks::audio {

namespace {

constexpr double StereoDelayMillisecondsPerSecond = 1000.0;
// ratio가 지연을 두 배까지 늘린다.
constexpr double StereoDelayLongestSeconds =
    2.0 * MaxStereoDelayMs / StereoDelayMillisecondsPerSecond;
// 지연선 여유 칸이다.
constexpr uint32 StereoDelaySpareFrames = 2;
// 지연을 바꿀 때 옛 자리와 새 자리를 섞는 시간은 1초를 이 값으로 나눈 것이다(20 ms).
constexpr uint32 StereoDelayFadeDivisor = 50;
// 이보다 낮은 Q는 공명이 없다(1/√2).
constexpr double ResonantQ = 0.70710678118654752;

// 필터의 가장 큰 이득이다. low-pass와 high-pass만 1을 넘는다.
double PeakGain(StereoDelayFilterType type, const BiquadCoefficients& c) noexcept {
    if (type != StereoDelayFilterType::LowPass && type != StereoDelayFilterType::HighPass) {
        return 1.0;
    }

    // 계수에서 실제 Q를 되찾는다(대역폭으로 정한 Q는 나이퀴스트 가까이에서 달라진다).
    const double cosine = -c.a1 / (1.0 + c.a2);
    const double alpha = (1.0 - c.a2) / (1.0 + c.a2);
    const double q =
        platform::PlatformMath::Sqrt(math::Max(1.0 - cosine * cosine, 0.0)) / (2.0 * alpha);
    return q <= ResonantQ ? 1.0 : q / platform::PlatformMath::Sqrt(1.0 - 0.25 / (q * q));
}

BiquadType ToBiquadType(StereoDelayFilterType type) noexcept {
    switch (type) {
    case StereoDelayFilterType::LowPass:
        return BiquadType::Lowpass;
    case StereoDelayFilterType::HighPass:
        return BiquadType::Highpass;
    case StereoDelayFilterType::BandPass:
        return BiquadType::Bandpass;
    case StereoDelayFilterType::Notch:
        break;
    }

    return BiquadType::Notch;
}

} // namespace

uint32 StereoDelayEffect::LineCount(uint32 channels) noexcept {
    return math::Min(channels, MaxLines);
}

uint32 StereoDelayEffect::CapacityFor(uint32 sampleRate) noexcept {
    return DelayLineCapacity(StereoDelayLongestSeconds, sampleRate) + StereoDelaySpareFrames;
}

StereoDelayEffect::StereoDelayEffect(Allocator& allocator, float* memory, uint32 capacity,
                                     uint32 sampleRate, uint32 channels,
                                     const StereoDelayEffectParams& params) noexcept
    : allocator_(allocator), memory_(memory), capacity_(capacity), sampleRate_(sampleRate),
      channels_(channels), lineCount_(LineCount(channels)),
      fadeFrames_(sampleRate / StereoDelayFadeDivisor) {
    Apply(params);
    Reset();
}

StereoDelayEffect::~StereoDelayEffect() {
    if (memory_ != nullptr) {
        const Result<void> released = allocator_.Deallocate(memory_);
        ROCKS_ASSERT(released);
        (void)released;
    }
}

void StereoDelayEffect::SetParameters(const AudioEffectParams& params) noexcept {
    ROCKS_ASSERT(params.kind == AudioEffectKind::StereoDelay);
    Apply(params.stereoDelay);
}

void StereoDelayEffect::Apply(const StereoDelayEffectParams& params) noexcept {
    if (params.filterEnabled && !params_.filterEnabled) {
        for (FilterState& filter : filters_) {
            filter = FilterState{};
        }
    }

    params_ = params;
    const double frames =
        params.delayMs * static_cast<double>(sampleRate_) / StereoDelayMillisecondsPerSecond;
    target_[0] = frames * (1.0 + params.delayRatio);
    target_[1] = frames * (1.0 - params.delayRatio);
    feedback_ = params.feedback;
    if (params.filterEnabled) {
        coefficients_ = ComputeBiquad(ToBiquadType(params.filterType), sampleRate_,
                                      params.filterCutoffHz, BandwidthFromQ(params.filterQ), 0.0f);
        // 한 바퀴의 이득이 1을 넘으면 메아리가 한없이 커진다(UE — 07장).
        feedback_ = static_cast<float>(
            math::Min<double>(params.feedback, 1.0 / PeakGain(params.filterType, coefficients_)));
    }
}

float StereoDelayEffect::Read(uint32 line, double minimum) const noexcept {
    const float* samples = memory_ + static_cast<usize>(line) * capacity_;
    const float now = ReadDelayLine(lines_[line], samples, math::Max(current_[line], minimum));
    if (!fading_) {
        return now;
    }

    const float next = ReadDelayLine(lines_[line], samples, math::Max(next_[line], minimum));
    return now + (next - now) * static_cast<float>(fadePosition_) / static_cast<float>(fadeFrames_);
}

float StereoDelayEffect::Filter(uint32 line, float input) noexcept {
    const BiquadCoefficients& c = coefficients_;
    FilterState& state = filters_[line];
    const float output =
        c.b0 * input + c.b1 * state.x1 + c.b2 * state.x2 - c.a1 * state.y1 - c.a2 * state.y2;
    state = {input, state.x1, output, state.y1};
    return output;
}

void StereoDelayEffect::Process(const PlanarConstView& input, const PlanarConstView* key,
                                const PlanarView& output) noexcept {
    (void)key;
    ROCKS_ASSERT(input.channelCount == channels_ && output.channelCount == channels_ &&
                 input.frameCount == output.frameCount);
    const bool crossInput = lineCount_ > 1 && params_.mode != StereoDelayMode::Normal;
    const bool crossFeedback = lineCount_ > 1 && params_.mode == StereoDelayMode::PingPong;
    for (uint32 frame = 0; frame < output.frameCount; ++frame) {
        if (fading_ && ++fadePosition_ >= fadeFrames_) {
            fading_ = false;
            current_[0] = next_[0];
            current_[1] = next_[1];
        }

        // 옮기는 중에 또 바뀐 값은 이번 것이 끝난 뒤 이어서 옮긴다.
        if (!fading_ && (target_[0] != current_[0] || target_[1] != current_[1])) {
            fading_ = true;
            fadePosition_ = 0;
            next_[0] = target_[0];
            next_[1] = target_[1];
        }

        // 되먹임은 쓰기 전에 읽는다. 지금 쓸 칸은 아직 옛 소리이므로 한 frame보다 짧게 읽지 않는다.
        float echoes[MaxLines] = {};
        for (uint32 line = 0; line < lineCount_; ++line) {
            echoes[line] = Read(line, 1.0);
        }

        for (uint32 line = 0; line < lineCount_; ++line) {
            float written = input.channels[crossInput ? 1 - line : line][frame] +
                            echoes[crossFeedback ? 1 - line : line] * feedback_;
            // 비유한 값 하나가 되먹임을 영구히 돌지 않게 한다.
            written = math::IsFinite(written) ? written : 0.0f;
            if (params_.filterEnabled) {
                written = Filter(line, written);
            }

            WriteDelayLine(lines_[line], memory_ + static_cast<usize>(line) * capacity_, written);
            output.channels[line][frame] =
                params_.dryLevel * input.channels[line][frame] + params_.wetLevel * Read(line, 0.0);
            AdvanceDelayLine(lines_[line]);
        }
    }

    for (uint32 channel = lineCount_; channel < channels_; ++channel) {
        for (uint32 frame = 0; frame < output.frameCount; ++frame) {
            output.channels[channel][frame] = input.channels[channel][frame];
        }
    }
}

uint32 StereoDelayEffect::TailHoldFrames() const noexcept {
    double longest = 0.0;
    for (uint32 line = 0; line < lineCount_; ++line) {
        longest =
            math::Max(longest, math::Max(current_[line], math::Max(next_[line], target_[line])));
    }

    // 분수 지연은 다음 칸까지 읽으므로 하나를 더한다.
    return static_cast<uint32>(longest) + 2;
}

void StereoDelayEffect::Reset() noexcept {
    for (uint32 line = 0; line < lineCount_; ++line) {
        InitDelayLine(lines_[line], memory_ + static_cast<usize>(line) * capacity_, capacity_);
    }

    for (uint32 line = 0; line < MaxLines; ++line) {
        filters_[line] = FilterState{};
        current_[line] = target_[line];
        next_[line] = target_[line];
    }

    fading_ = false;
    fadePosition_ = 0;
}

} // namespace rocks::audio
