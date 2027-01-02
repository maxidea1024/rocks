#include "ChorusEffect.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// chorus 효과다(Docs/Design/AudioSystem 3.72.4절 — UE Chorus.cpp).
namespace rocks::audio {

namespace {

constexpr double ChorusMinDelaySeconds = 0.005;
constexpr double ChorusMaxDelaySeconds = 0.05;
// 지연선 여유 칸(가장 긴 지연이 정확히 끝 칸에 오지 않게)이다.
constexpr uint32 ChorusSpareFrames = 2;
// spread 1이 왼쪽과 오른쪽 LFO를 옮기는 반음 수다.
constexpr double ChorusSpreadSemitones = 10.0;
constexpr double SemitonesPerOctave = 12.0;
// LFO의 시작 위상(삼각파의 가운데)과 직교 위상이다.
constexpr double ChorusStartPhase = 0.25;
constexpr double ChorusQuadPhase = 0.25;
// 가운데 지연선을 섞는 비율이다.
constexpr float ChorusCenterGain = 0.5f;
// 깊이를 옮기는 시간이다(UE는 20 ms를 넘기려다 바로 바꾸는 인자에 넣었다 — 07장).
constexpr double ChorusDepthSeconds = 0.02;

// [0, 1] 삼각파다(위상 0에서 0, 0.5에서 1).
double UnitTriangle(double phase) noexcept {
    return 1.0 - math::Abs(2.0 * phase - 1.0);
}

double Wrap(double phase) noexcept {
    return phase >= 1.0 ? phase - 1.0 : phase;
}

} // namespace

uint32 ChorusEffect::LineCount(uint32 channels) noexcept {
    // mono도 왼쪽과 오른쪽 지연을 모두 쓴다.
    return math::Max(channels, 2u) + 1;
}

uint32 ChorusEffect::CapacityFor(uint32 sampleRate) noexcept {
    return DelayLineCapacity(ChorusMaxDelaySeconds, sampleRate) + ChorusSpareFrames;
}

ChorusEffect::ChorusEffect(Allocator& allocator, float* memory, uint32 capacity, uint32 sampleRate,
                           uint32 channels, const ChorusEffectParams& params) noexcept
    : allocator_(allocator), memory_(memory), capacity_(capacity), sampleRate_(sampleRate),
      channels_(channels), lineCount_(LineCount(channels)) {
    Apply(params);
    Reset();
}

ChorusEffect::~ChorusEffect() {
    if (memory_ != nullptr) {
        const Result<void> released = allocator_.Deallocate(memory_);
        ROCKS_ASSERT(released);
        (void)released;
    }
}

float* ChorusEffect::Samples(uint32 line) noexcept {
    return memory_ + static_cast<usize>(line) * capacity_;
}

void ChorusEffect::SetParameters(const AudioEffectParams& params) noexcept {
    ROCKS_ASSERT(params.kind == AudioEffectKind::Chorus);
    Apply(params.chorus);
}

void ChorusEffect::Apply(const ChorusEffectParams& params) noexcept {
    if (params.depth != params_.depth) {
        depthFrames_ = static_cast<uint32>(ChorusDepthSeconds * sampleRate_);
        depthStep_ = (params.depth - depth_) / static_cast<float>(depthFrames_);
    }

    params_ = params;
    const double nyquist = static_cast<double>(sampleRate_) * 0.5;
    const double shift = platform::PlatformMath::Pow(
        2.0, static_cast<double>(params.spread) * ChorusSpreadSemitones / SemitonesPerOctave);
    const double frequency = params.frequency;
    const double frequencies[VoiceCount] = {frequency / shift, frequency, frequency * shift};
    for (uint32 voice = 0; voice < VoiceCount; ++voice) {
        increments_[voice] = math::Min(frequencies[voice], nyquist) / sampleRate_;
    }
}

float ChorusEffect::NextDepth() noexcept {
    if (depthFrames_ != 0) {
        --depthFrames_;
        depth_ = depthFrames_ == 0 ? params_.depth : depth_ + depthStep_;
    }

    return depth_;
}

void ChorusEffect::Process(const PlanarConstView& input, const PlanarConstView* key,
                           const PlanarView& output) noexcept {
    (void)key;
    ROCKS_ASSERT(input.channelCount == channels_ && output.channelCount == channels_ &&
                 input.frameCount == output.frameCount);
    const uint32 center = lineCount_ - 1;
    const float mixScale = 1.0f / static_cast<float>(channels_);
    const double rate = sampleRate_;
    for (uint32 frame = 0; frame < output.frameCount; ++frame) {
        const double range =
            static_cast<double>(NextDepth()) * (ChorusMaxDelaySeconds - ChorusMinDelaySeconds);
        const double left = UnitTriangle(Wrap(phases_[Left] + ChorusQuadPhase));
        const double right = 1.0 - UnitTriangle(Wrap(phases_[Right] + ChorusQuadPhase));
        const double delays[VoiceCount] = {
            (ChorusMinDelaySeconds + range * left) * rate,
            (ChorusMinDelaySeconds + range * UnitTriangle(phases_[Center])) * rate,
            (ChorusMinDelaySeconds + range * right) * rate};
        for (uint32 voice = 0; voice < VoiceCount; ++voice) {
            phases_[voice] = Wrap(phases_[voice] + increments_[voice]);
        }

        float mixed = 0.0f;
        for (uint32 channel = 0; channel < channels_; ++channel) {
            mixed += input.channels[channel][frame];
        }

        // 쓰기 전에 읽어 되먹임에 쓴다(UE).
        float echoes[MaxOutputChannels + 1];
        for (uint32 line = 0; line < lineCount_; ++line) {
            const uint32 voice = line == center ? Center : (line % 2 == 0 ? Left : Right);
            const float source = line == center
                                     ? mixed * mixScale
                                     : input.channels[line < channels_ ? line : 0][frame];
            float* samples = Samples(line);
            echoes[line] = ReadDelayLine(lines_[line], samples, delays[voice]);
            const float written = source + echoes[line] * params_.feedback;
            // 비유한 값 하나가 되먹임을 영구히 돌지 않게 한다.
            WriteDelayLine(lines_[line], samples, math::IsFinite(written) ? written : 0.0f);
            AdvanceDelayLine(lines_[line]);
        }

        const float shared = ChorusCenterGain * echoes[center];
        if (channels_ == 1) {
            // 왼쪽과 오른쪽을 평균한다.
            output.channels[0][frame] =
                params_.dryLevel * input.channels[0][frame] +
                params_.wetLevel * (0.5f * (echoes[0] + echoes[1]) + shared);
            continue;
        }

        for (uint32 channel = 0; channel < channels_; ++channel) {
            output.channels[channel][frame] = params_.dryLevel * input.channels[channel][frame] +
                                              params_.wetLevel * (echoes[channel] + shared);
        }
    }
}

void ChorusEffect::Reset() noexcept {
    for (uint32 line = 0; line < lineCount_; ++line) {
        InitDelayLine(lines_[line], Samples(line), capacity_);
    }

    for (double& phase : phases_) {
        phase = ChorusStartPhase;
    }

    depth_ = params_.depth;
    depthFrames_ = 0;
}

} // namespace rocks::audio
