#include "PhaserEffect.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

// phaser 효과다(Docs/Design/AudioSystem 3.72.4절 — UE Phaser.cpp·LFO.cpp).
namespace rocks::audio {

namespace {

// LFO 값 하나의 길이(frame)다(UE ControlRate).
constexpr uint32 PhaserControlFrames = 256;
// LFO의 시작 위상이다(UE는 sine으로 시작해 늘 0.25다). 직교 위상은 0.25를 더한다.
constexpr float PhaserStartPhase = 0.25f;
constexpr float PhaserQuadPhase = 0.5f;
// 주파수 0이면 LFO가 거의 멈춘다(UE max(f, SMALL_NUMBER)).
constexpr float PhaserMinFrequency = 1.0e-8f;
// Random 모양의 씨앗이다(재생마다 같은 값이 나온다).
constexpr uint64 PhaserRandomSeed = 0x9E3779B97F4A7C15ull;
// all-pass의 대역폭(옥타브)이다(UE FBiquadFilter::Init 기본값).
constexpr float PhaserBandwidth = 2.0f;
// 48 kHz에서 all-pass마다 오가는 차단 주파수(Hz)다. rate에 비례한다(UE).
constexpr float PhaserReferenceRate = 48000.0f;

struct FrequencyRange {
    float low;
    float high;
};

constexpr FrequencyRange PhaserRanges[] = {{16.0f, 1600.0f},   {33.0f, 3300.0f},
                                           {48.0f, 4800.0f},   {98.0f, 9800.0f},
                                           {160.0f, 16000.0f}, {220.0f, 22000.0f}};

} // namespace

PhaserEffect::PhaserEffect(uint32 sampleRate, uint32 channels,
                           const PhaserEffectParams& params) noexcept
    : params_(params), sampleRate_(sampleRate), channels_(channels) {
    Reset();
}

void PhaserEffect::SetParameters(const AudioEffectParams& params) noexcept {
    ROCKS_ASSERT(params.kind == AudioEffectKind::Phaser);
    // LFO의 위상은 이어진다.
    params_ = params.phaser;
}

void PhaserEffect::Sweep() noexcept {
    static_assert(sizeof(PhaserRanges) / sizeof(PhaserRanges[0]) == StageCount);
    const double seconds = static_cast<double>(PhaserControlFrames) / sampleRate_;
    const float scale = static_cast<float>(sampleRate_) / PhaserReferenceRate;
    for (uint32 sweep = 0; sweep < SweepCount; ++sweep) {
        ControlLfoSettings settings;
        settings.shape = params_.shape;
        settings.frequency = math::Max(params_.frequency, PhaserMinFrequency);
        settings.phase = sweep == 0 ? PhaserStartPhase : PhaserQuadPhase;
        const float position =
            math::Clamp(StepControlLfo(settings, lfos_[sweep], seconds), 0.0f, 1.0f);
        for (uint32 stage = 0; stage < StageCount; ++stage) {
            const FrequencyRange& range = PhaserRanges[stage];
            const float cutoff = scale * (range.low + (range.high - range.low) * position);
            coefficients_[sweep][stage] =
                ComputeBiquad(BiquadType::AllPass, sampleRate_, cutoff, PhaserBandwidth, 0.0f);
        }
    }
}

void PhaserEffect::Process(const PlanarConstView& input, const PlanarConstView* key,
                           const PlanarView& output) noexcept {
    (void)key;
    ROCKS_ASSERT(input.channelCount == channels_ && output.channelCount == channels_ &&
                 input.frameCount == output.frameCount);
    for (uint32 frame = 0; frame < output.frameCount; ++frame) {
        if (controlFrame_ == 0) {
            Sweep();
        }

        controlFrame_ = controlFrame_ + 1 == PhaserControlFrames ? 0 : controlFrame_ + 1;
        for (uint32 index = 0; index < channels_; ++index) {
            Channel& channel = states_[index];
            const BiquadCoefficients* coefficients =
                coefficients_[params_.quadraturePhase ? index % SweepCount : 0];
            const float dry = input.channels[index][frame];
            float value = dry + channel.feedback * params_.feedback;
            for (uint32 stageIndex = 0; stageIndex < StageCount; ++stageIndex) {
                const BiquadCoefficients& c = coefficients[stageIndex];
                Stage& stage = channel.stages[stageIndex];
                const float result = c.b0 * value + c.b1 * stage.x1 + c.b2 * stage.x2 -
                                     c.a1 * stage.y1 - c.a2 * stage.y2;
                stage.x2 = stage.x1;
                stage.x1 = value;
                stage.y2 = stage.y1;
                stage.y1 = result;
                value = result;
            }

            channel.feedback = value;
            output.channels[index][frame] =
                params_.wetLevel * value + (1.0f - params_.wetLevel) * dry;
        }
    }

    // 비유한 입력 하나가 필터를 영구히 막지 않게 되돌린다(값은 모두 마지막 출력을 지난다).
    for (uint32 index = 0; index < channels_; ++index) {
        if (!math::IsFinite(states_[index].feedback)) {
            states_[index] = Channel{};
        }
    }
}

void PhaserEffect::Reset() noexcept {
    for (Channel& channel : states_) {
        channel = Channel{};
    }

    // 두 LFO는 같은 씨앗을 쓴다(Random 모양은 직교 위상에서도 같은 값이다 — UE).
    for (ControlLfoState& lfo : lfos_) {
        ResetControlLfo(lfo, PhaserRandomSeed);
    }

    controlFrame_ = 0;
}

} // namespace rocks::audio
