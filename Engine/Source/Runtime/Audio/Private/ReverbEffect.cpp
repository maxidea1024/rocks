#include "ReverbEffect.h"

#include <Core/Assert.h>

// 리버브 효과다(Docs/Design/AudioSystem 3.47.5절 — UE AudioMixerSubmixEffectReverb.cpp
// OnPresetChanged·OnProcessAudio, ReverbFast.cpp InterleaveAndMixOutput).
namespace rocks::audio {

namespace {

// quad 출력의 앞·뒤 칸 이득과 뒤 짝의 칸이다. UE는 장치 칸 4·5에 쓰고 UE 칸 순서에서 그것은 5.1의
// SL·SR, 7.1의 BL·BR이다(GetDefaultPositionMap) — Rocks 5.1은 SL·SR 칸 4·5, 7.1은 BL·BR 칸 6·7
// (3.50.2절 — 위치로 고른다).
constexpr float QuadGain = 0.5f;
constexpr uint32 Surround51LeftChannel = 4;
constexpr uint32 Surround51RightChannel = 5;
constexpr uint32 Surround71LeftChannel = 6;
constexpr uint32 Surround71RightChannel = 7;
constexpr uint32 Surround71Channels = 8;
// quad 배치를 쓰는 최소 출력 채널 수다(배치에 5번 칸이 필요하다 — UE는 5부터 써서 5채널이면 frame
// 밖에 쓰는 결함, 07장).
constexpr uint32 MinQuadChannels = 6;
// mono 출력의 L·R 평균 이득이다.
constexpr float MonoMixGain = 0.5f;
constexpr uint32 ScratchBuffers = 4;
// 지연선을 한 바퀴 도는 시간보다 넉넉한 값(초)이다. 반사와 반사 사이의 틈을 끝으로 보지 않는다.
constexpr float TailGapSeconds = 0.1f;

} // namespace

usize ReverbEffect::FloatsFor(uint32 sampleRate, uint32 maxFrames) noexcept {
    return PlateReverb::FloatsFor(sampleRate) + static_cast<usize>(ScratchBuffers) * maxFrames;
}

ReverbEffect::ReverbEffect(Allocator& allocator, float* memory, uint32 sampleRate, uint32 channels,
                           uint32 maxFrames, const ReverbEffectParams& params) noexcept
    : allocator_(allocator), memory_(memory),
      plate_(memory, sampleRate, MakePlateReverbSettings(params)), channels_(channels),
      maxFrames_(maxFrames), sampleRate_(sampleRate) {
    float* scratch = memory + PlateReverb::FloatsFor(sampleRate);
    scaledLeft_ = scratch;
    scaledRight_ = scratch + maxFrames;
    reverbLeft_ = scratch + 2 * static_cast<usize>(maxFrames);
    reverbRight_ = scratch + 3 * static_cast<usize>(maxFrames);
    Apply(params);
}

ReverbEffect::~ReverbEffect() {
    const Result<void> released = allocator_.Deallocate(memory_);
    ROCKS_ASSERT(released);
    (void)released;
}

void ReverbEffect::Apply(const ReverbEffectParams& params) noexcept {
    // UE OnPresetChanged: bypass면 wet 0·dry 1.
    wetLevel_ = params.bypass ? 0.0f : params.wetLevel;
    dryLevel_ = params.bypass ? 1.0f : params.dryLevel;
    quad_ = params.quad;
    const float early = params.bypassEarlyReflections ? 0.0f : params.reflectionsDelay;
    const float late = params.bypassLateReflections ? 0.0f : params.lateDelay;
    tailHoldFrames_ = static_cast<uint32>(((early > late ? early : late) + TailGapSeconds) *
                                          static_cast<float>(sampleRate_));
}

void ReverbEffect::SetParameters(const AudioEffectParams& params) noexcept {
    ROCKS_ASSERT(params.kind == AudioEffectKind::Reverb);
    plate_.SetSettings(MakePlateReverbSettings(params.reverb));
    Apply(params.reverb);
}

void ReverbEffect::Process(const PlanarConstView& input, const PlanarConstView* key,
                           const PlanarView& output) noexcept {
    (void)key;
    const uint32 frames = output.frameCount;
    ROCKS_ASSERT(input.frameCount == frames && frames <= maxFrames_);
    ROCKS_ASSERT(input.channelCount == 1 || input.channelCount == ReverbInputChannels);
    ROCKS_ASSERT(output.channelCount == channels_);
    const bool stereo = input.channelCount == ReverbInputChannels;
    // wet은 입력에 블록 ramp로 건다(꼬리 유지 — UE ArrayMixIn(입력, 0, 지난 wet, 지금 wet)).
    const float startWet = lastWet_ < 0.0f ? wetLevel_ : lastWet_;
    PlanarView scaled;
    scaled.channelCount = input.channelCount;
    scaled.frameCount = frames;
    scaled.channels[0] = scaledLeft_;
    scaled.channels[1] = scaledRight_;
    for (uint32 channel = 0; channel < input.channelCount; ++channel) {
        for (uint32 frame = 0; frame < frames; ++frame) {
            scaled.channels[channel][frame] = 0.0f;
        }
    }

    MixAddRamp(scaled, input, startWet, wetLevel_);
    lastWet_ = wetLevel_;
    plate_.Process(scaledLeft_, stereo ? scaledRight_ : nullptr, frames, reverbLeft_, reverbRight_);

    // 출력 배치(UE InterleaveAndMixOutput — mono는 Rocks: ½(L + R)).
    for (uint32 channel = 0; channel < channels_; ++channel) {
        float* target = output.channels[channel];
        for (uint32 frame = 0; frame < frames; ++frame) {
            target[frame] = 0.0f;
        }
    }

    if (channels_ == 1) {
        for (uint32 frame = 0; frame < frames; ++frame) {
            output.channels[0][frame] = MonoMixGain * (reverbLeft_[frame] + reverbRight_[frame]);
        }

        return;
    }

    if (channels_ < MinQuadChannels || quad_ == ReverbQuadBehavior::StereoOnly) {
        for (uint32 frame = 0; frame < frames; ++frame) {
            output.channels[0][frame] = reverbLeft_[frame];
            output.channels[1][frame] = reverbRight_[frame];
        }

        return;
    }

    const bool flipped = quad_ == ReverbQuadBehavior::QuadFlipped;
    const bool backs = channels_ == Surround71Channels;
    const uint32 surroundLeft = backs ? Surround71LeftChannel : Surround51LeftChannel;
    const uint32 surroundRight = backs ? Surround71RightChannel : Surround51RightChannel;
    for (uint32 frame = 0; frame < frames; ++frame) {
        const float left = reverbLeft_[frame] * QuadGain;
        const float right = reverbRight_[frame] * QuadGain;
        output.channels[0][frame] = left;
        output.channels[1][frame] = right;
        output.channels[surroundLeft][frame] = flipped ? right : left;
        output.channels[surroundRight][frame] = flipped ? left : right;
    }
}

void ReverbEffect::Reset() noexcept {
    plate_.Flush();
    lastWet_ = -1.0f;
}

} // namespace rocks::audio
